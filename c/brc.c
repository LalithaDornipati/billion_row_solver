// The Blood solver in blood/main.blood, ported to C step by step.
// brc solve FILE   reads blocks        brc mapped FILE   memory-maps
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
typedef uint64_t u64;

enum { SLOTS = 16384, LONGEST_LINE = 107, MAX_THREADS = 64 };
static const u64 TILE = 16777216;

typedef struct {
    u64 w0, w1, hash, at, len;
    int32_t min, max;
    int64_t sum;
    u64 count;
} Entry;
typedef struct { Entry e; char name[104]; } Total;

static void die(const char *why) { perror(why); exit(1); }
static void *zeroed(size_t n, size_t size) {
    void *p = calloc(n, size);
    if (!p) die("memory");
    return p;
}

static inline u64 semicolons(u64 w) {
    u64 x = w ^ 0x3B3B3B3B3B3B3B3BULL;
    return (x - 0x0101010101010101ULL) & ~x & 0x8080808080808080ULL;
}
static inline u64 mix(u64 h, u64 w) {
    u64 x = (h ^ w) * 0x9E3779B97F4A7C15ULL;
    return x ^ (x >> 32);
}
static inline u64 below(u64 hit) { return hit ? (hit ^ (hit - 1)) >> 8 : ~0ULL; }

static inline u64 word(const uint8_t *d, u64 size, u64 at) {
    u64 w = 0;
    if (at + 8 <= size) memcpy(&w, d + at, 8);
    else if (at < size) memcpy(&w, d + at, size - at);
    return w;
}

static inline int64_t temperature(u64 t, u64 *used) {
    u64 flipped = ~t;
    u64 dot = __builtin_ctzll(flipped & 0x10101000);
    u64 minus = (flipped >> 4) & 1;
    u64 digits = ((t & ~(minus * 0xFF)) << (28 - dot)) & 0x0F000F0F00ULL;
    int64_t size = ((digits * 0x640A0001ULL) >> 32) & 0x3FF;
    *used = (dot >> 3) + 3;
    return minus ? -size : size;
}

static inline void combine(Entry *o, const Entry *e) {
    if (e->min < o->min) o->min = e->min;
    if (e->max > o->max) o->max = e->max;
    o->sum += e->sum;
    o->count += e->count;
}

static inline void add(const uint8_t *d, Entry *table, const Entry *e) {
    for (u64 i = e->hash & (SLOTS - 1);; i = (i + 1) & (SLOTS - 1)) {
        Entry *o = &table[i];
        if (!o->count) { *o = *e; return; }
        if (o->w0 == e->w0 && o->w1 == e->w1 && o->len == e->len
            && (e->len <= 16 || !memcmp(d + o->at, d + e->at, e->len))) { combine(o, e); return; }
    }
}

// Totals for the lines that start inside d[from..to].
static Entry *tile(const uint8_t *d, u64 size, u64 from, u64 to) {
    Entry *table = zeroed(SLOTS, sizeof *table);
    u64 pos = from;
    if (from > 0) {
        const uint8_t *nl = memchr(d + from - 1, '\n', size - (from - 1));
        pos = nl ? (u64)(nl - d) + 1 : size;
    }
    while (pos < to) {
        u64 start = pos, a = word(d, size, pos), b = word(d, size, pos + 8);
        u64 hit_a = semicolons(a), hit_b = semicolons(b);
        u64 w0 = a & below(hit_a), w1 = hit_a ? 0 : b & below(hit_b);
        u64 hash = mix(mix(0, w0), w1);
        if (hit_a | hit_b) {
            pos += hit_a ? (u64)__builtin_ctzll(hit_a) / 8 : 8 + (u64)__builtin_ctzll(hit_b) / 8;
        } else {
            pos += 16;
            const uint8_t *semi = pos < size ? memchr(d + pos, ';', size - pos) : NULL;
            if (!semi) { fputs("file ends inside a name\n", stderr); exit(2); }
            pos = semi - d;
            for (u64 k = start + 16; k < pos; k++) hash = mix(hash, d[k]);
        }
        u64 len = pos - start, used;
        int64_t v = temperature(word(d, size, pos + 1), &used);
        pos += 1 + used;
        Entry e = { w0, w1, hash, start, len, (int32_t)v, (int32_t)v, v, 1 };
        add(d, table, &e);
    }
    return table;
}

static void merge_one(Total *totals, const Entry *e, const char *name) {
    for (u64 i = e->hash & (SLOTS - 1);; i = (i + 1) & (SLOTS - 1)) {
        Total *o = &totals[i];
        if (!o->e.count) {
            if (e->len > sizeof o->name) { fputs("name too long\n", stderr); exit(2); }
            o->e = *e;
            memcpy(o->name, name, e->len);
            return;
        }
        if (o->e.len == e->len && !memcmp(o->name, name, e->len)) { combine(&o->e, e); return; }
    }
}

static int fd;
static u64 file_size;
static const uint8_t *map; // Set in mapped mode.
static atomic_ullong next_tile;

static void *worker(void *unused) {
    (void)unused;
    Total *totals = zeroed(SLOTS, sizeof *totals);
    uint8_t *buf = map ? NULL : malloc(TILE + LONGEST_LINE + 1);
    if (!map && !buf) die("memory");
    for (;;) {
        u64 at = atomic_fetch_add_explicit(&next_tile, 1, memory_order_relaxed) * TILE;
        if (at >= file_size) break;
        const uint8_t *d = map;
        u64 size = file_size, from = at;
        if (!map) {
            u64 lead = at > 0, want = lead + TILE + LONGEST_LINE;
            size = 0;
            while (size < want) {
                ssize_t n = pread(fd, buf + size, want - size, at - lead + size);
                if (n < 0) die("read");
                if (n == 0) break;
                size += n;
            }
            d = buf;
            from = lead;
        }
        u64 to = from + TILE < size ? from + TILE : size;
        Entry *t = tile(d, size, from, to);
        for (int i = 0; i < SLOTS; i++)
            if (t[i].count) merge_one(totals, &t[i], (const char *)d + t[i].at);
        free(t);
    }
    free(buf);
    return totals;
}

static int by_name(const void *a, const void *b) {
    const Total *x = *(Total *const *)a, *y = *(Total *const *)b;
    u64 n = x->e.len < y->e.len ? x->e.len : y->e.len;
    int c = memcmp(x->name, y->name, n);
    return c ? c : (x->e.len > y->e.len) - (x->e.len < y->e.len);
}
static void tenths(int64_t v) {
    printf("%s%lld.%lld", v < 0 ? "-" : "", (long long)llabs(v) / 10, (long long)llabs(v) % 10);
}
static int64_t div_floor(int64_t a, int64_t b) { return a / b - (a % b != 0 && (a < 0) != (b < 0)); }

int main(int argc, char **argv) {
    if (argc != 3) { fputs("usage: brc solve|mapped FILE\n", stderr); return 3; }
    fd = open(argv[2], O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) die(argv[2]);
    file_size = st.st_size;
    if (!strcmp(argv[1], "mapped") && file_size) {
        void *m = mmap(NULL, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m == MAP_FAILED) die("mmap");
        map = m;
    }
    long width = sysconf(_SC_NPROCESSORS_ONLN);
    if (width > MAX_THREADS) width = MAX_THREADS;
    pthread_t threads[MAX_THREADS];
    for (long i = 0; i < width; i++)
        if (pthread_create(&threads[i], NULL, worker, NULL)) die("thread");
    Total *totals = zeroed(SLOTS, sizeof *totals), **rows = zeroed(SLOTS, sizeof *rows);
    for (long i = 0; i < width; i++) {
        void *part;
        pthread_join(threads[i], &part);
        Total *p = part;
        for (int k = 0; k < SLOTS; k++) if (p[k].e.count) merge_one(totals, &p[k].e, p[k].name);
        free(p);
    }
    size_t n = 0;
    u64 lines = 0;
    for (int k = 0; k < SLOTS; k++) if (totals[k].e.count) { rows[n++] = &totals[k]; lines += totals[k].e.count; }
    qsort(rows, n, sizeof *rows, by_name);
    fprintf(stderr, "%llu rows, %zu stations\n", (unsigned long long)lines, n);
    putchar('{');
    for (size_t i = 0; i < n; i++) {
        Entry *e = &rows[i]->e;
        printf("%s%.*s=", i ? ", " : "", (int)e->len, rows[i]->name);
        tenths(e->min); putchar('/');
        tenths(div_floor(2 * e->sum + (int64_t)e->count, 2 * (int64_t)e->count)); putchar('/');
        tenths(e->max);
    }
    puts("}");
    free(totals); free(rows);
    return 0;
}
