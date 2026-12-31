# Verification

Extraction of the production DSP snapshot at ccf0719; public baseline source
at 0ccf683 was augmented with the exact newer DSP and synthetic fixtures.

Verified on Linux with Debian GCC/G++ 14.2.0, `-O2 -std=c++20 -Wall -Wextra
-Werror -UNDEBUG` for C++ (vendor C compiled separately). The self-contained
`tests/run-gcc.sh` succeeded. Actual results:

| Check | Observed result |
|---|---|
| Vendor integrity | 23 retained source/patch hashes correct |
| Synthetic processing and SRC example | 33,352 source frames including priming, 30,066 resampled frames; RMS 0.141256 |
| SRC deterministic suite | pass; compensated 1,000-block error 1 frame; steady-state allocation assertion passed |
| Partial-prime channel history | pass |
| STFT output counter | pass |
| Signalsmith standalone header | pass |
| Full TimePitch suite | pass; first audible frame 0, transition boundary error 0, maximum automation step 0.0683538, counted allocations 0 |
| 0.5× transient | core energy fraction 0.966634, pre/post fractions 0.0168728/0.00643117; 0 secondary peaks |
| 2× transient | core energy fraction 0.997785, pre/post fractions 0.000314471/0.0000614813; 0 secondary peaks |
| Synthetic gated chord tail | 0.5× 0.00000150538; 2× 0.000162367 |

These results are from fixtures, not device benchmarks. No music listening
study was run. The SRC fixture's final aggregate counter includes allocations
from separate construction-failure checks; its steady-state assertion compares
a before/after counter and passed. It is misleading to present the aggregate
counter as an allocation count for streaming conversion.

The CMake package was independently verified on the same Linux GCC 14.2.0
host using the official CMake 3.31.6 distribution. A clean Release configuration,
build and CTest run passed all six registered tests (10.85 seconds). Installation
succeeded, including public headers, the static archive, CMake package files,
and all three upstream license notices. The separate installed-package consumer
configured via `find_package(StemWiseDSP CONFIG REQUIRED)`, built against the
installed `StemWise::DSP` target, and passed its synthetic example test (1/1).
No source-tree include or link flags were supplied to that consumer. This
qualifies those paths on this host; other platforms are not yet qualified.

A combined GNU C++ consumer of the separate mixer and DSP candidates compiled,
linked and executed. The common headers compiled in both include orders; this
is a source/ABI smoke check, not a joint real-time qualification.
