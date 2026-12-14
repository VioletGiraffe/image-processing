# Raspberry Pi 4

The measurement log for this machine. Sections carry the headings of [resize-performance.md](../resize-performance.md),
which holds each one's rationale.

## Machine

| | |
|---|---|
| CPU | 4x Cortex-A72, 1.8 GHz |
| Caches | 32 KB L1D, 1 MB L2 shared by all cores |
| Toolchain | Clang 22 unless noted; GCC 14.2 where named |

- Run-to-run noise: 5-10%.
- Without cooling it throttles under sustained load: `vcgencmd get_throttled` must print `0x0` after a run.

## Standing against Qt, 4f25dd1

Minimum ms of three alternating rounds of the Clang 22 and GCC 14.2 builds, each ratio against its own run's QImage.

| Scenario | Clang | QImage | Ratio | Threads | Ratio | GCC | Ratio | Threads | Ratio |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 24 MP -> 1080p | 312.6 | 155.6 | 2.01 | 94.5 | 0.61 | 337.4 | 2.16 | 99.5 | 0.64 |
| 4K -> 1080p RGB32 | 133.2 | 39.2 | 3.39 | - | - | 137.9 | 3.52 | - | - |
| 4K -> 1080p RGBA32 | 162.5 | 92.0 | 1.77 | 47.0 | 0.51 | 163.8 | 1.78 | 48.0 | 0.52 |
| 4K -> 1080p RGB24 | 135.0 | 67.9 | 1.99 | 37.6 | 0.55 | 143.2 | 2.12 | 40.0 | 0.59 |
| 4K -> 1080p Grayscale8 | 56.4 | 102.1 | 0.55 | - | - | 55.0 | 0.53 | - | - |
| 720p -> 4K RGBA32 | 84.8 | 346.7 | 0.24 | 29.2 | 0.08 | 86.6 | 0.25 | 41.5 | 0.12 |
| 720p -> 4K RGB32 | 65.1 | 89.4 | 0.73 | - | - | 74.8 | 0.84 | - | - |
| 720p -> 4K RGB24 | 64.2 | 109.6 | 0.59 | 23.8 | 0.22 | 72.7 | 0.66 | 37.6 | 0.34 |
| 720p -> 4K Grayscale8 | 22.5 | 93.1 | 0.24 | - | - | 23.7 | 0.25 | - | - |
| 1080p -> 240p | 26.7 | 10.0 | 2.66 | 7.97 | 0.80 | 28.4 | 2.83 | 8.69 | 0.87 |
| 4K -> 64x64 | 87.5 | 30.4 | 2.88 | 31.5 | 1.04 | 97.6 | 3.20 | 35.2 | 1.16 |
| 101 MP -> 720p | 1174.9 | 398.9 | 2.95 | 394.5 | 0.99 | 1310.2 | 3.29 | 431.2 | 1.08 |
| 1080p, native size | 3.19 | 3.21 | 1.00 | - | - | 3.18 | 0.99 | - | - |

- GCC is 1-15% slower than Clang single-threaded, 2% faster on 4K -> 1080p Grayscale8, and 42-58% slower on the
  threaded RGBA32 and RGB24 upscales. Not investigated.
- Against GCC at bdf65f9: 24 MP -> 1080p 409 -> 337 ms, 4K -> 1080p RGB32 180.9 -> 137.9, 101 MP -> 720p
  1451 -> 1310, 720p -> 4K RGB32 89.6 -> 74.8.
- A benchmark run takes 133 s.

## 2026-10-05, after 74c02b3: four changes, and two chains at NEON

- Before: 74c02b3. After: the output packed without the clamp, `storeTempPixelWithTaps` with scalar sums, the short-run
  pass's columns by name. (The fourth change, the SSE4.1 conversion loads, does not exist at NEON.)
- Two chains: the same with `horizontalChainCount` 2 at NEON.
- Minimum ms of three alternating rounds per compiler. The tests pass in all four changed builds.

| Scenario | GCC before | GCC after | GCC, two chains | Clang before | Clang after | Clang, two chains |
|---|---:|---:|---:|---:|---:|---:|
| 24 MP -> 1080p | 410.9 | 404.4 | 386.4 | 385.9 | 382.9 | 380.1 |
| 4K -> 1080p RGB32 | 178.0 | 177.8 | 167.8 | 163.9 | 163.3 | 163.1 |
| 4K -> 1080p RGBA32 | 191.0 | 191.8 | 182.5 | 198.6 | 197.6 | 199.0 |
| 4K -> 1080p RGB24 | 181.4 | 182.4 | 173.2 | 164.1 | 163.8 | 164.3 |
| 4K -> 1080p Grayscale8 | 74.4 | 69.4 | 68.1 | 77.4 | 70.3 | 69.7 |
| 720p -> 4K RGBA32 | 97.2 | 89.2 | 88.9 | 100.5 | 96.3 | 97.7 |
| 720p -> 4K RGB32 | 89.5 | 84.4 | 83.5 | 87.3 | 82.7 | 83.7 |
| 720p -> 4K RGB24 | 85.2 | 79.8 | 81.5 | 84.9 | 80.6 | 81.7 |
| 720p -> 4K Grayscale8 | 36.3 | 28.7 | 28.5 | 39.6 | 29.9 | 30.1 |
| 1080p -> 1440p | 69.5 | 67.1 | 67.4 | 66.1 | 64.5 | 66.3 |
| 1080p -> 240p | 34.3 | 35.2 | 33.2 | 32.4 | 31.1 | 31.7 |
| 4K -> 64x64 | 107.1 | 107.1 | 109.7 | 93.2 | 94.6 | 102.0 |
| 101 MP -> 720p | 1427.6 | 1450.1 | 1391.3 | 1344.2 | 1332.8 | 1370.7 |
| 24 MP -> 1080p, threads | 116.7 | 119.7 | 111.0 | 108.3 | 111.1 | 106.9 |
| 4K -> 64x64, threads | 37.9 | 39.3 | 37.5 | 34.7 | 35.0 | 37.1 |
| 101 MP -> 720p, threads | 438.4 | 453.2 | 435.0 | 405.9 | 410.8 | 426.2 |

The three changes:
- Upscales -2% to -8% under both compilers; 720p -> 4K Grayscale8 -21% (GCC) and -25% (Clang); 4K -> 1080p Grayscale8
  -7% and -9%.
- GCC, 4K -> 64x64: +3.3% over five rounds of an earlier session, +6.4% in another, 0 in this one; 101 MP -> 720p +1.4%
  to +1.8% in all three. A build that kept the NEON clamp, alone of the three changes, read +1.4% and +1.0%, and lost
  the upscales' gain.
- The cause is in GCC's listing. The four-chain block for two rows is 16 accumulators and 2 weight registers, and GCC
  loads all 16 pixel vectors of a block before multiplying: 32 registers. With the clamp's constant gone the allocation
  around the kernel shifts, and the block loop stores one pixel vector to the stack and reloads it: 31 instructions
  against 29.

Two chains at NEON:
- GCC: downscales -4% to -6% against the current code (4K -> 1080p RGB32 177.8 -> 167.8), 4K -> 64x64 +2.4%.
- Clang: downscales within 1%, 4K -> 64x64 +8%, 101 MP -> 720p +3%, their threaded rows +4% to +6%.
- Not adopted: Clang, the faster compiler here on downscales, loses its long runs.

## 2026-10-22, 44dd1ce: where an upscale's time goes

Clang 22, RGB32, a loop of resizes outside Catch2. `perf record` at 10 kHz, samples summed per kernel loop
(`extract_kernels.py --loops`); event totals from `perf stat`. `vcgencmd get_throttled` 0x0 after every run.

### Fixed and per-row cost

Each series holds the dest width and the source height, so its horizontal pass makes the same temp pixels in every row.
Minimum ms of three runs, fitted as fixed + per output MP:

| Series | Temp pixels | Fixed, ms | Per output MP, ms | Largest residual, ms |
|---|---:|---:|---:|---:|
| 960x540 -> 1920 x 720, 1080, 1440 | 1.04 M | 8.7 | 6.8 | 0.2 |
| 1280x720 -> 1920 x 810, 1080, 1440, 2160 | 1.38 M | 15.9 | 5.2 | 1.5 |
| 1920x1080 -> 2560 x 1200, 1440, 2160, 2880 | 2.76 M | 28.9 | 6.2 | 0.8 |
| 1280x720 -> 3840 x 900, 1440, 2160 | 2.76 M | 29.6 | 4.9 | 2.4 |

- The 2.76 M series ran as Catch2 benchmark sections, 10 samples a run, with QImage's control beside each row.
- QImage's smooth upscale: 10.8 ns per output pixel on every row, its fixed part within 0.3 ms of zero.
- The fits overstate the fixed part: the vertical tap loop skips zero weights, and the larger the factor, the more dest
  rows fall on a source row (weights 0, 1, 0, 0).
- Destinations over 32 MiB cost both 4.4 ns more per pixel ("Reading the numbers"): left out of the fits.

### 1280x720 -> 1920x1080, per kernel loop

| Part | ms | Per unit | Unit | Instructions per cycle |
|---|---:|---:|---|---:|
| Horizontal taps | 9.1 | 6.6 ns | temp pixel | 1.21 |
| Conversion | 4.2 | 4.55 ns | source pixel | 0.48 |
| Vertical pass | 14.1 | 6.8 ns | dest pixel | 1.20 |
| Weights, allocation, the rest | 0.2 | | | |

- Horizontal: 6.5-6.7 ns per temp pixel whether the source comes from DRAM or L2. Its samples fall on the loads (run
  index, weights, four 32-byte `ldp`) and the two 16-byte stores, almost none on the multiply-adds.
- Every temp line the horizontal pass writes is an L1 write refill: 0.25 M per resize.
- The horizontal loop's bound: [throughput-ceiling.md](../throughput-ceiling.md), "An upscale's 4-tap runs at NEON".
- Conversion: 60% of its samples on the source load, and 93% of the kernel's L2 refills, one per source line. With
  source and destination in L2 (240x136 -> 360x204, 14 L2 refills per resize) it costs 2.7 ns per source pixel.
- 1920x2160 out: the vertical pass 5.6 ns per dest pixel, a third of the rows on a single tap.

## The next chunk's source prefetched

Clang 22, the loop of resizes from the section above, five alternating rounds, median of same-round ratios / minimum to
minimum, against 44dd1ce.
- Next chunk: the kernel's form.
- Next row pair too: also the next row pair's first chunk, when a pair converts its last. Not committed.

| Scenario | 44dd1ce, min ms | Next chunk | Next chunk and row pair |
|---|---:|---:|---:|
| 960x540 -> 1920x1080 | 23.08 | -4.3% / -4.5% | -4.6% / -4.5% |
| 1280x720 -> 1920x810 | 23.25 | -5.4% / -4.8% | -5.3% / -5.0% |
| 1280x720 -> 1920x1080 | 26.79 | -4.8% / -5.2% | -4.9% / -4.6% |
| 1280x720 -> 1920x1440 | 31.54 | -5.2% / -4.3% | -5.1% / -4.3% |
| 1080p -> 1440p | 50.32 | -5.2% / -4.9% | -4.5% / -4.8% |
| 720p -> 4K | 70.00 | -3.5% / -3.4% | -3.3% / -3.2% |
| 1080p -> 720p | 40.97 | -5.3% / -3.7% | -4.9% / -3.4% |
| 1080p -> 240p | 28.44 | -9.3% / -7.9% | -8.8% / -6.8% |
| 4K -> 1080p | 137.76 | -4.4% / -2.9% | -5.0% / -3.6% |

- A first session of five rounds, the next chunk alone: -3.4% to -6.4% on the same rows.
- At 720p -> 1080p the next chunk takes 1.3-1.4 ms off the conversion's 1.7 ms over its L2-resident rate (the section
  above).
- The next row pair adds nothing: within 1.2% of the next chunk alone on every row.

Grayscale8, the next chunk against 44dd1ce in a later session, with an RGB32 row as its cross-check:

| Scenario | 44dd1ce, min ms | Next chunk |
|---|---:|---:|
| 960x540 -> 1920x1080 | 7.40 | +0.0% / -0.1% |
| 1280x720 -> 1920x1080 | 9.27 | -4.7% / -4.7% |
| 720p -> 4K | 22.39 | -3.6% / -0.1% |
| 1080p -> 720p | 18.15 | -6.5% / -6.6% |
| 4K -> 1080p | 58.16 | -5.6% / -5.0% |
| 1280x720 -> 1920x1080 RGB32 | 26.79 | -4.4% / -5.2% |

The committed form, the full benchmark, three alternating rounds against 44dd1ce, `vcgencmd get_throttled` 0x0 after:
- Every filtered row faster, the threaded ones included: -1.4% to -9.9% by median, -1.4% to -7.7% minimum to minimum.
  24 MP -> 1080p -5.9%, 101 MP -> 720p -8.1%, 4K -> 64x64 -9.9%, 720p -> 4K RGB32 -3.7%.
- Nearest neighbor, which converts nothing: +1.9% to -0.9%, the threaded rows +2.5% to -0.4%.

## 4-tap runs of 4-float pixels in one chain per row

Clang 22, the loop of resizes from "where an upscale's time goes", against 901d72e: five alternating rounds for RGB32,
three for RGBA32. Median of same-round ratios / minimum to minimum. `vcgencmd get_throttled` 0x0 after both.

| Scenario | 901d72e, min ms | One chain |
|---|---:|---:|
| 960x540 -> 1920x1080 | 22.07 | -4.1% / -4.9% |
| 1280x720 -> 1920x810 | 22.12 | -5.5% / -5.5% |
| 1280x720 -> 1920x1080 | 25.60 | -5.6% / -5.7% |
| 1280x720 -> 1920x1440 | 30.19 | -3.9% / -3.8% |
| 1080p -> 1440p | 48.02 | -5.5% / -5.5% |
| 720p -> 4K | 67.62 | -3.5% / -3.7% |
| 1080p -> 720p | 39.38 | +0.2% / +0.3% |
| 1080p -> 240p | 26.47 | +2.8% / +3.3% |
| 4K -> 1080p | 133.62 | -0.1% / 0.0% |
| 1280x720 -> 1920x1080 RGBA32 | 32.11 | -3.5% / -2.5% |
| 1080p -> 1440p RGBA32 | 64.94 | -4.7% / -4.4% |
| 720p -> 4K RGBA32 | 86.26 | -0.3% / +0.3% |

- The downscales do not run the changed code. 1080p -> 240p's 901d72e rounds split between 26.5 and 27.7-28.1 ms; the
  one-chain build's held 27.3-27.6.

## x runs three at a time

Clang 22, the loop of resizes from "where an upscale's time goes", against 9bae4c1: five alternating rounds for RGB32,
three for RGBA32. Median of same-round ratios / minimum to minimum. Placement control: 9bae4c1 with 32 bytes of `nop` at
the start of `resizeRowsWith`. `vcgencmd get_throttled` 0x0 after.

| Scenario | 9bae4c1, min ms | Placement control | Triples |
|---|---:|---:|---:|
| 960x540 -> 1920x1080 | 21.08 | +0.8% / +0.5% | -1.9% / -2.1% |
| 1280x720 -> 1920x810 | 20.87 | -0.5% / -0.4% | -3.1% / -3.8% |
| 1280x720 -> 1920x1080 | 24.17 | -0.0% / +0.2% | -2.0% / -1.9% |
| 1280x720 -> 1920x1440 | 29.07 | -0.1% / -0.3% | -1.7% / -2.8% |
| 1080p -> 1440p | 45.61 | +0.3% / +0.0% | -2.8% / -2.7% |
| 720p -> 4K | 65.01 | -0.2% / +0.4% | -2.6% / -1.7% |
| 1080p -> 720p | 39.55 | +0.1% / -0.2% | -0.3% / -0.5% |
| 1080p -> 240p | 27.06 | -1.2% / -2.1% | -0.6% / -2.1% |
| 4K -> 1080p | 134.04 | -0.2% / -0.2% | +0.4% / +0.2% |
| 1280x720 -> 1920x1080 RGBA32 | 32.03 | -1.1% / -1.2% | -6.6% / -8.5% |
| 1080p -> 1440p RGBA32 | 61.81 | -1.1% / -0.1% | -3.1% / -5.0% |
| 720p -> 4K RGBA32 | 86.67 | +0.1% / -0.3% | -5.2% / -8.3% |

1280x720 -> 1920x1080 RGB32 per kernel loop, M cycles per resize (`perf record`, 100 resizes):

| Loop | 9bae4c1 | Placement control | Triples |
|---|---:|---:|---:|
| Horizontal | 13.14 | 13.35 | 10.69 |
| Vertical, the main one | 12.83 | 12.99 | 14.14 |
| Vertical, the next | 5.21 | 5.50 | 6.04 |
| The whole kernel | 43.67 | 43.97 | 42.58 |

- The vertical loops' code is the same in the three builds but in the triples build's main loop, which loads two values
  from the stack where the others load one, and keeps a constant in a register.

## Per-instruction-set primitives, not SIMDe (963b54b)

Clang, 6b6bf7e -> 3049bb0: upscales -6% to -13%, downscales -4% to -9%; the scalar rows within 4%.

## A sliding source buffer, not whole converted rows (a9756cb)

SIMD ms: 7919eaf / whole rows (d436d41) / sliding (a9756cb, chunk 64):

| Scenario | Single-threaded | Threads |
|---|---|---|
| 24 MP -> 1080p | 542 / 427 / 476 | 246 / 462 / 232 |
| 4K -> 1080p | 220 / 172 / 200 | 124 / 220 / 125 |
| 101 MP -> 720p | 2023 / 1534 / 1680 | 639 / 1600 / 587 |
| 1080p -> 1440p | 81.1 / 69.1 / 78.0 | 22.6 / 44.1 / 23.9 |
| 1080p -> 240p | 45.1 / 31.7 / 37.7 | 15.3 / 15.9 / 13.2 |
| 4K -> 64x64 | 129 / 84 / 114 | 45.6 / 41.4 / 43.1 |

- Whole rows: the threaded times doubled wherever the float rows are large. Sliding brings them back to 7919eaf's.
- Single-threaded, sliding keeps a third to two thirds of the whole-row gain.

## Conversion chunk of 128 pixels (1ecd630)

SIMD ms, chunk 64 (2 runs) / 256 (2 runs) / 128, single-threaded:

| Scenario | 64 | 256 | 128 |
|---|---|---|---|
| 24 MP -> 1080p | 476, 487 | 467, 460 | 458 |
| 4K -> 1080p | 200, 203 | 225, 198 | 196 |
| 1080p -> 1440p | 78.0, 80.9 | 78.4, 77.2 | 76.7 |
| 4K -> 64x64 | 114, 118 | 105, 104 | 110 |
| 101 MP -> 720p | 1680, 1713 | 1684, 1664 | 1683 |

The same with threads:

| Scenario | 64 | 256 | 128 |
|---|---|---|---|
| 24 MP -> 1080p | 232, 230 | 251, 242 | 236, 235 |
| 4K -> 1080p | 125, 123 | 133, 132 | 128, 127 |
| 1080p -> 1440p | 23.9, 23.2 | 26.0, 25.9 | 24.0, 22.6 |
| 4K -> 64x64 | 43.1, 41.3 | 40.6, 41.7 | 39.6, 39.5 |
| 101 MP -> 720p | 587, 585 | 595, 587 | 558, 583 |

- 256 costs 5-10% with threads, likely from L1 pressure: more buffer next to a 23 KB temp row in a 32 KB L1.
- 128 matches 64 with threads, and matches or beats 256 single-threaded.

Net, 7919eaf -> 1ecd630, ms:

| Scenario | Single-threaded | Threads |
|---|---|---|
| 24 MP -> 1080p | 542 -> 458 | 246 -> 235 |
| 4K -> 1080p | 220 -> 196 | 124 -> 125 |
| 101 MP -> 720p | 2023 -> 1683 | 639 -> 578 |
| 4K -> 64x64 | 129 -> 110 | 45.6 -> 42.7 |
| 1080p -> 1440p | 81 -> 77 | 22.6 -> 22.6-25.3 |

## Straight alpha premultiplied in the kernel (003d5e6)

- Qt's 4K -> 1080p controls: RGBA32 87.9 ms, RGB32 40.2 ms.
- Premultiplying in the kernel costs about 5% single-threaded: 4K -> 1080p RGBA32 ratio 2.36 at 1ecd630, 2.47 at 1199012.

## 128-bit packs for the output bytes (e16c6c4)

Resizer / QImage, before -> after. Both builds called `prepareRun` out of line.

| Scenario | |
|---|---|
| 720p -> 4K RGBA32 | 0.39 -> 0.37 |
| 720p -> 4K RGBA32, threads | 0.31 -> 0.28 |
| 1080p -> 1440p | 2.10 -> 2.01 |

Downscales stayed within about 4%.

## Forced inlining on every platform (1199012)

Single-threaded resizer / QImage. Columns: 1ecd630 / f116725 (out-of-line call) / 1199012 (inlined, with the 128-bit packs):

| Scenario | Resizer / QImage |
|---|---|
| 24 MP -> 1080p | 2.94 / 3.11 / 2.97 |
| 4K -> 1080p RGB32 | 4.96 / 5.24 / 4.83 |
| 1080p -> 1440p | 1.92 / 2.10 / 1.85 |
| 4K -> 64x64 | 3.62 / 3.63 / 3.41 |
| 101 MP -> 720p | 4.32 / 4.47 / 4.29 |

## One outline for every pixel layout (e5ea70d)

- Clang, resizer / QImage, 6b6bf7e -> e5ea70d: Grayscale8 1.19 -> 0.74 and 0.59 -> 0.44, RGB24 3.76 -> 2.75 and
  1.09 -> 0.77.
- GCC against Clang at e5ea70d: 7-17% slower on downscales.

## The run lookup holds its array pointers by value (f2f4569, 03113a6)

`flatten` under GCC 14.2, 14e731e against 74b015c's kernels, one run of 30 samples each: 24 MP -> 1080p 480 -> 451 ms,
1080p -> 240p 40.1 -> 38.0. 720p -> 4K RGBA32 unchanged, 98.4 -> 97.7-99.2. Other rows within 1.5%.

## Column strips (b9fea7e)

- L2 share per logical processor 256 KB (1 MB, four cores), ring budget 128 KB.
- Full-width rings overflowed the shared L2 with four threads. Per thread, ring plus float row plus accumulator row came
  to about 350 KB for 720p -> 4K RGBA32, 390 KB for 4K -> 1080p RGB24, 500 KB for 24 MP -> 1080p, 1.2 MB for 101 MP -> 720p.

PMU counters, whole process, "Parallel resize" reduced to 720p -> 4K RGBA32, 8ca3148 (two passes through a whole-image
temp) -> 2b371a2 (full-width ring):

| Event | 8ca3148 | 2b371a2 |
|---|---:|---:|
| L2 read refills (0x52) | 85.8 M | 103.0 M |
| L2 write refills (0x53) | 4.6 M | 10.3 M |
| Bus reads (0x60) | 359 M | 450 M |
| Bus writes (0x61) | 144 M | 177 M |
| Cycles (0x11) | 19.0 G | 22.2 G |
| Kernel time | 1.48 s | 0.50 s |

- DRAM traffic grew both ways despite less work: evicted dirty ring rows are written out and read back.
- The 3.2 G extra cycles over the 17.2 M extra read refills come to about 186 cycles each, a full DRAM latency.
- The whole-image temp caused few write refills: the A72 stops allocating on long sequential store runs. Its kernel time
  is the temp's page faults on every call.
- The A72 does not count backend stalls (0x24).

ms with threads, 2b371a2 -> b9fea7e. Scalar also against 8ca3148. Speedup: single-threaded / threaded time, with strips.

| Scenario | SIMD | Scalar: 8ca3148 / 2b371a2 -> b9fea7e | Speedup: SIMD, scalar |
|---|---|---|---|
| 24 MP -> 1080p | 236.8 -> 136.4 | 304.7 / 308.8 -> 171.8 | 3.36x, 3.52x |
| 4K -> 1080p RGBA32 | 167.3 -> 69.9 | 214.6 / 228.7 -> 91.4 | 3.13x, 3.23x |
| 4K -> 1080p RGB24 | - | 136.4 / 156.6 -> 74.2 | -, 3.42x |
| 720p -> 4K RGBA32 | 88.6 -> 36.5 | 127.0 / 144.5 -> 77.2 | 3.08x, 2.04x |
| 720p -> 4K RGB24 | - | 62.7 / 60.5 -> 38.7 | -, 3.12x |
| 101 MP -> 720p | 624.8 -> 481.0 | 840.8 / 1034.8 -> 614.9 | 3.11x, 3.62x |
| 1080p -> 240p | 13.0 -> 11.9 | 16.7 / 16.7 -> 16.8 | - |
| 1080p -> 1440p (one strip) | 23.0 -> 24.7 | 38.4 / 34.2 -> 38.2 | - |
| 4K -> 64x64 | 42.6 -> 44.3 | 47.1 / 58.6 -> 59.2 | 2.46x, 2.85x |

- Both paths scale 3.1-3.6x on four cores; before strips the SIMD path scaled 1.3-3.1x, the scalar one 1.1-2.9x.
- Weak rows: 4K -> 64x64, whose two strips each re-convert about 360 shared source pixels, and scalar 720p -> 4K RGBA32.
- Single-threaded about neutral: 101 MP SIMD gains 9-12% (its ring overflowed the L2 even alone), 4K -> 64x64 SIMD
  loses 8%.

## The pass's steps looped over the rows (93775b0)

GCC 14.2, 4K -> 1080p Grayscale8, one run each; the QImage control 106.8-109.5 ms throughout.

| | ms |
|---|---:|
| 1eb77df, each step written per row | 78.4 |
| 93775b0, each step in a loop over the rows | 103.5 |
| 93775b0 with `storeTempPixelWithTaps` called per row | 78.3 |

- GCC unrolled every row loop but the one around `storeTempPixelWithTaps`, whose body holds the scalar tap loop: an outer
  loop. It kept both rows' sums, source pointers and temp-row pointers in memory for it.
- Only 1- and 2-float pixels take that step. Clang and MSVC unrolled it.
- The CI's GCC jobs showed the same at 93775b0: +31% on Neoverse-N2, +43% at AVX2 and +50% at SSE4.1 on the EPYC 7763.

## Two vertical blocks per step at AVX2 (b8bdd30)

NEON keeps one block. GCC 14.2 and Clang 22: the nine kernels' sizes unchanged, every row within 2.2% over three
rounds, 4K -> 64x64 with threads under Clang (-6.7%) aside.

## The NEON kernel file without LTO, and a floor on the strip width (b8bdd30)

Three alternating rounds each.
- Without LTO the kernels are 0.2-5% smaller under GCC and within 2% under Clang, and call `TempRowRing`'s constructor
  where LTO inlines it. GCC's rows stay within 1.7%, 4K -> 1080p RGBA32 at +2.7%; Clang's within 3%, 4K -> 64x64 at
  +6.1% with its QImage control 3.6% apart.
- A floor of 64 dest columns per strip: 4K -> 64x64 -7.4% under GCC and -6.0% with threads, +0.2% and +3.7% under
  Clang. A floor of 32 under GCC: -5.7% and -3.6%. No other benchmark has strips that narrow.

## The horizontal filter's batched loop, and the destination's stores

Ten alternating rounds, median of same-round ratios, against 93b1b79. With one column per preparation, as NEON
shipped first, the sources were within 2.5% under GCC, 1080p -> 1440p with threads at +3.8%, and within 1.5% under Clang.

The batched loop, as AVX2 and SSE4.1 have it:

| Scenario | GCC | Clang | GCC, `STNP` output stores | Clang, `STNP` output stores |
|---|---:|---:|---:|---:|
| 3- and 4-channel 4K downscales | -0.5% to -1.6% | -1.7% to +0.8% | -0.6% to -2.9% | -1.4% to +0.9% |
| 720p -> 4K RGBA32 | +2.9% | -4.7% | +3.2% | -2.3% |
| 720p -> 4K RGB32 | +4.1% | -2.8% | -1.0% | -2.5% |
| 1080p -> 1440p RGB32 | +1.9% | -2.9% | -1.6% | -3.1% |
| 720p -> 4K RGBA32, threads | +72% | -2.7% | +6.3% | +4.1% |
| 1080p -> 1440p RGB32, threads | +33% | -6.5% | +1.4% | +3.5% |
| 720p -> 4K RGB24, threads | +37% | -2.1% | +38% | -0.3% |

`perf stat` over 720p -> 4K RGBA32 single-threaded under GCC, a run of 17 resizes, in million lines:

| Build | L2 refills | L2 write-backs |
|---|---:|---:|
| One column per preparation | 17-19 | 8-9.5 |
| Batched loop | 28-29 | 18-19 |
| One column per preparation, no vertical pass | 17.8 | 7.6 |
| Batched loop, no vertical pass | 18.3 | 8.9 |
| Batched loop, `STNP` output stores | 15.7 | 6.3 |

- A run writes 8.8 million destination lines. The vertical pass adds 1-2 million refills and write-backs to the first
  build and 9-10 million to the batched one: the first build's destination stores bypass L2.
- The two builds' vertical loops store with the same instructions, and their horizontal passes read and write the same
  addresses in the same order.
- With the bypass lost, the write-backs sampled inside the kernel fall on the vertical pass's temp-row loads.
- A one-column loop that went through `filterBufferedRuns` lost the bypass as well: 1080p -> 1440p RGB32 with threads
  +41% under GCC.
- `STNP` here covers the 32-byte stores of RGBA32 and RGB32 only. Single-threaded 720p -> 4K RGBA32 under GCC: 106 ms
  with it, 99 ms where the bypass engages without it.

The short-run pass's groups filtered from the range by value, ten rounds of the pixel-layout rows against 1917611:

| | GCC | Clang |
|---|---:|---:|
| 720p -> 4K Grayscale8 | -8.9% | -11.8% |
| 4K -> 1080p Grayscale8 | -0.1% | +2.7% |
| L2 refills, write-backs on 720p -> 4K Grayscale8 | 15.6 M -> 15.1 M, 7.5 M -> 7.1 M | 16.7 M -> 15.8 M, 8.8 M -> 7.7 M |

The bypass is kept, single-threaded; no threaded one-channel row was measured.

### `STNP` on every block store, and the batched loop with it

Eight alternating rounds against 1ed9965. "Stores": `STNP` with the per-column loop. "Both": with the batched loop.

| Scenario | GCC, stores | GCC, both | Clang, stores | Clang, both |
|---|---:|---:|---:|---:|
| 4K -> 1080p RGB32 | -0.3% | -2.0% | -0.6% | -0.6% |
| 4K -> 1080p RGBA32 | +0.7% | -1.2% | -1.8% | -1.6% |
| 4K -> 1080p Grayscale8 | -0.4% | -4.2% | +0.2% | -3.0% |
| 24 MP -> 1080p | -1.6% | -3.1% | +1.2% | -0.7% |
| 720p -> 4K RGBA32 | +2.6% | +2.7% | +1.8% | -1.1% |
| 720p -> 4K RGB32 | +0.2% | +0.4% | -0.5% | -2.3% |
| 1080p -> 1440p RGB32 | -2.2% | -2.8% | -0.9% | -3.5% |
| 720p -> 4K RGBA32, threads | -0.2% | +6.4% | +3.0% | +0.3% |
| 1080p -> 1440p RGB32, threads | +7.3% | +5.3% | +5.0% | +3.0% |
| 4K -> 1080p RGBA32, threads | -3.3% | -3.2% | +0.3% | +0.4% |

RGB24, whose 24-byte block is 16 + 8 bytes. "16": `STNP` on the 16 only. "24": on both, the 8 as two 4-byte halves.
Both with the batched loop; the second pair of columns from a second run of eight rounds.

| Scenario | GCC, 16 | GCC, 24 | Clang, 16 | Clang, 24 |
|---|---:|---:|---:|---:|
| 720p -> 4K RGB24 | +18.0% | +2.9% | -2.7% | -1.9% |
| 720p -> 4K RGB24, threads | +86.8% | +11.6% | -23.6% | -17.0% |
| 4K -> 1080p RGB24 | +0.8% | +0.1% | -0.3% | -0.9% |
| 4K -> 1080p RGB24, threads | +2.1% | +1.2% | -0.3% | +1.1% |

- Threaded 720p -> 4K RGB24 at 1ed9965: 23.7 ms under GCC, 30.8 under Clang, whose build lacks the bypass there.
- The committed form was not timed: it differs from "both" with "24" in the odd-stride path's plain stores, which no
  benchmark row takes.

## Short x runs padded to 4 taps, and their passes

Eight alternating rounds against eeb1af6. "Loop": the 4-float pass with its row pair in a loop. "Named": the committed
sources, the rows by name.

| Scenario | GCC, loop | GCC, named | Clang, loop | Clang, named |
|---|---:|---:|---:|---:|
| 720p -> 4K RGBA32 | -2.4% | -1.9% | -5.6% | -7.7% |
| 720p -> 4K RGB32 | +6.4% | -6.3% | -6.3% | -5.6% |
| 720p -> 4K RGB24 | +6.7% | -7.1% | -6.7% | -7.9% |
| 1080p -> 1440p RGB32 | +6.1% | -9.4% | -10.1% | -11.3% |
| 720p -> 4K Grayscale8 | +0.3% | -9.4% | -0.3% | -10.0% |
| 720p -> 4K RGBA32, threads | -0.7% | +1.4% | +3.2% | -1.4% |
| 720p -> 4K RGB24, threads | +9.2% | -2.3% | -3.6% | -4.9% |
| 1080p -> 1440p RGB32, threads | +1.2% | -10.0% | -4.6% | -4.5% |
| Downscale rows | -4.5% to +0.4% | -0.8% to +1.3% | -5.3% to +3.3% | -5.5% to +2.3% |

- "Loop" kept the one-channel pass's masking and padded every x run to a multiple of 4.
- GCC's loop over the row pair stays rolled: both row pointers and both temp pointers reloaded from the stack per row.
- Either way a 3-float temp pixel goes through the stack: a 16-byte store, then 8 and 4 bytes loaded and stored.

The committed sources, the kernel compiled once per kind of x run, in a second run of eight rounds beside "named":

| Scenario | GCC, named | GCC, committed | Clang, named | Clang, committed |
|---|---:|---:|---:|---:|
| 720p -> 4K RGBA32, RGB32, RGB24 | -2.8%, -6.2%, -6.8% | -2.8%, -6.0%, -7.0% | -7.3%, -5.7%, -7.7% | -7.2%, -5.7%, -6.0% |
| 1080p -> 1440p RGB32 | -9.8% | -10.0% | -10.6% | -11.1% |
| 720p -> 4K Grayscale8 | -8.9% | -8.3% | -11.5% | -11.3% |
| 720p -> 4K RGBA32, RGB24, 1080p -> 1440p with threads | +8.9%, -4.2%, -0.2% | +6.9%, -4.0%, -4.5% | -4.2%, -5.2%, -6.4% | -5.2%, -5.2%, -7.4% |
| Downscale rows | -0.6% to +4.1% | -2.3% to +2.9% | -4.3% to +1.7% | -4.5% to +2.4% |

GCC's threaded 720p -> 4K RGBA32 read +1.4% for "named" in the first run and +8.9% in this one.

## Output bytes capped at alpha after packing

Eight alternating rounds against e60816d: median of same-round ratios / minimum to minimum. Only rows with alpha run
changed code.

| Scenario | GCC | Clang |
|---|---:|---:|
| 720p -> 4K RGBA32 | -1.9% / -2.5% | +0.4% / -1.1% |
| 720p -> 4K RGBA32, threads | -3.4% / -3.6% | -2.3% / +1.7% |
| 4K -> 1080p RGBA32 | +0.2% / -0.0% | -0.8% / +0.8% |
| 4K -> 1080p RGBA32, threads | +2.6% / +0.4% | +1.1% / +1.8% |
| 1080p -> 1440p RGB32, threads (code unchanged) | +6.5% / +3.5% | +6.3% / -0.1% |
| Other rows (code unchanged) | -1.4% to +1.1% | -4.7% to +1.1% |

## Accumulators updated in place

Eight alternating rounds against 64af30d, `vcgencmd get_throttled` 0x0 after them. No row moves by both measures:

| | GCC | Clang |
|---|---:|---:|
| Median of same-round ratios | -2.4% to +3.8% | -5.2% to +4.3% |
| Minimum to minimum | -1.6% to +2.7% | -3.1% to +1.1% |

The largest medians: GCC's 4K -> 64x64 +3.8% (minimum +0.5%); Clang's threaded 4K -> 1080p RGBA32 -5.2% (+0.5%) and
720p -> 4K RGBA32 +4.3% (+1.1%).

## The vertical taps: a list, and the first tap assigned

Single-threaded display and layout rows against 3e0a1ea, median of same-round ratios. "List": the nonzero taps listed
per dest row, the first tap assigned. "Assign only": the first tap assigned, the rows walked as before. Eight rounds;
the 32-byte column four. `vcgencmd get_throttled` 0x0 after every round.

| Scenario | GCC list, 32-byte | GCC list, 16-byte | GCC list, `float` | GCC assign only | Clang list, 32-byte | Clang list, 16-byte | Clang list, `float` | Clang assign only |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 720p -> 4K RGBA32 | +3.3% | -3.7% | -2.9% | -0.8% | +5.5% | +4.5% | +7.6% | -2.0% |
| 720p -> 4K RGB32 | +18.0% | -3.4% | -3.9% | +2.9% | +5.0% | +3.7% | +4.3% | -4.3% |
| 720p -> 4K RGB24 | +19.2% | -0.2% | -0.3% | +5.5% | +2.7% | +4.6% | +4.8% | -3.1% |
| 720p -> 4K Grayscale8 | +7.4% | -2.6% | -2.1% | +0.2% | +5.5% | +4.1% | +6.7% | -1.3% |
| 1080p -> 1440p RGB32 | +13.9% | +0.9% | +2.7% | -0.4% | +4.4% | +5.0% | +6.0% | -2.4% |
| 4K -> 1080p RGB32 | +7.6% | +1.6% | +0.5% | +0.7% | +2.3% | +5.3% | +3.5% | -0.6% |
| 4K -> 1080p RGB24 | +7.3% | +1.6% | +1.3% | +0.5% | +3.9% | +3.2% | +3.7% | -0.8% |
| 4K -> 1080p RGBA32 | +7.4% | +1.9% | +0.5% | +0.4% | +2.6% | +2.1% | +4.5% | -0.1% |
| 24 MP -> 1080p | +8.6% | +1.2% | +0.9% | +0.1% | +2.3% | +5.9% | +3.3% | +0.4% |

- Two forms were timed twice, four rounds then eight: within a point on every row.
- The committed form, eight rounds, equals "assign only" within a point: GCC's 720p -> 4K RGB32 +3.4% and RGB24 +5.5%,
  Clang's upscales -3.0% to -4.6%, every downscale within 1.7%.

The 3-channel tap loop, per tap, from the listings:

| Build | Instructions | Loads | Multiply-adds | Branches |
|---|---:|---:|---:|---:|
| Clang, 3e0a1ea | 16 | weight, 3 `ldp` | 6, by the weight's lane | 3 |
| Clang, `float` list | 14 | row pointer, weight by `ld1r`, 3 `ldp` | 6, by vector | 1 |
| Clang, 16-byte list | 13 | row pointer, weight, 3 `ldp` | 6, by vector | 1 |
| GCC, 3e0a1ea | 16 | weight, 3 `ldp` | 6, by the weight's lane | 2 |
| GCC, `float` list | 16 | row pointer, weight, 2 `ldr` and 2 `ldp` | 6, by the weight's lane | 1 |

An `ldp` of two Q registers is two loads: 7 per tap without a list, 8 with one. Clang inlines both kernels of a pixel
layout into its `resizeRows`.

## The conversion's tail loop kept scalar under Clang

Clang, eight alternating rounds without the controls against 17d2fa0: median of same-round ratios / minimum to minimum.

| Scenario | |
|---|---:|
| 1080p -> 240p RGB32 | -5.7% / -4.8% |
| 24 MP -> 1080p, 4K -> 64x64, 101 MP -> 720p | -2.3%, -2.8%, -2.9% / -1.8%, -2.2%, -1.2% |
| 4K -> 1080p RGB32, two sections | -2.7%, -1.6% / -2.0%, -1.1% |
| 4K -> 1080p RGB24, RGBA32, Grayscale8 | -0.6%, -0.1%, 0.0% / -0.9%, +0.1%, +0.1% |
| 720p -> 4K RGBA32, RGB32, RGB24, Grayscale8 | -0.7%, 0.0%, +0.8%, +0.1% / -0.9%, -1.2%, +1.9%, 0.0% |
| 1080p -> 1440p RGB32 | -0.1% / -1.2% |
| Threaded rows | -3.3% to +3.2% / -5.1% to +2.0% |

The kernels' instructions, all nine functions: 29184 -> 19660. `vcgencmd get_throttled` printed `0x0` after the run.

## `filterRun`'s last taps as explicit steps (against cbbd718, not committed)

GCC 14.2, five alternating rounds pinned to one core, 81 s a run: median of same-round ratios / minimum to minimum.

| Scenario | cbbd718, min ms | Explicit steps |
|---|---:|---:|
| 4K -> 1080p Grayscale8 | 67.65 | +6.5% / +6.4% |
| 1080p -> 240p RGB32 | 34.69 | +3.2% / +2.4% |
| 24 MP -> 1080p RGB32 | 399.81 | +1.1% / +2.3% |
| 4K -> 64x64 RGB32 | 108.39 | +0.4% / -3.7% |
| The other eleven rows | | within 1% |

Both builds pass the tests.

## A row pair converted in one loop

Against 67935c2, three alternating rounds, each compiler against its own build, median of same-round ratios / minimum to
minimum. Every NEON row pair goes through the changed conversion.

| Scenario | 67935c2, GCC, min ms | GCC | Clang |
|---|---:|---:|---:|
| 24 MP -> 1620x1080 RGB32 | 339.42 | -4.8% / -4.9% | -0.0% / -0.2% |
| 2.8 MP -> 1920x1280 RGB32 | 65.09 | -4.0% / -4.4% | +0.1% / +0.2% |
| 4K -> 1600x900 RGB32 | 129.58 | -4.0% / -4.0% | +1.2% / +1.2% |
| 4K -> 720p RGB32 | 121.07 | -6.1% / -6.1% | +0.3% / -0.1% |
| 720p -> 4K RGBA32 | 85.45 | -4.7% / -4.7% | -0.7% / -1.5% |
| 720p -> 4K RGB32 | 71.98 | +0.6% / +0.6% | -0.9% / -1.0% |
| 1080p -> 240p RGB32 | 28.54 | -5.7% / -5.7% | -0.7% / -0.7% |
| 1080p -> 120x68 RGB32 | 23.41 | -6.5% / -6.8% | -0.6% / -1.1% |
| 21 MP -> 175x117 RGB32 | 232.93 | -8.6% / -9.0% | -1.4% / -1.3% |
| 4K -> 200x113 RGB32 | 101.24 | -11.8% / -11.8% | -1.4% / -1.7% |
| 4K -> 200x113 RGBA32 | 110.20 | -4.4% / -4.6% | -0.7% / -1.7% |
| 1080p at native size RGB32 | 3.03 | +2.1% / +0.8% | +0.0% / +0.0% |
| 4K -> 1080p Grayscale8 | 55.98 | -4.3% / -4.1% | -1.5% / -1.5% |
| 4K -> 1080p RGB24 | 142.54 | -7.4% / -6.8% | -0.4% / -0.3% |
| 4K -> 1080p RGB32 | 137.71 | -5.4% / -5.1% | +1.7% / +1.4% |
| 4K -> 1080p RGBA32 | 162.61 | -1.6% / -1.9% | -0.5% / -0.6% |
| 720p -> 4K Grayscale8 | 24.36 | -1.1% / -1.4% | -0.2% / -0.4% |
| 720p -> 4K RGB24 | 71.24 | -0.2% / +0.5% | -0.1% / +0.0% |

- The test executable: GCC 2.85 -> 3.11 MB, Clang 2.22 -> 2.20 MB.

## 87bebbc to 54b7a6b: the conversion, the tap steps, the block loop

54b7a6b against e7f3800, each compiler against its own build; three rounds. `vcgencmd get_throttled` printed
`0x80000` after them: the soft temperature limit reached at some point since boot.

| Scenario | Clang 22 | GCC 14.2 |
|---|---:|---:|
| 24 MP -> 1620x1080 RGB32 | +3.2% / +3.0% | -2.0% / -1.7% |
| 4K -> 1600x900 RGB32 | +1.8% / +1.2% | -3.2% / -3.2% |
| 4K -> 720p RGB32 | +0.3% / +0.2% | +2.4% / +2.5% |
| 1080p -> 240p RGB32 | +0.5% / +0.3% | +1.8% / +0.5% |
| 1080p -> 120x68 RGB32 | -1.4% / -1.4% | +6.9% / +5.9% |
| 21 MP -> 175x117 RGB32 | -0.7% / -0.7% | +5.4% / +5.7% |
| 4K -> 200x113 RGB32 | +0.6% / +0.6% | +4.0% / +5.1% |
| 4K -> 200x113 RGBA32 | -1.6% / +0.1% | -1.4% / -0.9% |
| 4K -> 64x64 RGB32 | -0.4% / -4.5% | +4.0% / +5.6% |
| 101 MP -> 720p RGB32 | -4.0% / -1.1% | +3.9% / +3.9% |
| 4K -> 1080p, 3 and 4 channels | -0.6% to +0.8% | -0.5% to +0.3% |
| Upscales, 3 and 4 channels | -0.9% to +0.3% | -2.0% to +0.6% |

- GCC's strongest downscales 4-7% slower, the rows whose runs take the block loop most (open lead 32). Clang's within
  its noise.
- One run of the whole benchmark: about 50 s with either compiler.

## Catmull-Rom against Lanczos3 on downscales

bfbf885 with `--kernels auto,catmullrom`: each compiler's build timed with `Auto`, which downscales with Lanczos3, and
with Catmull-Rom in its place. Ten alternating rounds of the four runs without controls, median of same-round ratios /
minimum to minimum. "T": with threads. `vcgencmd get_throttled` printed `0x80000` after them; each label's runs took
the same time within a second.

| Scenario | Clang, Lanczos3, min ms | Clang, Catmull-Rom, min ms | Clang | GCC, Lanczos3, min ms | GCC, Catmull-Rom, min ms | GCC |
|---|---:|---:|---:|---:|---:|---:|
| 101 MP -> 720p RGB32 | 1142.18 | 893.60 | -21.8% / -21.8% | 1230.38 | 955.77 | -22.2% / -22.3% |
| 24 MP -> 1620x1080 RGB32 | 310.64 | 249.75 | -20.6% / -19.6% | 318.64 | 235.26 | -26.2% / -26.2% |
| 21 MP -> 175x117 RGB32 | 201.51 | 157.37 | -21.2% / -21.9% | 223.65 | 171.48 | -22.0% / -23.3% |
| 4K -> 1080p RGBA32 | 160.39 | 132.96 | -17.2% / -17.1% | 158.77 | 126.13 | -20.5% / -20.6% |
| 4K -> 1080p RGB24 | 133.39 | 110.62 | -16.8% / -17.1% | 133.01 | 104.69 | -21.2% / -21.3% |
| 4K -> 1080p RGB32 | 131.78 | 109.21 | -17.2% / -17.1% | 131.80 | 103.66 | -21.4% / -21.4% |
| 4K -> 1080p Grayscale8 | 55.67 | 46.59 | -17.1% / -16.3% | 52.41 | 43.03 | -17.8% / -17.9% |
| 4K -> 1600x900 RGB32 | 127.99 | 99.69 | -21.7% / -22.1% | 121.27 | 102.04 | -15.8% / -15.9% |
| 4K -> 720p RGB32 | 111.42 | 88.31 | -20.6% / -20.7% | 116.93 | 81.86 | -30.0% / -30.0% |
| 4K -> 200x113 RGBA32 | 99.60 | 79.92 | -20.5% / -19.8% | 104.05 | 83.10 | -20.8% / -20.1% |
| 4K -> 200x113 RGB32 | 84.63 | 65.65 | -23.1% / -22.4% | 93.17 | 70.91 | -24.7% / -23.9% |
| 4K -> 64x64 RGB32 | 82.02 | 62.81 | -23.1% / -23.4% | 92.46 | 68.56 | -26.5% / -25.9% |
| 2.8 MP -> 1920x1280 RGB32 | 61.10 | 47.68 | -21.8% / -22.0% | 63.32 | 49.57 | -21.9% / -21.7% |
| 1080p -> 240p RGB32 | 25.89 | 21.09 | -19.0% / -18.5% | 27.14 | 21.73 | -20.1% / -19.9% |
| 1080p -> 120x68 RGB32 | 20.79 | 15.84 | -24.4% / -23.8% | 22.89 | 17.17 | -25.4% / -25.0% |
| 101 MP -> 720p RGB32, T | 370.19 | 300.51 | -20.4% / -18.8% | 401.33 | 312.41 | -22.1% / -22.2% |
| 24 MP -> 1620x1080 RGB32, T | 89.95 | 73.14 | -19.8% / -18.7% | 92.20 | 67.66 | -26.5% / -26.6% |
| 4K -> 1080p RGBA32, T | 47.22 | 39.47 | -11.5% / -16.4% | 47.26 | 38.96 | -18.9% / -17.6% |
| 4K -> 1080p RGB24, T | 37.11 | 30.89 | -17.2% / -16.8% | 37.57 | 29.94 | -19.8% / -20.3% |
| 4K -> 200x113 RGBA32, T | 36.54 | 28.03 | -25.1% / -23.3% | 38.06 | 28.40 | -24.4% / -25.4% |
| 4K -> 200x113 RGB32, T | 30.12 | 22.31 | -25.9% / -25.9% | 32.28 | 23.32 | -28.9% / -27.7% |
| 4K -> 64x64 RGB32, T | 30.36 | 20.92 | -30.7% / -31.1% | 33.73 | 22.24 | -34.2% / -34.1% |
| 1080p -> 240p RGB32, T | 7.80 | 6.20 | -20.1% / -20.6% | 8.01 | 6.37 | -19.1% / -20.5% |

- The gain follows the downscale's strength less than on the 8500T: the mild 2.8 MP -> 1920x1280 gains 22% with either
  compiler, against 15% on the 8500T.
- The compilers' order changes with the tap count. 4K -> 1600x900: GCC 5% ahead of Clang with Lanczos3, 2% behind with
  Catmull-Rom. 4K -> 720p: GCC 5% behind with Lanczos3, 7% ahead with Catmull-Rom.
- The upscales, Catmull-Rom in both runs, and the nearest-neighbor rows: within 2.5%, but the nearest-neighbor
  4K -> 200x113 rows, 0.5 ms, up to 6.6%.
- The native-size row, the same copy in both runs, read +8.3% / +8.3% under Clang: its runs spread 3.0-3.7 ms by process
  on either side. Not the environment's length, which the kernel variable changes: a sweep of a padding variable over
  0-32 bytes, two processes each, gave 3.0-3.5 ms in no order.

## Area against Lanczos3 on downscales

925f366 with `ResizeKernel::Area` added (uncommitted), GCC 14.2, Qt 6.12.1, `--kernels lanczos3,area`: three alternating
rounds without controls, median of same-round ratios / minimum to minimum. "T": with threads. A log of
`vcgencmd get_throttled` every 5 s read `0x50000` throughout, set before the run, and the CPU at 1.8 GHz in 71 of 72
samples.

| Scenario | Lanczos3, min ms | Area |
|---|---:|---:|
| 101 MP -> 720p RGB32 | 1231.42 | -58.2% / -58.3% |
| 24 MP -> 1620x1080 RGB32 | 320.02 | -54.2% / -54.3% |
| 21 MP -> 175x117 RGB32 | 224.42 | -63.2% / -63.8% |
| 4K -> 1080p RGBA32 | 158.83 | -51.3% / -51.3% |
| 4K -> 1080p RGB24 | 133.38 | -52.4% / -52.4% |
| 4K -> 1080p RGB32 | 131.67 | -52.8% / -53.2% |
| 4K -> 1080p Grayscale8 | 52.65 | -55.8% / -55.8% |
| 4K -> 1600x900 RGB32 | 120.65 | -52.9% / -53.0% |
| 4K -> 720p RGB32 | 116.50 | -57.6% / -57.9% |
| 4K -> 200x113 RGBA32 | 104.02 | -52.4% / -51.4% |
| 4K -> 200x113 RGB32 | 93.50 | -60.4% / -61.6% |
| 4K -> 64x64 RGB32 | 91.89 | -62.1% / -61.1% |
| 2.8 MP -> 1920x1280 RGB32 | 63.70 | -41.6% / -42.0% |
| 1080p -> 240p RGB32 | 26.75 | -54.3% / -54.3% |
| 1080p -> 120x68 RGB32 | 22.90 | -61.5% / -61.0% |
| 256x144 -> 128x72 RGBA32 | 0.66 | -49.5% / -49.2% |
| 256x144 -> 128x72 RGB32 | 0.54 | -52.4% / -52.2% |
| 101 MP -> 720p RGB32, T | 406.33 | -49.9% / -49.5% |
| 24 MP -> 1620x1080 RGB32, T | 95.51 | -39.1% / -40.2% |
| 4K -> 1080p RGBA32, T | 48.58 | -50.5% / -48.3% |
| 4K -> 1080p RGB24, T | 37.76 | -47.7% / -46.7% |
| 4K -> 200x113 RGBA32, T | 36.95 | -58.2% / -58.2% |
| 4K -> 64x64 RGB32, T | 34.82 | -67.0% / -67.0% |
| 4K -> 200x113 RGB32, T | 32.76 | -61.2% / -61.0% |
| 1080p -> 240p RGB32, T | 8.06 | -54.8% / -56.3% |

- The mildest downscale, 2.8 MP -> 1920x1280, gains least: 42%. Every other single-threaded row gains 51-64%.
- The upscale rows compare Lanczos3's upscale with Area's nearest neighbor: 69-90% less time, not a filter comparison.
- The native-size and nearest-neighbor rows, the same code in both runs: within 5%.

## Area's integer path

88053f6 with Area's integer path (uncommitted), GCC 14.2, Qt 6.12.1, `--kernels area`: three alternating rounds without
controls, against 88053f6, whose Area runs on the float path. "T": with threads. Every build had the 1.5 threshold
removed: 2.8 MP -> 1920x1280, 1.14 source pixels per dest pixel, takes the float path in the committed code. A log of
`vcgencmd get_throttled` every 5 s read `0x50000` throughout, set before the runs, unless noted.

The committed form, median of same-round ratios / minimum to minimum:

| Scenario | Float path, min ms | Integer path |
|---|---:|---:|
| 101 MP -> 720p RGB32 | 518.27 | -65.1% / -65.2% |
| 24 MP -> 1620x1080 RGB32 | 147.65 | -39.9% / -39.9% |
| 21 MP -> 175x117 RGB32 | 84.45 | -69.0% / -68.7% |
| 4K -> 1080p RGBA32 | 77.54 | -42.3% / -42.9% |
| 4K -> 1080p RGB24 | 62.97 | -47.5% / -47.4% |
| 4K -> 1080p RGB32 | 61.74 | -49.1% / -49.1% |
| 4K -> 1080p Grayscale8 | 22.81 | -33.5% / -33.5% |
| 4K -> 1600x900 RGB32 | 57.19 | -26.2% / -26.1% |
| 4K -> 720p RGB32 | 49.14 | -44.3% / -43.9% |
| 4K -> 200x113 RGBA32 | 50.75 | -65.9% / -64.5% |
| 4K -> 200x113 RGB32 | 36.42 | -67.2% / -66.7% |
| 4K -> 64x64 RGB32 | 34.89 | -69.9% / -69.4% |
| 2.8 MP -> 1920x1280 RGB32 | 37.13 | -14.8% / -14.9% |
| 1080p -> 240p RGB32 | 12.44 | -56.1% / -55.4% |
| 1080p -> 120x68 RGB32 | 9.12 | -67.3% / -66.8% |
| 256x144 -> 128x72 RGBA32 | 0.33 | -41.3% / -40.6% |
| 256x144 -> 128x72 RGB32 | 0.26 | -40.0% / -40.0% |
| 101 MP -> 720p RGB32, T | 207.55 | -11.4% / -11.4% |
| 24 MP -> 1620x1080 RGB32, T | 59.05 | -37.5% / -35.8% |
| 4K -> 1080p RGBA32, T | 25.87 | -45.2% / -45.4% |
| 4K -> 1080p RGB24, T | 19.81 | -38.1% / -37.7% |
| 4K -> 200x113 RGBA32, T | 15.40 | +2.6% / +1.3% |
| 4K -> 200x113 RGB32, T | 12.97 | +5.6% / +8.3% |
| 4K -> 64x64 RGB32, T | 11.40 | +9.7% / +9.7% |
| 1080p -> 240p RGB32, T | 3.57 | -21.0% / -20.4% |

- Every single-threaded row takes 15-70% less time: 2.8 MP at 1.07x per axis 15% (the float path serves it in the
  committed code), 4K -> 1600x900 26%, the strong downscales 65-70%.
- With threads 101 MP -> 720p gains 11%, 24 MP 38%. 4K -> 64x64 and 4K -> 200x113 RGB32 lose 6-10%, RGBA32 1-3%.
- 4K -> 64x64 reads its 33 MB source at about 3.2 GB/s on one thread (10.5 ms), 2.65 GB/s on four (12.5 ms); the float
  path reads it at 2.9 GB/s on four.

The steps, each against 88053f6 in its own run, median of same-round ratios:
- First: whole rows read side by side, every row of a dest row in one pass, in chunks of up to 257.
- 8 rows per pass: whole rows read side by side 8 at a time, the chunk loop gone from the pass.
- In-row strips: on top of the previous build, each dest row summed and filtered a strip of columns at a time. One
  throttle sample of 83 read `0x50005` at 600 MHz.
- Row-major sums: up to 2 whole rows side by side; more summed two at a time into a row of sums.
- Column strips: row-major sums, the band split into strips of dest columns within the ring budget.

| Scenario | First | 8 rows per pass | In-row strips | Row-major sums | Column strips |
|---|---:|---:|---:|---:|---:|
| 101 MP -> 720p RGB32 | -67.7% | -65.8% | -61.9% | -65.2% | -65.1% |
| 24 MP -> 1620x1080 RGB32 | -40.1% | -44.9% | -44.2% | -43.2% | -39.9% |
| 21 MP -> 175x117 RGB32 | -44.7% | -39.7% | -45.7% | -68.8% | -69.0% |
| 4K -> 1080p RGBA32 | -42.3% | -44.1% | -46.3% | -45.3% | -42.3% |
| 4K -> 1080p RGB24 | -26.3% | -47.7% | -47.8% | -49.9% | -47.5% |
| 4K -> 1080p RGB32 | -26.1% | -49.5% | -48.9% | -51.4% | -49.1% |
| 4K -> 1080p Grayscale8 | -31.3% | -34.6% | -34.7% | -36.9% | -33.5% |
| 4K -> 1600x900 RGB32 | -18.8% | -27.5% | -27.2% | -26.8% | -26.2% |
| 4K -> 720p RGB32 | -32.9% | -42.5% | -40.3% | -32.0% | -44.3% |
| 4K -> 200x113 RGBA32 | -2.3% | -55.7% | -48.0% | -68.1% | -65.9% |
| 4K -> 200x113 RGB32 | -33.2% | -34.2% | -34.4% | -67.9% | -67.2% |
| 4K -> 64x64 RGB32 | -33.0% | -33.7% | -37.1% | -70.1% | -69.9% |
| 2.8 MP -> 1920x1280 RGB32 | -12.7% | -16.7% | -16.6% | -15.3% | -14.8% |
| 1080p -> 240p RGB32 | -54.9% | -55.7% | -56.2% | -53.3% | -56.1% |
| 1080p -> 120x68 RGB32 | -29.0% | -36.7% | -38.2% | -67.6% | -67.3% |
| 256x144 -> 128x72 RGBA32 | -37.0% | -39.3% | -43.7% | -40.4% | -41.3% |
| 256x144 -> 128x72 RGB32 | -19.4% | -40.9% | -41.6% | -41.7% | -40.0% |
| 101 MP -> 720p RGB32, T | +5.7% | +34.4% | +43.2% | +42.4% | -11.4% |
| 24 MP -> 1620x1080 RGB32, T | -10.3% | -13.7% | -14.6% | +39.9% | -37.5% |
| 4K -> 1080p RGBA32, T | -47.3% | -47.9% | -35.5% | -46.5% | -45.2% |
| 4K -> 1080p RGB24, T | -28.0% | -39.5% | -39.1% | -36.1% | -38.1% |
| 4K -> 200x113 RGBA32, T | +44.4% | +15.9% | +25.4% | +24.3% | +2.6% |
| 4K -> 200x113 RGB32, T | +20.9% | +5.3% | +19.9% | +5.7% | +5.6% |
| 4K -> 64x64 RGB32, T | +38.2% | +14.3% | +24.0% | +6.8% | +9.7% |
| 1080p -> 240p RGB32, T | -20.8% | -21.1% | -18.9% | -20.8% | -21.0% |

- Row-major sums take the rows with many source rows per dest row to 65-70% less time single-threaded, from 33-45%:
  4K -> 64x64, 4K -> 200x113, 21 MP -> 175x117, 1080p -> 120x68.
- With threads, 8 rows per pass and row-major sums trade 4K -> 64x64 and 4K -> 200x113 against 101 MP -> 720p and
  24 MP. Column strips take 101 MP from +42% to -11% and 24 MP from +40% to -38%, and leave 4K -> 64x64 at +10%.

Ratio sweep: 1080p RGB32, RGBA32 and Grayscale8 to 1.1x-3x smaller per axis, the build with the fused output and the
carried row, before row-major sums and strips.

| Scenario | Float path, min ms | Integer path |
|---|---:|---:|
| 1080p -> 1.1x smaller RGB32 | 29.94 | +34.0% / +34.7% |
| 1080p -> 1.25x smaller RGB32 | 23.46 | -15.8% / -15.7% |
| 1080p -> 1.5x smaller RGB32 | 19.78 | -18.2% / -17.2% |
| 1080p -> 1.75x smaller RGB32 | 19.60 | +8.5% / +8.1% |
| 1080p -> 2x smaller RGB32 | 15.66 | -24.8% / -24.4% |
| 1080p -> 2.5x smaller RGB32 | 13.78 | -6.5% / -6.3% |
| 1080p -> 3x smaller RGB32 | 12.50 | -38.2% / -36.6% |
| 1080p -> 1.1x smaller RGBA32 | 34.40 | +25.9% / +26.3% |
| 1080p -> 1.25x smaller RGBA32 | 28.17 | -22.7% / -22.7% |
| 1080p -> 1.5x smaller RGBA32 | 24.12 | -22.7% / -22.9% |
| 1080p -> 1.75x smaller RGBA32 | 23.16 | +2.4% / +2.7% |
| 1080p -> 2x smaller RGBA32 | 19.59 | -40.7% / -40.7% |
| 1080p -> 2.5x smaller RGBA32 | 17.79 | -19.9% / -19.9% |
| 1080p -> 3x smaller RGBA32 | 16.26 | -34.7% / -34.7% |
| 1080p -> 1.1x smaller Grayscale8 | 11.47 | +154.1% / +154.5% |
| 1080p -> 1.25x smaller Grayscale8 | 8.91 | +6.8% / +6.6% |
| 1080p -> 1.5x smaller Grayscale8 | 7.56 | -1.2% / -1.5% |
| 1080p -> 1.75x smaller Grayscale8 | 7.31 | +78.9% / +80.8% |
| 1080p -> 2x smaller Grayscale8 | 6.04 | -31.9% / -32.3% |
| 1080p -> 2.5x smaller Grayscale8 | 5.41 | +32.5% / +34.2% |
| 1080p -> 3x smaller Grayscale8 | 4.66 | +1.9% / +1.5% |

- RGB32 and RGBA32 lose at 1.1x (1.21 source pixels per dest pixel) and gain from 1.25x (1.56), but 1.75x: +8.5% and
  +2.4%.
- Grayscale8 loses at 1.1x, 1.25x, 1.75x and 2.5x.

Column windows of 2-8 taps with their taps written out against 6596ba3, the threshold in place (2.8 MP -> 1920x1280 on
the float path in both). Three alternating rounds; 51 samples, all `throttled=0x0` at 1.8 GHz:

| Scenario | 6596ba3, min ms | Taps written out |
|---|---:|---:|
| 101 MP -> 720p RGB32 | 179.40 | +2.9% / +2.8% |
| 24 MP -> 1620x1080 RGB32 | 88.27 | -4.4% / -4.3% |
| 21 MP -> 175x117 RGB32 | 26.11 | +0.6% / +0.5% |
| 4K -> 1080p RGBA32 | 44.23 | -7.6% / -7.6% |
| 4K -> 1080p RGB24 | 32.54 | -6.4% / -6.4% |
| 4K -> 1080p RGB32 | 31.22 | -8.6% / -9.7% |
| 4K -> 1080p Grayscale8 | 15.09 | +8.9% / +7.9% |
| 4K -> 1600x900 RGB32 | 42.22 | -7.6% / -8.1% |
| 4K -> 720p RGB32 | 27.31 | -13.6% / -13.3% |
| 4K -> 200x113 RGBA32 | 17.98 | +2.2% / +2.4% |
| 4K -> 200x113 RGB32 | 11.69 | +2.9% / +2.9% |
| 4K -> 64x64 RGB32 | 10.19 | +1.6% / +1.8% |
| 1080p -> 240p RGB32 | 5.55 | +2.6% / +2.3% |
| 1080p -> 120x68 RGB32 | 3.01 | +1.7% / -0.1% |
| 256x144 -> 128x72 RGBA32 | 0.19 | -4.8% / -5.8% |
| 256x144 -> 128x72 RGB32 | 0.15 | -10.0% / -10.0% |
| 101 MP -> 720p RGB32, T | 181.62 | +0.2% / +2.5% |
| 24 MP -> 1620x1080 RGB32, T | 36.64 | +11.7% / +13.8% |
| 4K -> 1080p RGBA32, T | 13.91 | +13.4% / +13.4% |
| 4K -> 1080p RGB24, T | 12.26 | -5.1% / -4.2% |
| 4K -> 200x113 RGBA32, T | 14.87 | -0.4% / +2.5% |
| 4K -> 200x113 RGB32, T | 13.55 | +1.3% / +1.3% |
| 4K -> 64x64 RGB32, T | 12.01 | +0.4% / +0.4% |
| 1080p -> 240p RGB32, T | 2.82 | +8.0% / +7.8% |

- Single-threaded, 2x-3x per axis 5-14% less time, 24 MP 4%; the windows longer than 8 taps +0.5% to +3%.
- Grayscale8, whose windows keep the loop, 8-9% slower in every round: its horizontal stage is now a call through the
  window-length table, its code otherwise unchanged.
- With threads, 24 MP, 4K -> 1080p RGBA32 and 1080p -> 240p 8-13% slower in every round, 4K -> 1080p RGB24 5% faster.
  The upscales and nearest neighbor read -2% to +2%.

The same against Clang 22 builds of both, in one run of four builds, each against GCC's 6596ba3; three alternating rounds,
105 samples, all `throttled=0x0` at 1.8 GHz. The GCC columns repeat the run above within 3 points.

| Scenario | GCC 6596ba3, min ms | GCC, taps written out | Clang 6596ba3 | Clang, taps written out |
|---|---:|---:|---:|---:|
| 101 MP -> 720p RGB32 | 179.32 | +3.1% | +4.0% | +4.5% |
| 24 MP -> 1620x1080 RGB32 | 87.95 | -4.5% | +5.2% | -4.4% |
| 21 MP -> 175x117 RGB32 | 26.16 | +0.0% | +1.0% | +0.9% |
| 4K -> 1080p RGBA32 | 44.03 | -6.9% | +0.6% | -11.3% |
| 4K -> 1080p RGB24 | 33.00 | -5.8% | +13.0% | +8.3% |
| 4K -> 1080p RGB32 | 31.36 | -8.9% | +0.3% | -18.1% |
| 4K -> 1080p Grayscale8 | 15.21 | +8.3% | +13.7% | -6.2% |
| 4K -> 1600x900 RGB32 | 42.18 | -8.5% | +13.5% | -2.0% |
| 4K -> 720p RGB32 | 27.46 | -14.2% | +18.1% | -20.3% |
| 4K -> 200x113 RGBA32 | 18.07 | +1.0% | +8.7% | +8.0% |
| 4K -> 200x113 RGB32 | 11.81 | +1.4% | +4.1% | +3.1% |
| 4K -> 64x64 RGB32 | 10.30 | -0.5% | +1.1% | +2.7% |
| 2.8 MP -> 1920x1280 RGB32 (float path) | 37.17 | +0.3% | -10.4% | -10.2% |
| 1080p -> 240p RGB32 | 5.55 | -0.1% | +9.0% | -3.8% |
| 1080p -> 120x68 RGB32 | 3.01 | +0.9% | +3.5% | +3.9% |
| 256x144 -> 128x72 RGBA32 | 0.20 | -6.7% | +3.2% | -9.3% |
| 256x144 -> 128x72 RGB32 | 0.15 | -8.7% | +0.4% | -16.8% |
| 24 MP -> 1620x1080 RGB32, T | 37.55 | +9.7% | -0.3% | -1.7% |
| 4K -> 1080p RGBA32, T | 13.87 | +10.5% | -1.4% | -3.1% |
| 4K -> 1080p RGB24, T | 12.38 | -6.3% | -0.5% | -9.4% |
| 1080p -> 240p RGB32, T | 2.81 | +8.0% | -0.2% | +0.5% |
| 4K -> 64x64 RGB32, T | 12.22 | -0.0% | +0.1% | +1.8% |
| 101 MP -> 720p RGB32, T | 184.40 | +0.2% | +1.1% | +1.2% |

- Clang's window loop is the slower one: Clang's 6596ba3 takes 13-18% more time than GCC's on 4K -> 1600x900, 720p,
  RGB24 and Grayscale8. Its taps written out gain 9-33% against its own loop, 4K -> 720p 33%.
- Written out, Clang leads GCC on 4K -> 720p, RGB32, RGBA32, 256x144 and Grayscale8, and loses no threaded row; GCC leads
  on 4K -> 1600x900 and RGB24.
- `perf annotate`, Grayscale8: in both GCC builds the 1-channel window loop takes most of `resizeAreaRows<1,1>`'s samples.
  With the taps written out for the other layouts, GCC puts two alignment `nop`s on each dest pixel's path into the tap
  loop, 8% of the function's samples; 6596ba3 has none. The loop's instructions are otherwise the same.
- `perf annotate`, 4K -> 1080p RGBA32 with threads: the vertical sums' loop is the same in both GCC builds; the 2-tap
  windows run in their own function, 27% of the two functions' samples.

The windows dispatched through a switch on the window length, inline in `resizeAreaRows`, in place of the table of
function pointers; GCC, against 6596ba3, three alternating rounds, 77 samples, all `throttled=0x0` at 1.8 GHz:

| Scenario | 6596ba3, min ms | Table | Switch |
|---|---:|---:|---:|
| 101 MP -> 720p RGB32 | 180.04 | +2.9% | +1.7% |
| 24 MP -> 1620x1080 RGB32 | 88.50 | -4.3% | -5.8% |
| 4K -> 1080p RGBA32 | 44.99 | -9.1% | -9.8% |
| 4K -> 1080p RGB24 | 32.85 | -4.8% | -11.1% |
| 4K -> 1080p RGB32 | 31.40 | -10.6% | -10.4% |
| 4K -> 1080p Grayscale8 | 15.14 | +8.5% | +7.8% |
| 4K -> 1600x900 RGB32 | 42.25 | -9.1% | -5.0% |
| 4K -> 720p RGB32 | 27.49 | -14.3% | -15.9% |
| 1080p -> 240p RGB32 | 5.53 | +2.1% | -5.7% |
| 256x144 -> 128x72 RGB32 | 0.16 | -11.8% | -10.8% |
| 24 MP -> 1620x1080 RGB32, T | 37.80 | +13.1% | +3.2% |
| 4K -> 1080p RGBA32, T | 14.03 | +7.9% | -2.7% |
| 4K -> 1080p RGB24, T | 12.69 | -5.7% | -12.4% |
| 1080p -> 240p RGB32, T | 2.83 | +7.5% | +0.8% |
| 101 MP -> 720p RGB32, T | 182.61 | +2.9% | +1.8% |

- The table's threaded losses are gone: -3% to +3%. RGB24 gains 6 more points on one thread and with threads,
  1080p -> 240p 8; 4K -> 1600x900 4 fewer.
- The table build repeats its losses for the third time. Grayscale8 is unchanged.

`perf annotate`, 4K -> 1080p RGB32 on one thread, 0044534: the window functions of GCC and Clang are 91 and 90
instructions a block of 8 dest pixels once GCC's loads are paired (experiment 46). The whole rows' pass differs: GCC adds
the sums to 0.0, Clang does not; 16 float-pipe operations per 16 bytes against 12.

The row-sum pass's first term assigned, not added to 0.0, against 0044534; GCC, three alternating rounds, 51 samples, all
`throttled=0x0` at 1.8 GHz. Its unit tests passed on the Pi:

| Scenario | 0044534, min ms | First term assigned |
|---|---:|---:|
| 101 MP -> 720p RGB32 | 182.90 | +0.0% / -0.2% |
| 24 MP -> 1620x1080 RGB32 | 83.72 | +0.0% / -0.4% |
| 4K -> 1080p RGBA32 | 40.80 | -6.1% / -6.2% |
| 4K -> 1080p RGB24 | 28.55 | -5.7% / -5.6% |
| 4K -> 1080p RGB32 | 28.24 | -7.5% / -7.4% |
| 4K -> 1080p Grayscale8 | 16.34 | -10.1% / -11.3% |
| 4K -> 1600x900 RGB32 | 40.43 | -1.1% / -1.8% |
| 4K -> 720p RGB32 | 23.32 | -5.8% / -6.2% |
| 1080p -> 240p RGB32 | 5.23 | -2.2% / -0.6% |
| 256x144 -> 128x72 RGB32 | 0.14 | -6.0% / -6.5% |
| 256x144 -> 128x72 RGBA32 | 0.18 | -6.3% / -6.1% |
| 24 MP -> 1620x1080 RGB32, T | 36.80 | +9.0% / +12.1% |
| 4K -> 1080p RGBA32, T | 13.60 | -0.9% / -0.9% |
| 4K -> 1080p RGB24, T | 11.34 | -3.6% / -0.6% |
| 1080p -> 240p RGB32, T | 2.85 | +12.2% / +12.6% |
| 101 MP -> 720p RGB32, T | 183.59 | +0.2% / +0.6% |

- The other rows, the windows longer than 8 taps included, read -1% to +1.5% on one thread.
- 1080p -> 240p with threads: 3.21-3.29 ms against 2.85-2.88 in every round. 24 MP: 41.2-42.4 against 36.8, 41.7 and
  37.8, a reference that itself moves between two levels.

1080p -> 240p, the same two builds, `perf stat` over 300 resizes each (no warm-up, no analysis), user-space counts:

| | 0044534, threads | First term assigned, threads | 0044534, one thread | First term assigned, one thread |
|---|---:|---:|---:|---:|
| Mean ms | 3.00-3.02 | 3.22-3.30 | 5.35 | 5.37 |
| Instructions | 5.47-5.48 G | 5.21-5.29 G | 5.35 G | 5.20 G |
| Cycles | 9.13-9.24 G | 9.42-9.70 G | 5.80 G | 5.75 G |
| L1D refills | 28.4-31.3 M | 38.3-40.5 M | 27.5 M | 37.6 M |
| L2 refills | 57.3-57.5 M | 54.4-55.8 M | 54.0 M | 54.1 M |

- The change runs 3-5% fewer instructions and takes 30-37% more L1D refills, with threads and without. Single-threaded
  the time is level; with threads the refills cost 7-10%.
- Sampled on `l1d_cache_refill`, one thread: the 6-tap window function takes 20% of the refills in 0044534, 44% with the
  change; the vertical sums 64% and 43%. The window function's code is the same in both builds.

Both builds again, and each with Area's strip budget capped at 24 KB (`areaStripWidthFor`, a test patch): at 1080p -> 240p
a strip's column values then take about 15 KB, half the L1D. Against 0044534, three alternating rounds, 101 samples, all
`throttled=0x0` at 1.8 GHz:

| Scenario | 0044534, min ms | First term assigned | 0044534, 24 KB strips | First term assigned, 24 KB strips |
|---|---:|---:|---:|---:|
| 101 MP -> 720p RGB32 | 182.82 | -0.1% | +17.0% | +13.6% |
| 24 MP -> 1620x1080 RGB32 | 83.20 | +1.7% | +8.7% | +13.9% |
| 4K -> 1080p RGBA32 | 40.61 | -6.0% | +10.6% | +3.0% |
| 4K -> 1080p RGB32 | 28.11 | -5.8% | +12.2% | +4.7% |
| 4K -> 1600x900 RGB32 | 40.01 | -0.9% | +10.6% | +12.6% |
| 4K -> 720p RGB32 | 23.09 | -4.2% | +12.6% | +7.1% |
| 4K -> 200x113 RGB32 | 11.66 | +2.0% | +23.6% | +24.1% |
| 4K -> 64x64 RGB32 | 10.18 | -0.6% | +26.4% | +30.4% |
| 1080p -> 240p RGB32 | 5.13 | +0.8% | +13.2% | +18.3% |
| 101 MP -> 720p RGB32, T | 183.67 | -0.0% | -21.9% | -21.9% |
| 24 MP -> 1620x1080 RGB32, T | 37.12 | +12.2% | -0.4% | +8.9% |
| 4K -> 1080p RGBA32, T | 13.42 | -0.8% | +29.7% | +32.2% |
| 4K -> 200x113 RGB32, T | 13.46 | +0.7% | -13.4% | -12.0% |
| 4K -> 200x113 RGBA32, T | 14.88 | +1.8% | -8.7% | -7.8% |
| 4K -> 64x64 RGB32, T | 12.02 | +0.7% | -3.1% | -2.8% |
| 1080p -> 240p RGB32, T | 2.79 | +9.1% | +12.1% | +16.3% |

- The first term assigned repeats both results: single-threaded 2x-3x 4-7.5% less time, threaded 1080p -> 240p and
  24 MP 9-12% more.
- 24 KB strips cost every single-threaded downscale 9-30% and threaded 1080p -> 240p and 4K -> 1080p 12-32%: they do not
  remove the change's threaded loss.
- With threads, the strongest downscales gain from the narrow strips: 101 MP -> 720p 22%, 4K -> 200x113 8-13%.

Four copies of one resize at once, one single-threaded process pinned to each core, against one process alone and against
the library's threads (pool); 0044534 against dcd9cc3, three alternating rounds, ms as the median of the rounds' means
(the four copies' mean within a round). Each run started at or below
65 C, with 6-25 samples so that no run held full load past 11 s: the SoC peaked at 73 C, no throttle flag was set, and
the clock read 1.8 GHz under load (the scratch script that became `run_concurrent_copies.py`, the same method).

| Scenario | Alone | Four at once, each | Four / alone | Pool | Four / 4 against pool |
|---|---:|---:|---:|---:|---:|
| 101 MP -> 720p RGB32 | 184.46 | 756.38 | 4.10x | 188.62 | 1.00x |
| 24 MP -> 1620x1080 RGB32 | 83.76 | 159.29 | 1.90x | 38.74 | 1.03x |
| 4K -> 1080p RGBA32 | 40.92 | 51.94 | 1.27x | 13.60 | 0.95x |
| 4K -> 1080p RGB32 | 28.32 | 49.54 | 1.75x | - | - |
| 1080p -> 240p RGB32 | 5.48 | 12.31 | 2.25x | 2.90 | 1.06x |

| Scenario | dcd9cc3 alone | Four at once | Pool |
|---|---:|---:|---:|
| 101 MP -> 720p RGB32 | -0.1% | -5.7% | +0.1% |
| 24 MP -> 1620x1080 RGB32 | +1.4% | +5.3% | +10.5% |
| 4K -> 1080p RGBA32 | -6.0% | -4.9% | +0.0% |
| 4K -> 1080p RGB32 | -5.0% | +2.1% | - |
| 1080p -> 240p RGB32 | -2.3% | +2.8% | +10.1% |

- Four single-threaded resizes at once deliver the pool's throughput within 6% (0044534): a quarter of four copies'
  time against one pooled resize.
- Next to three others, a resize takes 1.3x (RGBA32, the most arithmetic per byte) to 4.1x (101 MP) its time alone.
  101 MP takes its single-threaded time in the pool too: one core already reads all the memory the Pi gives.
- dcd9cc3's threaded loss on 24 MP and 1080p -> 240p, +10% in the pool for the fifth time, is +3% to +5% with four
  processes.
- 1080p -> 240p's four copies are not reliable: their timed parts, 25 samples of 5-12 ms, are short against each
  copy's source generation, so the copies overlap only partly. A single later round read 7.3-9.4 ms against these 12.3-12.5.

## Clang's multiply-add contraction, and Area's whole rows written out

Clang 22 with `-ffp-contract=fast` against afa4d1a, five alternating rounds, median of the rounds' ratios. No throttle flag
set during the runs, 1.8 GHz in every 5 s sample, at most 78 C. Rows within 2% left out.

| Auto (Lanczos3 / Catmull-Rom) | afa4d1a, min ms | Contraction |
|---|---:|---:|
| 4K -> 1080p RGB24 / RGB32 / RGBA32 | 133.70 / 131.49 / 160.67 | -5.8% / -5.6% / -5.6% |
| 4K -> 1600x900 RGB32 | 127.30 | -5.5% |
| 2.8 MP -> 1920x1280 RGB32 | 61.25 | -2.8% |
| 4K -> 64x64 RGB32 | 85.54 | -3.1% |
| 256x144 -> 128x72 RGB32 / RGBA32 | 0.55 / 0.66 | -6.1% / -6.9% |
| 4K -> 1080p RGBA32, T | 50.15 | -10.4% |
| 4K -> 1080p RGB24, T | 37.57 | -4.9% |
| 24 MP -> 1620x1080 RGB32, T | 92.28 | -6.4% (min to min -1.8%) |
| 4K -> 200x113 RGB32, T | 30.68 | -3.1% |

Area with the whole rows looped over: 1080p -> 240p -5%, 4K -> 1080p RGB24 +27%. The RGB24 row's hot loops have the same
instructions in both builds, 0x1c8 bytes apart; perf moved its samples from the column windows (8869 -> 7258) to the
whole rows' sums (5938 -> 11595), at the same instruction count over fixed work. The same row, ms, five rounds:

| Build | Looped over | Written out |
|---|---:|---:|
| afa4d1a | 26.4 | 25.0 |
| Contraction | 33.7 | 24.9 |
| afa4d1a, `-falign-loops=32` | 35.9-37.3 | - |
| Contraction, `-falign-loops=32` | 36.8-36.9 | 25.0-25.1 |

Written out against looped over (Area, five rounds, median of the rounds' ratios; min to min agrees within 2 points
unless given). Unlisted rows within 2.5%, but for 1080p at native size, a path the change leaves alone: median -6..-9%
under Clang, min to min within 3.6% on both compilers.

| Scenario | Clang 22, afa4d1a, min ms | Clang, written out | Clang, written out + contraction | GCC 14, afa4d1a, min ms | GCC, written out |
|---|---:|---:|---:|---:|---:|
| 4K -> 1080p RGB32 | 35.40 | -33.8% | -33.8% | 25.82 | -4.7% |
| 4K -> 1080p RGBA32 | 39.18 | -12.8% | -12.6% | 38.06 | -14.0% |
| 4K -> 1080p RGB24 | 26.28 | -6.3% | -5.8% | 27.33 | -4.0% |
| 4K -> 1080p Grayscale8 | 15.96 | -17.7% | -17.0% | 14.61 | -2.2% |
| 4K -> 1600x900 RGB32 | 41.04 | -13.6% | -13.8% | 39.39 | -5.2% |
| 24 MP -> 1620x1080 RGB32 | 87.81 | -3.2% | -5.0% | 83.42 | -2.1% (min -0.5%) |
| 256x144 -> 128x72 RGB32 | 0.17 | -31.0% | -31.5% | 0.13 | -3.0% |
| 256x144 -> 128x72 RGBA32 | 0.18 | -9.4% | -11.8% | 0.17 | -10.7% |
| 1080p -> 240p RGB32 | 5.48 | -0.2% | -5.2% | 5.21 | +0.5% |
| 720p -> 4K RGBA32, T | 26.28 | +3.5% | +2.0% (min -1.0%) | 40.60 | +1.1% |

- The loop of at most 2 rows inside the element loop ran 26.4-37 ms on the RGB24 row at four placements, written out
  25 ms at all three tried.
- Clang's afa4d1a build had 4K -> 1080p RGB32 at 35.4 ms against GCC's 25.8; written out, Clang's takes 23.4.
- Contraction against written out alone: 1080p -> 240p -5%, 24 MP -2%, the rest within 2.5%.
- The full suite passes on GCC and Clang with both changes.

## Experiments that lost

**2. An early return and register-held span state in `prepareRun`.** Both together cost 2-5% single-threaded and nothing
with threads. Clang already keeps the fields in registers, so the locals only add register pressure.

**4. Chunks of 32 and 16.** Not measured: with 5-10% noise, telling them apart from 64 would take several runs of each.
