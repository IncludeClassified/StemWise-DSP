# ElasticAudioDSP → StemBus: one synthetic PCM pipeline

This independent C++20/CTest example connects the actual public libraries
from their v0.1.0 releases:

- ElasticAudioDSP: [3518eb2](https://github.com/IncludeClassified/ElasticAudioDSP/tree/3518eb2d042d22d05790c00947193bcbdfc8ac62)
- StemBus: [6c923af](https://github.com/IncludeClassified/StemBus/tree/6c923af2d72ed15d3ed954a49c14b3a903c02ec1)

It generates two diagnostic oscillators and their known stereo sum. The libraries
pack the aligned Original/stem buses, tune the multibus at 0.875× tempo and +2
semitones, add a source-mapped authored beat grid, and mix the resulting buses
to stereo. The second stem is intentionally withheld during the latter half.
The host declares that stem unavailable in the readiness mask, and the final
mixer must use Original instead of exposing a partial stem mix.

`TimePitchProcessor`'s priming read-ahead is accounted separately. The authored
source interval progresses at 7/8 of the output-frame clock; it does not jump
ahead by the priming offset. Irregular block sizes exercise fractional source
consumption. The click contribution exposed by the mixer is subtracted when
checking music samples against the processed bus gain sums. The actual output
is also checked to be finite and bounded. The test does not use an audio device.

## Build and run

Get the exact public sources first (network needed only for this step). From
this example directory:

```sh
mkdir -p build/public-releases
git clone https://github.com/IncludeClassified/ElasticAudioDSP.git build/public-releases/ElasticAudioDSP
git -C build/public-releases/ElasticAudioDSP checkout --detach 3518eb2d042d22d05790c00947193bcbdfc8ac62
git clone https://github.com/IncludeClassified/StemBus.git build/public-releases/StemBus
git -C build/public-releases/StemBus checkout --detach 6c923af2d72ed15d3ed954a49c14b3a903c02ec1
```

Then use CMake ≥3.22 and a C/C++20 toolchain; the rest is offline:

```sh
cmake -S build/public-releases/ElasticAudioDSP -B build/dsp \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DSTEMWISE_DSP_BUILD_EXAMPLE=OFF
cmake --build build/dsp --parallel 2
cmake --install build/dsp --prefix "$PWD/build/install-dsp"

cmake -S build/public-releases/StemBus -B build/mixer \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DSTEMWISE_BUILD_EXAMPLES=OFF
cmake --build build/mixer --parallel 2
cmake --install build/mixer --prefix "$PWD/build/install-mixer"

cmake -S . -B build/chained -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$PWD/build/install-dsp;$PWD/build/install-mixer"
cmake --build build/chained --parallel 2
ctest --test-dir build/chained --output-on-failure
./build/chained/chained_pcm
```

The consumer uses only the public installed headers and CMake targets
`StemWise::DSP` and `StemWise::Mixer`; no copied runtime code or internal
test hook is used. On other platforms, consult their toolchain's normal CMake
build configuration and executable-location conventions.

## Observed result

Verified in a clean Linux release build of official public source archives at
the exact commits above using CMake 3.31.6 and GCC 14.2.0. CTest passed 1/1.

| Check | Observed |
|---|---:|
| Read-ahead frames | 4,680 |
| Consumed after prime | 14,336 |
| Total source read | 19,016 |
| Post-DSP output / stereo frames | 16,384 / 16,384 |
| Authored grid onsets, output frame indices | 2,048; 8,192; 12,288 |
| Explicit missing stem blocks | 60 |
| Safe Original fallback output frames | 8,192 |
| Ready / settled fallback sample checks | 16,384 / 15,904 |
| Maximum ready/fallback music error | 7.45×10⁻⁹ / 7.45×10⁻⁹ |
| Music discontinuity at fallback boundary | 7.45×10⁻⁹ |
| Final PCM RMS | 0.046226 |

This is a deterministic synthetic integration example and a frame-accounting,
source-mapping, gain, and fallback check. It does **not** establish real-song
sound quality, Android-device performance, latency, separation accuracy,
decoder behavior, automatic readiness detection, or real-world playback
reliability. The caller explicitly supplies readiness; the test checks what
the mixer does with that information.
