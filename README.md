# billion_row_solver

The [One Billion Row Challenge](https://github.com/gunnarmorling/1brc) solved in [Blood](https://blood-lang.org), C and Rust: read a text file of weather readings and print the min, mean and max temperature for each station.

All three programs use the same design, so the comparison is about the languages and not the algorithm.

![The window partway through a billion rows: a row counter, a progress bar, speed and records, a chart of all 413 stations and a searchable list](window/screenshot.jpg)

*The solver in a window, also written in Blood. [How to open it](#watch-it-run).*

## Results

Apple M3, 8 threads, in a Linux container. Median time in seconds, lower is better.

| Data | Blood 0.0.28 | C (clang 19) | Rust 1.85 | Rust with overflow checks |
|---|---|---|---|---|
| 100 million rows in memory, memory-mapped | 0.433 | **0.384** | 0.440 | 0.411 |
| 100 million rows in memory, read in blocks | 0.530 | **0.520** | 0.568 | 0.538 |
| 1 billion rows (13.8 GB) from disk, read in blocks | 12.4 | **11.7** | 12.0 | not run |

- With the file in memory and memory-mapped, C is about 11% faster than Blood. Blood and Rust are level.
- On the full billion rows the three are tied. The disk is the limit: the ranges overlap (Blood 10.7 to 13.7 s, C 10.8 to 19.1 s, Rust 11.3 to 14.0 s).
- Blood always checks for integer overflow, so the last column is its closest Rust equivalent.

The 100 million row tests ran 12 times each and the billion row test 3 times. The machine was busy with other work, so treat gaps of a few percent as noise. Raw timings, with minimum, maximum and CPU time, are in [`results/`](results/). `blood-only.txt` is from an earlier session with only Blood.

## How it works

1. Threads take 16 MB blocks of the file until none are left.
2. Station names are scanned 8 bytes at a time, and temperatures are parsed without branching on the digits.
3. Each block fills a small hash table. The tables are merged and sorted at the end.

`solve` reads blocks into a reused buffer. `mapped` memory-maps the file, which is faster when it fits in memory and about twice as slow when it doesn't.

## Run it

You need Docker on an arm64 machine, such as an Apple silicon Mac. The programs run in a container with no network access.

```sh
docker build -t billion-row-solver .

# Test and build the Blood version, then use it to create the data
./box.sh sh -c 'cp -r /src/blood b && cd b && blood lint && blood test && blood build -o /data/brc --opt 3'
./box.sh /data/brc make /src/stations.csv 100000000 /data/m100.txt

# Build all three and compare: FILE ROUNDS MODE...
./box.sh python3 /src/compare.py /data/m100.txt 12 solve mapped
```

For the full challenge, create `1000000000` rows as `/data/m1000.txt` and run `compare.py /data/m1000.txt 3 solve`. The file takes 14 GB. To delete all data, run `docker volume rm blood-1brc`.

## Watch it run

`window/` puts the Blood solver behind a window made with Blood's own [`ui`](https://github.com/anomalyco/blood/tree/v0.0.28/pkg/ui) package. It is compiled to WebAssembly and runs in the browser through Blood's browser host, [`ui.web`](https://github.com/anomalyco/blood/tree/v0.0.28/pkg/ui/web). Building it needs the solver's image from above, and the first build downloads Blood's UI packages.

```sh
./window/build.sh
python3 -m http.server 8765 --bind 127.0.0.1 --directory window/site
```

Open <http://localhost:8765> and press Start. Point at the chart to see a station's numbers, or click to keep it selected. The list can be searched and sorted. In the search field, Enter picks the first match and Escape clears it.

The window makes its rows as it goes instead of reading a file, and it uses one core, so its speed is not a benchmark. On the same M3 it handled about 13 million rows a second and finished the billion in 77 seconds. Browsers slow down hidden tabs, so keep the tab in view.

To check it with Blood's own tools (`blood check`, `blood lint` and `blood test`; one test runs `ui.lint_layout` on the window at six sizes):

```sh
BRC_IMAGE=billion-row-window ./box.sh sh /src/window/compile.sh test
```

## Files

| Path | Contents |
|---|---|
| `blood/main.blood` | Blood solver, data generator, a simple checking solver and tests |
| `c/brc.c`, `rust/brc.rs` | The same solver in C and Rust |
| `window/` | The window: `view.blood` draws it, `web.blood` connects it to the browser |
| `compare.py` | Builds and times all versions, and fails if any answer differs |
| `stations.csv` | 413 stations and mean temperatures, from the challenge's data generator |

The generated temperatures are close to a normal distribution but don't match the official file exactly, so don't compare these times with the challenge's leaderboard.

The challenge's list gives Baghdad as `22.77`, the only mean with two decimals. The data for the results above was made before the generator checked for that, so every Baghdad row in it reads 99.9. All programs read the same file and gave the same answers, so the comparison still holds. The list here now says `22.8`, and the generator refuses anything but one decimal.

Blood is an early pre-alpha language, and its syntax may change after 0.0.28.
