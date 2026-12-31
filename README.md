# ElasticAudioDSP

[![Build and tests](https://github.com/IncludeClassified/ElasticAudioDSP/actions/workflows/ci.yml/badge.svg)](https://github.com/IncludeClassified/ElasticAudioDSP/actions/workflows/ci.yml)

**Keep music on a single timeline while changing tempo and pitch.**

For practice players, transcription tools and audio applications, independent speed and pitch changes are difficult at boundaries and on attacks. ElasticAudioDSP packages the actual streaming processing, adaptive waveform overlap, pitch transitions and pinned stereo resampling components with runnable synthetic tests. The Linux host tests include precise output counters and transition-boundary checks; they do not establish subjective quality on every recording.

The existing CMake package and C++ symbols are kept unchanged to preserve the tested integration API.

A C++20 extraction of the audio processing used in StemWise: streaming tempo and
pitch processing, transitions across the direct and processed paths, and stereo
sample-rate conversion. This repository contains the production algorithm sources,
the pinned dependencies and their local patches, and synthetic regression fixtures.
It does not implement the media player, decode music files, separate stems, own
an audio device, provide a mixer, or include songs or trained models.

## Capabilities

- Interleaved float PCM; stereo through the bounded multibus width, with a fixed
  stride and an active-channel control that preserves existing channel state.
- Tempo from 0.5× to 2×, independent pitch from −12 to +12 semitones. A neutral
  virgin timeline is bit-exact; a processed timeline retains its history even
  when controls return to neutral.
- At 48 kHz, an adaptive waveform-overlap path shares one timeline across buses
  with the continuously running spectral path, gated by voiced-content analysis
  and attack protection. Fractional interpolation uses a prepared filter bank.
- A bounded, constant-sum raised-cosine transition for caller-aligned direct and
  processed audio.
- Stereo SRC uses a pinned, namespaced SpeexDSP implementation; matching rates
  bypass it bit-exactly. Partial conversion reports exact counts; a caller may
  retry the unconsumed suffix. Nominal range is 8–384 kHz.
- Constrained allocations and reported latency/consumption on a render worker.
  This is not an audio-device callback API.

## Build

Requires CMake 3.22 or newer and a C/C++20 toolchain. The included libraries are
vendored; compilation does not download anything.

```sh
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake --parallel
ctest --test-dir build/cmake --output-on-failure
```

The SDK can be installed with:

```sh
cmake --install build/cmake --prefix /your/install/prefix
```

Use `find_package(StemWiseDSP CONFIG REQUIRED)` and link to `StemWise::DSP`.
The CI installed-package consumer uses `find_package` in a separate build and runs
the synthetic example against the installed SDK. The public include path supports `<native_engine/dsp/TimePitchProcessor.h>`,
`<native_engine/dsp/SampleRateConverter.h>`, and
`<native_engine/dsp/TimePitchTransition.h>`.

For a GNU Linux host without CMake, the tested offline compiler entry point is:

```sh
bash tests/run-gcc.sh
```

This compiles a static library and links the example and regression tests to the
same processing source. It also verifies the exact retained vendor files and
patches, including the Speex-specific allocation-probe build.

## Example

`examples/synthetic.cpp` drives production `TimePitchProcessor` at 0.875×,
+2 semitones, then resamples its diagnostic-sinusoid output from 48 to 44.1 kHz.
It checks finite PCM, consumed/produced frame accounting and nonzero output.

For your own PCM, create one owner-thread processor, set controls, check
`primeRequirements()` and call `prime()` with sufficient lookahead if
required. A successful prime returns the input offset for subsequent calls.
For every output block, ask `requiredInputFrames()` and submit precisely the
required prefix (or a larger available region). Advance only by
`inputFramesConsumed`, not by the requested output count. On seek or discontinuity,
reset and prime the new timeline. See the public headers for statuses and
buffer bounds; callers must not continue from a failed prime or processing result.

## Evidence and limitations

See [verification](VERIFICATION.md) for actual synthetic results and limitations.
This is an extraction, not a claim that synthetic signals prove subjective
quality on arbitrary music. No Android-device, cross-platform, real-recording,
or latency-under-load qualification is claimed.

## Source and licensing

First-party files in this standalone extraction are MIT-licensed; see
[LICENSE](LICENSE). This applies to the extraction, not to the private StemWise
project as a whole. The three vendored components
retain their own notices: Signalsmith Stretch, Signalsmith Linear and SpeexDSP.
See [PROVENANCE.md](PROVENANCE.md) and `third_party/vendor-sources.json`.

Related standalone libraries:
- [SungAlign](https://github.com/IncludeClassified/SungAlign): alignment engine and related evaluation.
- [StemBus](https://github.com/IncludeClassified/StemBus): the separate native mixing component.

## Using both native libraries

The mixer and DSP can be linked into one C++20 consumer. A local clean CMake 3.31.6 test against both installed packages passed in both public-header include orders. See the [combined consumer](https://github.com/IncludeClassified/ElasticAudioDSP/tree/main/tests/combined-consumer) for the commands; this tests coexistence, not audio-device scheduling.

### Working audio pipeline example

[Run the chained PCM fixture](examples/chained-consumer/README.md): an independently installed StemBus and ElasticAudioDSP processed 16,384 stereo output frames, verified three authored beat onsets and 8,192 safe Original-fallback frames. The Linux host fixture passed; this is synthetic integration, not a device or music-quality benchmark.
