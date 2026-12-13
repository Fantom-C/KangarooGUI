# KangarooGUI

English | [Русский](README.ru.md)

Pollard's kangaroo (lambda) method for secp256k1, packaged as a small Windows
GUI. It solves the discrete logarithm in a known interval: given a public key
`Q` and a range `[min, max)`, it looks for `x` such that `Q = x·G`.

The CUDA kernel performs the point additions for the whole herd; the CPU keeps
the distinguished-point tables, detects collisions and verifies the candidate
key. Distinguished points are filtered either on the GPU (default, only hits
are copied back) or on the CPU. If no NVIDIA device is available, the CPU
engine is used, so the program still runs.

Version 1.2, Windows x64.

## Screenshots

| Main window | Jump table editor |
|---|---|
| ![Main window](docs/screenshot_en.png) | ![Table editor](docs/table_editor.png) |

| Scalar circle | Legend |
|---|---|
| ![Scalar circle](docs/wild_circle.png) | ![Legend](docs/legend_en.png) |

## What it does

* Accepts a private key `x` (the range is derived from its bit length), a
  compressed public key (`02…` / `03…`) or a `Q.X` / `Q.Y` pair.
* Works inside `[min, max)`; the "powers of two" switch sets `min = 2^(b-1)`,
  `max = 2^b`.
* Places the tame herd inside the range (whole range or a selected window) and
  the wild herd around `Q` with offsets `0, ±d, ±2d…` or random offsets.
* Uses one jump table of `K` entries (2…256); the bucket for the next jump is a
  function of the current `x`. All kangaroos share the table, otherwise two
  walks that meet would immediately diverge.
* Marks distinguished points (`x` has `dpBit` trailing zero bits), stores
  `(x, track, index)` for every hit and reports a collision when the same `x`
  appears in both herds.
* Reconstructs the key from the collision as `x = a − b` or `x = −a − b` and
  checks `GetPub(x) == Q` before reporting anything.

Expected total work is about `2·√W` jumps for `W = max − min`; with `N`
kangaroos each one walks roughly `2·√W / N` jumps. The DP filter adds a tail of
about `2^dpBit` jumps per kangaroo after the walks meet.

## Requirements

* Windows x64. The prebuilt `bin\KangarooGUI.exe` needs neither the CUDA
  toolkit nor a CUDA DLL (the runtime is linked statically), but it does need a
  regular NVIDIA driver for the GPU path.
* To build: Visual Studio 2022 with the C++ workload and a CUDA Toolkit
  (12.x or 13.x). The binary contains SASS for `sm_75 … sm_120` (Turing to
  Blackwell, including RTX 50xx), so one file runs on any of them. Pascal,
  Maxwell and Volta are not supported by CUDA 13 and are not included.
* Building also needs `nvcc` on `PATH` or a valid `CUDA_PATH`.

## Running

Start `bin\KangarooGUI.exe` (the language switch is in the top right corner;
English is the default).

1. Pick the input mode: private key, compressed public key, or `Q.X` + `Q.Y`.
2. Enter the data. For a private key the range is filled in automatically
   (checkbox "range from x"), and min/max are recomputed only while they have
   not been edited by hand.
3. Set the range, either as powers of two or as arbitrary decimal / `0x…`
   values.
4. Leave `K`, `dpBit`, `MAX_ITER`, `jumps/step` empty to use the automatic
   values, or override them.
5. Set the herd sizes and the remaining options.
6. Press Start. Progress, speed, ETA, both herds and the scalar circle are
   updated several times per second.
7. The result is written to the log, to the status line and, when a key is
   found, appended to `bin\found.txt`.

### Parameters

| Field | Meaning | Default |
|---|---|---|
| `K` | jump table size, mean jump ≈ `2^K / K` | `log2(N·√W/2)`, capped at `W/4` |
| `dpBit` | number of trailing zero bits required from `x` | `log2(2·√W / N)`, 0…14 |
| `MAX_ITER` | iterations (one iteration = one jump per kangaroo) | `20 × E[iter]` |
| `jumps/step` | jumps per kernel launch (`J`) | `131072 / N`, 2…256 |
| `Tame` / `Wild` | herd sizes | `192 × SM` each |
| `Direction` | R, L, or one of two y-parity rules | R |
| `DP on GPU` | filter distinguished points on the device | on |
| `Table` | jump table shape | `2^i` |
| `Selection` | how the bucket is derived from `x` | `x mod K` |
| `Wild step` | symmetric offset step `d` | `W / ceil(Wild/2)` |
| `Tame window` | where the tame herd starts | whole range |
| `RNG` | random source for starts and offsets | RDRAND if present |

`jumps/step` is used exactly as entered. With "split J" enabled (default) a
large value is split into several kernel launches to stay below the Windows
driver watchdog; with it disabled one launch performs the whole step.

### Direction modes

`R` walks up, `L` walks down and wraps through 0. The two parity modes choose
the side from the parity of the current `y`: even → up / odd → down, and the
reverse. A down jump in those modes is `−(J + G)`, i.e. the same jump plus one
unit, which prevents the obvious `P → P + J → P` two-cycle.

The parity modes are a returning walk: the herd oscillates around its start
instead of moving forward. They are useful for experiments with collision
detection and for targets inside the interval, but they will not reach a
target that lies outside `[min, max)` (for example a key entered with the
opposite `y`, i.e. `N − x`). Use R/L for that.

### Jump table shapes

The mean jump is the same for every shape (`≈ 2^K / K`), only the distribution
changes.

| # | Shape | Exponent of entry `i` |
|---|---|---|
| 0 | `2^i` | `i` |
| 1 | geometric | `base + i`, `base` chosen for the same mean |
| 2 | permutation | the same `0…K-1` in a fixed random order |
| 3 | inversion | `K-1-i` (large jumps at low positions) |
| 4 | random powers | random exponents with the same mean, fixed seed |
| 5 | uniform scalars | random values from `[μ/2, 3μ/2)`, `μ = 2^K/K` (not powers of two) |
| 6 | `2^i` with cap | `min(i, K-4)` |

Entries are real powers of two (`2^i`, up to `2^255`), so a table with `K > 64`
simply continues past `2^64`. A jump that is larger than the whole range makes
the herd leave `[min, max)`; the log warns when that happens and suggests
`K ≈ bits/2 − 1`.

### Bucket selection

Eight rules are listed by name: `x mod K`, `clz`, `hash64(x)`, alternating
halves, bits 32..63, xor-fold, popcount and Fibonacci hashing. Twenty-three
more are generated names for the individual 32-bit words of `x` (`clz x[w]`,
`clz x[w][w+1]`, `x[w] mod K`).

Any rule is allowed as long as it depends only on `x` (rule 3 also uses the
jump parity). This is what makes two walks merge after they meet; a rule that
depends on the kangaroo index or on the jump counter would turn the search
back into a random one.

The table editor (`Table editor…`) lets you set every entry by hand. A value
can be typed as `12`, `2^12`, a decimal number or `0x…`; entries do not have
to be powers of two (then the track is updated by a full 256-bit addition
instead of setting a bit). `+1`/`-1` adjust the selected entry, `Reset` returns
to the defaults for the current shape and `K`.

### Output

While running, the log shows the chosen parameters, the active rule and table,
the expected number of jumps and the live statistics. When the search ends,
the result block contains the key, the colliding pair (`tame #i ↔ wild #j`),
both 256-bit tracks, `GetPub(x) == Q`, the hint match and whether the key lies
inside `[min, max)`. The last block compares the actual number of jumps with
the theoretical `2·√W`.

The status line under the buttons shows `iter`, `jumps`, speed, `ETA`, the
number of records in both DP maps and `dpX` — how many DP collisions were
verified. In a healthy run `dpX` reaches 1 exactly when the key is found; a
`dpX` that keeps growing without a result means collisions are being found but
rejected, which is worth reporting.

`bin\found.txt` receives one record per found key (the file is appended, so
the history is kept):

```
=== 2026-12-13 06:55:10 ===
key_dec  : 1000000003
key_hex  : 0x3B9ACA03
collide  : tame #1234, wild #5678
track_t  : 0x...
track_w  : 0x...
range_min: 0x20000000
range_max: 0x40000000
Q_x      : 0x...
Q_y      : 0x...
engine   : GPU, DP GPU, K=32, dp=2, J=16, tame=4096, wild=4096, dir=0
iter     : 12
jumps    : 98304
time_s   : 0.008
speed    : 12976912 /s
dpX_coll : 1
verify   : OK
```

## Self-test

```
bin\run_selftest.ps1
```

The script starts `KangarooGUI.exe --selftest` and waits for it (cmd does not
wait for GUI-subsystem processes). The report is written to
`bin\selftest_report.txt`, exit code 0 means everything passed. There are 25
solver cases, 8 of them CPU-only; the rest exercise the CUDA engine, the GPU-DP
path, the batch-inversion kernels `G=2/4/8`, explicit and uniform scalar jump
tables and the automatic parameter formulas. Separate sections check the curve
arithmetic, the jump table entry by entry (the point must move by `2^exp·G` and
the track must receive `2^exp`), the direction rules for all four modes, the
random sources and the normalisation of negative wild offsets.

Two benchmarks are included:

```
cd bin
KangarooGUI.exe --gpu-bench     :: pure jump throughput -> gpu_bench.txt
KangarooGUI.exe --ec-bench      :: CPU EC arithmetic  -> ec_bench.txt
```

## Performance

The numbers below were measured on a GTX 1660 SUPER (22 SMs), `J = 256`. A card
with more SMs scales roughly linearly in jumps per second.

| Herd (tame + wild) | G | Jumps/s |
|---|---|---|
| 4096 + 4096 | 2 | ~113 M |
| 16384 + 16384 | 4 | ~177 M |
| 65536 + 65536 | 8 | ~344 M |

`G` is the number of kangaroos one thread handles with a single modular
inversion (Montgomery's trick). It is chosen automatically: off below 4096
kangaroos, then 2, 4 and 8 for 4096–16383, 16384–32767 and 32768+.

End-to-end runs with automatic parameters (known key, self-test):

| Range | Herd | K | dp | Jumps | Time |
|---|---|---|---|---|---|
| 2^30 | 8192 | 32 | 2 | 98 k | 8 ms |
| 2^34 | 8192 | 35 | 5 | 3.2 M | 51 ms |
| 2^40 | 8192 | 38 | 8 | 10.6 M | 84 ms |

On the CPU side `GetPub` takes about 16 µs (Jacobian arithmetic with a
precomputed `d·16^w·G` table), which is what makes large herds start quickly.

The default herd size is `192 × SM` per side (4096 + 4096 on that card). The
sizes are bounded by memory, not by a fixed limit.

## Limitations

* The CPU is the bottleneck on large herds: DP maps, collision checks and
  `GetPub` all live there. The GPU can produce more jumps than the pipeline
  consumes (roughly 200k DP hits per second), which is why very large searches
  do not scale linearly.
* The parity direction modes are a returning walk. They cannot reach a target
  outside `[min, max)`; use R or L for that.
* Every DP record keeps the full 256-bit `x` and a 32-byte track, so the maps
  grow with the number of hits. Pick `dpBit` so that they fit in memory.
* The search is probabilistic. `MAX_ITER` only bounds the run; a key that is
  inside the range is found with high probability, not with a guarantee.
* Only secp256k1. This is not a general ECDLP tool and not a general-purpose
  key search program.
* `dpBit` is limited to 0…63 (64-bit mask). In GPU-DP mode it is raised
  automatically when a single step would produce too many hits.

## Repository layout

```
src/     solver, Win32 GUI, CUDA kernel, CPU engine, self-test
lib/     big-integer and field arithmetic (Int, IntMod, IntGroup, GPUMath)
docs/    screenshots used by the READMEs
bin/     prebuilt KangarooGUI.exe and run_selftest.ps1
build.bat, CMakeLists.txt, LICENSE
README.md / README.ru.md, CHANGELOG.md / CHANGELOG.ru.md
```

The CUDA kernel only computes jumps (and, in GPU-DP mode, the DP filter and
the track). Everything that decides whether a collision is real — the maps,
the two candidate formulas, `GetPub` — is on the CPU and is shared by both
engines.

## Building

```
build.bat          build bin\KangarooGUI.exe
build.bat test     build and run the self-test
```

The script locates `vcvars64.bat` through vswhere and CUDA through `CUDA_PATH`
or the default installation directory.

With CMake:

```
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The CUDA architecture list is `75;80;86;89;90;100;120`; pass
`-DCMAKE_CUDA_ARCHITECTURES=...` to build only for your card.

## License

GNU General Public License v3.0 or later. See `LICENSE`.

* `lib/Int.*`, `lib/IntMod.cpp`, `lib/IntGroup.*` and `lib/GPU/GPUMath.h` come
  from VanitySearch by Jean Luc PONS (GPLv3). The modular inversion and
  multiplication primitives are used unchanged.
* The jump-table layout, the tame/wild placement scheme and the scalar-circle
  visualisation follow the original `webKang.html`.
* The cycle handling (detect a repeated point and append one large escape
  jump) follows RCKangaroo by RetiredCoder.

## Donations

BTC: `1Eifq7WGfTjLUF6jbdoK9BMqYJ69nEfo7m`

## Changelog

Two files: [CHANGELOG.md](CHANGELOG.md) (English) and
[CHANGELOG.ru.md](CHANGELOG.ru.md) (Russian).


