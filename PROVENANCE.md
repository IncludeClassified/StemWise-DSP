# Source and vendor provenance

The first-party source closure is taken from StemWise's current production DSP
source snapshot (ccf0719). The earlier released public extraction at 0ccf683
provides the existing MIT license and retained vendored dependencies. The
MIT license is applied to first-party files in this standalone extraction;
it does not assert an MIT license for the complete private project. No
recordings, private telemetry, production configuration, binaries, app signing
material or operational data are part of this extraction.

The first-party API and implementation are preserved. The extraction adds
standalone build/test packaging and a synthetic example, and wraps two shared
headers with common stable guards so the separately packaged mixer and DSP can
be included in one translation unit. The package manifest retains only
included vendors, not unrelated media codecs. Test and build files are
separated from runtime library source.

Exact-origin source blob hashes before extraction-only header-guard changes or
vendor-manifest filtering:

| Candidate path | Original source path | Git blob SHA |
|---|---|---|
| `src/StemRoleLimits.h` | `StemWise/audio-engine/src/main/cpp/StemRoleLimits.h` | `4d268060f5941605bcd0885a8bb4b8b38fa94dbc` |
| `src/StemwiseMultibus.h` | `StemWise/audio-engine/src/main/cpp/StemwiseMultibus.h` | `6b5078c77273bde6ac695d834562823be5914083` |
| `src/native_engine/dsp/TimePitchProcessor.cpp` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/TimePitchProcessor.cpp` | `695ad6b3ede2415427347712fd0bd6f50a990ff2` |
| `src/native_engine/dsp/TimePitchProcessor.h` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/TimePitchProcessor.h` | `c5c0cf1fe800b93925f6db61fd8ad56571b7cffc` |
| `src/native_engine/dsp/TimePitchTransition.cpp` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/TimePitchTransition.cpp` | `2ac910c477ef11728ea489388dddfb263cb485f2` |
| `src/native_engine/dsp/TimePitchTransition.h` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/TimePitchTransition.h` | `d0927dd62b2a8dd539190014ef063489541b2ba2` |
| `src/native_engine/dsp/SampleRateConverter.cpp` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/SampleRateConverter.cpp` | `7478d09c5b4c5be7f300b2acf8e7b1587550865b` |
| `src/native_engine/dsp/SampleRateConverter.h` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/SampleRateConverter.h` | `342b6a844df9e1dc360f0165b0280df654cb5626` |
| `src/native_engine/dsp/WaveformOverlap.h` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/WaveformOverlap.h` | `061dd042ed9ab3a2c147de74b2cd85c4ce6fd9bf` |
| `src/native_engine/dsp/PitchInterpolation.h` | `StemWise/audio-engine/src/main/cpp/native_engine/dsp/PitchInterpolation.h` | `90402d34e9d9e5236595e7170bbb0a10df6efdaf` |
| `third_party/signalsmith-stretch/signalsmith-stretch.h` | `StemWise/audio-engine/src/main/cpp/third_party/signalsmith-stretch/signalsmith-stretch.h` | `b934f7781fab69a6a149d0442fd46d9a3713a75e` |
| `third_party/patches/signalsmith-stretch-local-phase.patch` | `StemWise/audio-engine/src/main/cpp/third_party/patches/signalsmith-stretch-local-phase.patch` | `dc93f2b4165d8f091708f9f6fa3ad954291aaf8f` |
| `third_party/vendor-sources.json` | `StemWise/audio-engine/src/main/cpp/third_party/vendor-sources.json` | `ccc95df8165afe7b4cf06c11c54cb69061744fce` |
| `tests/TimePitchProcessorTest.cpp` | `Test suite/native/TimePitchProcessorTest.cpp` | `1dfecf6f060e24a5785977f7dee5ad06f96835d8` |
| `tests/SampleRateConverterTest.cpp` | `Test suite/native/SampleRateConverterTest.cpp` | `7430aa1a15eb06ed9a01341ca9711d07ba9a1f5f` |
| `tests/SignalsmithHeaderTest.cpp` | `Test suite/native/SignalsmithHeaderTest.cpp` | `2a1f28378362f78ecfc073cb80be838b4b4cb78c` |
| `tests/AllocationProbeAttributes.h` | `Test suite/native/AllocationProbeAttributes.h` | `7c2f418dac6851216ca3ba24b8b943a531e415e2` |
| `tests/AllocationProbeStorage.h` | `Test suite/native/AllocationProbeStorage.h` | `28d7600f79b0f24931d6a8f3817453679e245226` |
| `third_party/patches/signalsmith-stretch-block-controls.patch` | `StemWise/audio-engine/src/main/cpp/third_party/patches/signalsmith-stretch-block-controls.patch` | `0efd5e6eff4ac74ee19b6a7b302f18e32ebf6430` |

Signalsmith Stretch, Signalsmith Linear and SpeexDSP pinned upstream URLs,
versions, commits, source hashes, and patch hashes are in
`third_party/vendor-sources.json`. License text is retained at each component:
`third_party/signalsmith-stretch/LICENSE.txt`,
`third_party/signalsmith-stretch/third_party/signalsmith-linear/LICENSE.txt`,
and `third_party/speexdsp/COPYING`.

The local verification checks the source inventory and the recorded exact
hashes; it does not independently refetch and reconstruct the upstream
dependencies. A separate optional upstream reconstruction path exists in
`tests/verify_vendor.py`.
