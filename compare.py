"""Times the Blood, C and Rust solvers one at a time.
./box.sh python3 /src/compare.py FILE ROUNDS MODE [MODE...]     MODE: solve or mapped"""
import os, shutil, statistics, subprocess, sys, time

path, rounds, modes = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
RUST = ["rustc", "--edition=2021", "-C", "opt-level=3", "-C", "target-cpu=native", "/src/rust/brc.rs"]
shutil.copytree("/src/blood", "b")
subprocess.run(["blood", "build", "-o", "/work/blood", "--opt", "3"], cwd="b", check=True, capture_output=True)
subprocess.run(["clang", "-O3", "-march=native", "-pthread", "/src/c/brc.c", "-o", "c"], check=True)
subprocess.run(RUST + ["-o", "rust"], check=True)
subprocess.run(RUST + ["-C", "overflow-checks=yes", "-o", "rust-checked"], check=True)
programs = {"Blood": "./blood", "C": "./c", "Rust": "./rust", "Rust+checks": "./rust-checked"}
if os.path.getsize(path) > 5e9:
    del programs["Rust+checks"]  # Larger than memory: the disk decides, so skip the extra build.

def run(program, mode):
    start = time.perf_counter()
    p = subprocess.Popen([program, mode, path], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    out = p.stdout.read()
    _, status, usage = os.wait4(p.pid, 0)
    wall = time.perf_counter() - start
    p.returncode = os.waitstatus_to_exitcode(status)
    assert p.returncode == 0, (program, mode)
    return wall, usage.ru_utime, usage.ru_stime, out

for name in programs:  # Warm the file cache; not counted.
    run(programs[name], modes[0]) if rounds > 4 else None
names, results = list(programs), {}
for r in range(rounds):
    for mode in modes:
        for name in names[r % len(names):] + names[:r % len(names)]:
            results.setdefault((mode, name), []).append(run(programs[name], mode))
answers = {x[3] for runs in results.values() for x in runs}
assert len(answers) == 1, "answers differ"
print(f"{os.path.basename(path)}, {os.path.getsize(path) / 1e9:.1f} GB, {rounds} rounds, all answers identical")
for mode in modes:
    print(f"\n{mode:13} median s     min     max  user s   sys s  vs Blood")
    base = statistics.median(x[0] for x in results[mode, "Blood"])
    for name in names:
        w, u, s = zip(*[x[:3] for x in results[mode, name]])
        m = statistics.median
        print(f"  {name:12}{m(w):8.3f}{min(w):8.3f}{max(w):8.3f}{m(u):8.2f}{m(s):8.2f}  {m(w) / base:.2f}x")
