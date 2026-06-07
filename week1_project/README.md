# Week 1 — Low-Latency Spec Strategy

CSoT'26 Low Latency Track · synchronous replay engine + z-score mean-reversion strategy implementing `[STRATEGY_SPEC.md](./STRATEGY_SPEC.md)`.

---

## Project Layout

```
week1_project/
├── CMakeLists.txt
├── include/
│   ├── strategy.hpp      # frozen ABI (unchanged)
│   ├── histogram.hpp
│   └── engine.hpp
├── src/
│   ├── engine.cpp        # CSV loader, run_tick, replay loop
│   └── main.cpp          # quant_runner CLI
├── strategies/
│   └── spec_strategy.cpp
├── bench/
│   └── bench.cpp         # Google Benchmark
└── data/
    ├── tiny.csv
    ├── synthetic_small.csv
    ├── public.csv
    └── synthetic_large.csv
```

---

## Build & Run

```bash
cmake -B build && cmake --build build -j

# Replay (measures per-tick on_tick latency)
./build/quant_runner build/spec_strategy.so data/synthetic_small.csv
./build/quant_runner build/spec_strategy.so data/public.csv
./build/quant_runner build/spec_strategy.so data/synthetic_large.csv

# Google Benchmark (per-tick via Engine::run_tick)
./build/quant_bench
CSOT_TICKS_CSV=data/synthetic_large.csv ./build/quant_bench --benchmark_format=json --benchmark_out=bench_results.json

# perf (run from project root)
perf stat -d ./build/quant_runner build/spec_strategy.so data/public.csv
```

Debug build with sanitizers (not for benchmarks):

```bash
cmake -B build-asan -DCMAKE_BUILD_TYPE=Debug -DENABLE_SANITIZERS=ON
cmake --build build-asan -j
```

Portable build for the leaderboard judge (`-march=x86-64-v2`):

```bash
cmake -B build-portable -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_FLAGS="-O2 -march=x86-64-v2 -fno-omit-frame-pointer"
cmake --build build-portable -j
```

---

## Hardware


|                         |                                                          |
| ----------------------- | -------------------------------------------------------- |
| **Machine**             | ASUS Vivobook (`HARSH-VIVOBOOK`)                         |
| **CPU**                 | Intel Core Ultra 7 255H · 16 logical CPUs @ ~3.7 GHz     |
| **L1d / L1i / L2 / L3** | 48 KiB / 64 KiB / 3 MiB / 24 MiB (per perf bench output) |
| **RAM**                 | 8 GiB (7.5 GiB visible to WSL2)                          |
| **OS**                  | Windows host · **WSL2** Ubuntu                           |
| **Kernel**              | `6.6.87.2-microsoft-standard-WSL2`                       |
| **Compiler**            | GCC 13.3.0 · C++20 · Release `-O2 -march=native` + LTO   |


---

## Headline Latency Numbers

Measured with `std::chrono::steady_clock` in `Engine::run_tick` (Release build, this laptop).


| Dataset                    | Ticks      | p50     | p90     | p99     | p999     |
| -------------------------- | ---------- | ------- | ------- | ------- | -------- |
| `data/tiny.csv`            | 20         | —       | —       | —       | —        |
| `data/synthetic_small.csv` | 10 000     | ≤ 32 ns | ≤ 32 ns | ≤ 64 ns | ≤ 64 ns  |
| `data/public.csv`          | 50 000     | ≤ 32 ns | ≤ 64 ns | ≤ 64 ns | ≤ 128 ns |
| `data/synthetic_large.csv` | 10 000 000 | ≤ 32 ns | ≤ 32 ns | ≤ 64 ns | ≤ 128 ns |


**Correctness:** order stream matches the reference spec on `data/tiny.csv`, `data/synthetic_small.csv`, and `data/public.csv`.

Judge reference (EC2 `c5.2xlarge`): p50 152 ns · p99 176 ns · 5.38 M ticks/s — local WSL numbers are not directly comparable.

---

## Optimizations

### Strategy (`strategies/spec_strategy.cpp`)

**1. Rolling sum / rolling sum-of-squares (O(1) mean & variance)**

Instead of rescanning all 64 mids every tick, each `SymbolState` keeps `rolling_sum` and `rolling_sum_sq`. On each append, the value falling out of the circular window is subtracted and the new mid is added — mean and variance come from two multiplies and one subtract, not a 64-element loop.

**2. Fixed-size arrays instead of maps**

- Per-symbol state lives in `std::array<SymbolState, 64>` — stack-friendly, cache-contiguous, zero heap after `on_init`.
- Symbol lookup uses a small `std::array<const char*, 64>` of interned pointer keys (linear scan over ≤ 64 slots). No `std::unordered_map` or `std::string` allocation on the hot path.
- The 64-tick mid history is a plain `double mids[64]` ring buffer with `head = (head + 1) & 63` (power-of-two mask).

**3. Other hot-path choices**

- Precomputed `ENTRY_Z_SQ` / `EXIT_Z_SQ` — compare `diff_sq` against `Z² · variance` and skip `sqrt`.
- Variance gate uses `variance < EPSILON²` instead of `stddev < EPSILON`.
- `on_init()` zeroes all state once; no allocations inside `on_tick`.

### Engine (`src/engine.cpp`)

- **Symbol interning** at load time — `Tick::symbol` is a stable `string_view` into a `deque<std::string>` phonebook; no per-tick string copies during replay.
- `**Engine::run_tick`** — isolated per-tick path (timing → `on_tick` → histogram → immediate fills) shared by `quant_runner` and `quant_bench`.

---

## `perf stat` Output

Command:

```bash
perf stat -d ./build/quant_runner build/spec_strategy.so data/public.csv
```

Screenshot (save your image as `perf-stat.png` in the project root):

perf stat output — 50 000 ticks on data/public.csv

Text output (reference)

```
ticks processed = 50000
count = 50000
p50  <= 32 ns
p90  <= 64 ns
p99  <= 64 ns
p999 <= 128 ns

 Performance counter stats for './build/quant_runner build/spec_strategy.so data/public.csv':

             19.79 msec task-clock:u                     #    0.967 CPUs utilized
                 0      context-switches:u               #    0.000 /sec
                 0      cpu-migrations:u                 #    0.000 /sec
              1490      page-faults:u                    #   75.309 K/sec
   <not supported>      cycles:u
   <not supported>      instructions:u
   <not supported>      branches:u
   <not supported>      branch-misses:u
   <not supported>      L1-dcache-loads:u
   <not supported>      L1-dcache-load-misses:u
   <not supported>      LLC-loads:u
   <not supported>      LLC-load-misses:u

       0.020464507 seconds time elapsed
```

> WSL2 does not expose hardware perf counters — `<not supported>` for cycles/IPC/cache is expected and cannot be fixed without native Linux or a custom kernel.



---

## One Thing That Surprised Me

It was clear that the mean and variance were not calculated optimally. I used initally rolling sum and rolling sum of squares that runs in O(1) time. Using that I got around 28 rank in the leaderboard (I think 15 million throughput). Next what I did was reduced the need of calculating the sqrt for z - score. I used variance for epsilon comparision, differnece between value and mean for postive/negative, z square for range comparsions. All of these pushed me to 20th (roughly 17M/s throughput). This was surprising. Sqrt calculation is not that fast. One thing I could have optimized was my search for symbol. Its currently linear search in 64 size array. Perhaps should have used the fact that symbol name end with integer (unique).

---