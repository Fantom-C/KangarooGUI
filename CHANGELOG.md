# Changelog

English | [Русский](CHANGELOG.ru.md)

Only user-visible changes are listed. Version numbers follow the About window.

## 1.2

Solver and reporting

* The collision pair is now reported: `collide = tame #i ↔ wild #j` plus both
  256-bit tracks, in the log, in the result block and in `found.txt`
  (`collide`, `track_t`, `track_w`).
* New status counter `dpX`: how many DP collisions were passed to `verifyHit`.
  It is also written to `found.txt` as `dpX_coll`. In a normal run it reaches 1
  exactly when the key is found.
* Fixed: wild kangaroos with a negative offset (the symmetric layout produces
  `0, ±d, ±2d…`) received a wrong scalar, so every collision involving them
  was rejected. The offset was reduced with `Mod(N)` while negative values are
  kept as a 5-limb two's complement, and `2^320 mod N ≠ 0`. The normalisation
  now lives in `OffsetToOrder()`. On the CPU test case this cut the search from
  25088 to 6656 iterations (`dpX` 128 → 1).
* Fixed: the start scalar of tame kangaroo #0 did not match its point (one
  herd member was lost), and a start shifted by `G` no longer desynchronises
  the scalar.
* Fixed: mojibake in the collision line, untranslated `jump ~2^…` and table
  shape names in the English log, and track values in `found.txt` (5 limbs were
  read from a 4-limb array).

Jump table

* 23 new bucket-selection rules (31 in total): rules for individual 32-bit
  words of `x` — `clz x[w]` (w = 0…7), `clz x[w][w+1]` (w = 0…6) and
  `x[w] mod K` (w = 0…7). They are implemented identically in the CPU engine,
  in the solver and in the CUDA kernel, and the active rule is printed in the
  log.
* Table editor: larger window (780×664) and a "fill" row — pattern + `Auto`
  (1 → 1, 11, 111…) and a range `2^[a]…2^[b]` with `Random`.
* "Copy log" button above the log panel.

Direction modes

* Two new modes: even `y` → up / odd `y` → down and the reverse. The side of
  every jump is derived from the parity of the current `y`, so walks that meet
  still merge. A down jump is `−(J + G)`, which avoids the `P → P + J → P`
  two-cycle.
* Loop handling (as in RCKangaroo): when a new `x` repeats one of the last four
  visited points, one large `W/1024` escape jump is appended, and the jump is
  accounted for in the track (in the kernel and in the CPU engine). The report
  shows how many times it happened.

## 1.1

* EC arithmetic rewritten with Jacobians and a precomputed `d·16^w·G` table:
  `GetPub()` went from 572 µs to 16.5 µs (×35), so herds of 200000 + 200000
  initialise in seconds. Measured with `KangarooGUI.exe --ec-bench`.
* Wild start points are built by repeated point additions (one `k·G` per herd
  instead of one per kangaroo).
* New "Wild step (abs.)" field: the step `d` itself in scalar units
  (decimal or `0x…`, up to 256 bits). Presets extended to `W/4194304 … W/256`.
* Circle settings ("Points", "Dot") apply on the fly; double decimation removed;
  table exponents up to `2^255`; warning when a jump is larger than the range.
* `lib/` cleaned up (only Int/IntMod/IntGroup + `GPU/GPUMath.h`), `Int` is
  zeroed in its constructor, dead code removed.
* Fat binary for `sm_75/80/86/89/90/100/120` with the static CUDA runtime: no
  CUDA DLL is needed to run the prebuilt `KangarooGUI.exe`.

## 1.0

* First public version: Win32 GUI on top of the `webKang.html` idea —
  CUDA jump engine for the whole herd, DP tables, collisions and key
  verification on the CPU.
* DP filtering on the GPU (default): the kernel checks the mask, accumulates
  the track and sends only hits `(x, track, kangaroo, step)` to the host.
  The "DP: GPU / DP: CPU" switch keeps the old mode for comparison and for
  `dpBit = 0`.
* English / Russian interface (EN | RU in the header, English by default), the
  whole log and report translated on the fly.
* Tame/Wild placement (uniform or random), symmetric Wild steps, tame window,
  scalar circle, `[1, N)` histogram, custom log rendering with colour and
  scrolling.
* Batch inversion on the GPU: one `_ModInv` per thread for `G` kangaroos
  (`G = 2/4/8` chosen by herd size).
* Automatic herd size (`192 × SM`), automatic `K`/`dpBit`/`jumps per step` from
  the birthday bound, `MAX_ITER ≈ 20·E[iter]`.
* Random starts from RDRAND, BCryptGenRandom or Mersenne Twister (new seed on
  every run, printed in the log).
* Self-test (`--selftest`), GPU throughput benchmark (`--gpu-bench`) and EC
  arithmetic benchmark (`--ec-bench`).
