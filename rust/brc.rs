// The Blood solver in blood/main.blood, ported to Rust step by step. Safe code except for mmap.
// brc solve FILE   reads blocks        brc mapped FILE   memory-maps
use std::collections::HashMap;
use std::fs::File;
use std::io::{self, ErrorKind, Write};
use std::os::fd::AsRawFd;
use std::os::unix::fs::FileExt;
use std::sync::atomic::{AtomicU64, Ordering};

const TILE: usize = 16_777_216;
const SLOTS: usize = 16_384;
const LONGEST_LINE: usize = 107;

#[derive(Clone, Copy)]
struct Entry { w0: u64, w1: u64, hash: u64, at: usize, len: usize, min: i32, max: i32, sum: i64, count: u64 }
const EMPTY: Entry = Entry { w0: 0, w1: 0, hash: 0, at: 0, len: 0, min: 0, max: 0, sum: 0, count: 0 };

impl Entry {
    #[inline(always)]
    fn combine(&mut self, e: &Entry) {
        self.min = self.min.min(e.min);
        self.max = self.max.max(e.max);
        self.sum += e.sum;
        self.count += e.count;
    }
}

#[inline(always)]
fn semicolons(w: u64) -> u64 {
    let x = w ^ 0x3B3B3B3B3B3B3B3B;
    x.wrapping_sub(0x0101010101010101) & !x & 0x8080808080808080
}
#[inline(always)]
fn mix(h: u64, w: u64) -> u64 {
    let x = (h ^ w).wrapping_mul(0x9E3779B97F4A7C15);
    x ^ (x >> 32)
}
#[inline(always)]
fn below(hit: u64) -> u64 { if hit == 0 { u64::MAX } else { (hit ^ (hit - 1)) >> 8 } }

#[inline(always)]
fn word(d: &[u8], at: usize) -> u64 {
    if at + 8 <= d.len() { return u64::from_le_bytes(d[at..at + 8].try_into().unwrap()); }
    let mut b = [0u8; 8];
    if at < d.len() { b[..d.len() - at].copy_from_slice(&d[at..]); }
    u64::from_le_bytes(b)
}

#[inline(always)]
fn temperature(t: u64) -> (i64, usize) {
    let flipped = !t;
    let dot = (flipped & 0x10101000).trailing_zeros();
    let minus = (flipped >> 4) & 1;
    let digits = ((t & !(minus * 0xFF)) << (28 - dot)) & 0x0F000F0F00;
    let size = ((digits.wrapping_mul(0x640A0001) >> 32) & 0x3FF) as i64;
    (if minus == 1 { -size } else { size }, (dot >> 3) as usize + 3)
}

#[inline(always)]
fn add(d: &[u8], table: &mut [Entry], e: Entry) {
    let mut i = e.hash as usize & (SLOTS - 1);
    loop {
        let o = &mut table[i];
        if o.count == 0 { *o = e; return; }
        if o.w0 == e.w0 && o.w1 == e.w1 && o.len == e.len
            && (e.len <= 16 || d[o.at..o.at + e.len] == d[e.at..e.at + e.len]) { o.combine(&e); return; }
        i = (i + 1) & (SLOTS - 1);
    }
}

/// Totals for the lines that start inside `d[from..to]`.
fn tile(d: &[u8], from: usize, to: usize) -> Vec<Entry> {
    let mut table = vec![EMPTY; SLOTS];
    let mut pos = from;
    if from > 0 { pos = d[from - 1..].iter().position(|&b| b == b'\n').map_or(d.len(), |i| from + i); }
    while pos < to {
        let start = pos;
        let (a, b) = (word(d, pos), word(d, pos + 8));
        let (hit_a, hit_b) = (semicolons(a), semicolons(b));
        let w0 = a & below(hit_a);
        let w1 = if hit_a == 0 { b & below(hit_b) } else { 0 };
        let mut hash = mix(mix(0, w0), w1);
        if hit_a | hit_b != 0 {
            pos += if hit_a == 0 { 8 + hit_b.trailing_zeros() as usize / 8 } else { hit_a.trailing_zeros() as usize / 8 };
        } else {
            pos += 16;
            while d[pos] != b';' { hash = mix(hash, d[pos] as u64); pos += 1; }
        }
        let len = pos - start;
        let (v, used) = temperature(word(d, pos + 1));
        pos += 1 + used;
        add(d, &mut table, Entry { w0, w1, hash, at: start, len, min: v as i32, max: v as i32, sum: v, count: 1 });
    }
    table.retain(|e| e.count > 0);
    table
}

type Totals = HashMap<Vec<u8>, Entry>;
fn merge(totals: &mut Totals, name: &[u8], e: &Entry) {
    if let Some(o) = totals.get_mut(name) { o.combine(e) } else { totals.insert(name.to_vec(), *e); }
}

fn read_block(file: &File, at: u64, buf: &mut [u8]) -> io::Result<usize> {
    let mut size = 0;
    while size < buf.len() {
        match file.read_at(&mut buf[size..], at + size as u64) {
            Ok(0) => break,
            Ok(n) => size += n,
            Err(e) if e.kind() == ErrorKind::Interrupted => {}
            Err(e) => return Err(e),
        }
    }
    Ok(size)
}

fn worker(file: &File, size: usize, map: Option<&[u8]>, next: &AtomicU64) -> io::Result<Totals> {
    let mut totals = Totals::new();
    let mut buf = vec![0u8; if map.is_some() { 0 } else { TILE + LONGEST_LINE + 1 }];
    loop {
        let at = next.fetch_add(1, Ordering::Relaxed) as usize * TILE;
        if at >= size { return Ok(totals); }
        let (d, from) = match map {
            Some(m) => (m, at),
            None => {
                let lead = (at > 0) as usize;
                let n = read_block(file, (at - lead) as u64, &mut buf[..lead + TILE + LONGEST_LINE])?;
                (&buf[..n], lead)
            }
        };
        for e in tile(d, from, (from + TILE).min(d.len())) { merge(&mut totals, &d[e.at..e.at + e.len], &e); }
    }
}

extern "C" { fn mmap(addr: *mut u8, len: usize, prot: i32, flags: i32, fd: i32, offset: i64) -> *mut u8; }
fn map_file(file: &File, size: usize) -> io::Result<&'static [u8]> {
    if size == 0 { return Ok(&[]); }
    // Read-only private mapping of a file nobody writes to, kept until exit.
    let p = unsafe { mmap(std::ptr::null_mut(), size, 1, 2, file.as_raw_fd(), 0) };
    if p as isize == -1 { return Err(io::Error::last_os_error()); }
    Ok(unsafe { std::slice::from_raw_parts(p, size) })
}

fn tenths(v: i64) -> String { format!("{}{}.{}", if v < 0 { "-" } else { "" }, v.abs() / 10, v.abs() % 10) }

fn main() -> io::Result<()> {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 3 { eprintln!("usage: brc solve|mapped FILE"); std::process::exit(3); }
    let file = File::open(&args[2])?;
    let size = file.metadata()?.len() as usize;
    let map = if args[1] == "mapped" { Some(map_file(&file, size)?) } else { None };
    let next = AtomicU64::new(0);
    let width = std::thread::available_parallelism()?.get();
    let mut totals = Totals::new();
    std::thread::scope(|s| -> io::Result<()> {
        let threads: Vec<_> = (0..width).map(|_| s.spawn(|| worker(&file, size, map, &next))).collect();
        for t in threads { for (name, e) in t.join().unwrap()? { merge(&mut totals, &name, &e); } }
        Ok(())
    })?;
    let mut rows: Vec<_> = totals.into_iter().collect();
    rows.sort_by(|a, b| a.0.cmp(&b.0));
    eprintln!("{} rows, {} stations", rows.iter().map(|r| r.1.count).sum::<u64>(), rows.len());
    let parts: Vec<String> = rows.iter().map(|(name, e)| {
        let n = e.count as i64;
        format!("{}={}/{}/{}", String::from_utf8_lossy(name), tenths(e.min as i64),
            tenths((2 * e.sum + n).div_euclid(2 * n)), tenths(e.max as i64))
    }).collect();
    writeln!(io::stdout(), "{{{}}}", parts.join(", "))
}
