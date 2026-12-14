# image-processing

Image resizer with hand-optimized SIMD kernels for x64 and ARM64

## Resizer

- `resize()` in `resize/cimageresizer.h`: Catmull-Rom when upscaling, Lanczos3 when downscaling, chosen per axis.
  Nearest neighbor on request: each source row expanded once, 4-byte pixels upscaled in SIMD blocks, and copied to the dest rows
  that repeat it.
  Area on request: a box filter weighting each source pixel by the share of it the dest pixel covers, on the downscaled
  axes; Catmull-Rom on the others, as `Auto`. Downscales of 1.5 source pixels per dest pixel and more sum the
  whole-covered source rows as integers.
- Takes 1-4 channels of 8 bits, with any pixel stride and row stride, and an optional source rectangle.
- 2- and 4-channel images carry alpha as the last channel. The output is premultiplied; a straight-alpha source is
  premultiplied as it is read: in float by the filters, with integer SIMD by nearest neighbor and the unscaled copy.
- SIMD kernels for every pixel layout: one outline, `resize/cimageresizer_simd.inl`, compiled per instruction set against that
  set's `simd_primitives_*.h` by a `cimageresizer_simd_*.cpp`.
  - x64: AVX2 + FMA where the CPU has them, AVX on Intel's CPUs without them, SSE4.1 otherwise, chosen at runtime.
    Below SSE4.1, `resize()` refuses to run.
  - ARM64: NEON.
  - Other architectures are not supported.
  - Tight packing and RGB32 read and write whole vectors; other pixel strides convert and store pixel by pixel.
- Multithreaded through a caller-supplied `ParallelForFn`.
- The core is Qt-free. `resize/qimage_resize.h` is a header-only bridge for `QImage`.

## Layout

- `resize/`: the library, built as a static lib by `image-processing.pro`.
- `tests/`: Catch2 tests and benchmarks against `QImage::scaled`.
- `resize-comparison/`: a Qt app comparing resize implementations by speed, and by PSNR and SSIM on a round trip.
- `scripts/run_tests`: builds and runs the tests (`.bat`/`.ps1` on Windows, `.sh` elsewhere).
  - `--benchmark` runs the benchmarks instead and prints the ratio table.
  - `--debug` uses the debug build.
  - `--no-build` skips the build.
  - `--build-only` builds and runs nothing.
  - Anything else goes to the Catch2 runner.

## Dependencies

- [cpp-template-utils](https://github.com/VioletGiraffe/cpp-template-utils) header-only module - put it alongside this repo.
- Qt only for the bridge, the tests and `resize-comparison`.

## Docs

- [doc/resize-performance.md](doc/resize-performance.md): measurements behind the design, and the experiments that lost.
- [doc/throughput-ceiling.md](doc/throughput-ceiling.md): the kernels against the hardware's multiply-add ceiling.
- [doc/cpu/](doc/cpu/): per-CPU measurement logs.
- [doc/tests_spec.md](doc/tests_spec.md): test work still to add.
