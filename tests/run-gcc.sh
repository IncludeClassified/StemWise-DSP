#!/usr/bin/env bash
# Offline GNU compiler verification, including the production static archive and C allocation probe.
set -euo pipefail
cd "$(dirname "$0")/.."
build=build/gcc
mkdir -p "$build/generated/speex"
sed -e 's/@INCLUDE_STDINT@/#include <stdint.h>/' \
    -e 's/@SIZE16@/int16_t/' -e 's/@USIZE16@/uint16_t/' \
    -e 's/@SIZE32@/int32_t/' -e 's/@USIZE32@/uint32_t/' \
    third_party/speexdsp/include/speex/speexdsp_config_types.h.in > "$build/generated/speex/speexdsp_config_types.h"
dsp=src/native_engine/dsp
speex=third_party/speexdsp
source="$speex/libspeexdsp/resample.c"
compiler_flags=(-O2 -std=c++20 -Wall -Wextra -Werror -UNDEBUG -I src -I "$dsp")
speex_def=(-DOUTSIDE_SPEEX -DRANDOM_PREFIX=stemwise_speex -DFLOATING_POINT -DEXPORT=)
speex_include=(-isystem "$speex/include" -isystem "$speex/include/speex" -isystem "$speex/libspeexdsp" -isystem "$build/generated/speex")
signals_include=(-isystem third_party/signalsmith-stretch/include -isystem third_party/signalsmith-stretch/third_party/signalsmith-linear/include)
"${CC:-gcc}" -O2 "${speex_def[@]}" "${speex_include[@]}" -c "$source" -o "$build/speex.o"
"${CC:-gcc}" -O2 "${speex_def[@]}" "${speex_include[@]}" -Dcalloc=stemwise_test_calloc -Drealloc=stemwise_test_realloc -Dfree=stemwise_test_free -c "$source" -o "$build/speex_probe.o"
"${CXX:-g++}" "${compiler_flags[@]}" "${speex_def[@]}" "${speex_include[@]}" -c "$dsp/SampleRateConverter.cpp" -o "$build/SampleRateConverter.o"
"${CXX:-g++}" "${compiler_flags[@]}" "${signals_include[@]}" -c "$dsp/TimePitchProcessor.cpp" -o "$build/TimePitchProcessor.o"
"${CXX:-g++}" "${compiler_flags[@]}" -c "$dsp/TimePitchTransition.cpp" -o "$build/TimePitchTransition.o"
"${AR:-ar}" rcs "$build/libstemwise_dsp.a" "$build/SampleRateConverter.o" "$build/TimePitchProcessor.o" "$build/TimePitchTransition.o" "$build/speex.o"
"${CXX:-g++}" "${compiler_flags[@]}" examples/synthetic.cpp "$build/libstemwise_dsp.a" -lm -o "$build/synthetic_example"
"${CXX:-g++}" "${compiler_flags[@]}" "${signals_include[@]}" tests/TimePitchProcessorTest.cpp "$build/libstemwise_dsp.a" -lm -o "$build/time_pitch_test"
"${CXX:-g++}" "${compiler_flags[@]}" tests/SampleRateConverterTest.cpp "$build/SampleRateConverter.o" "$build/speex_probe.o" -lm -o "$build/sample_rate_test"
"${CXX:-g++}" "${compiler_flags[@]}" -isystem third_party/signalsmith-stretch/third_party/signalsmith-linear tests/SignalsmithHeaderTest.cpp -o "$build/signalsmith_header_test"
python3 -B tests/verify_vendor.py
"$build/synthetic_example"
"$build/sample_rate_test"
"$build/time_pitch_test" --partial-prime-channels
"$build/time_pitch_test" --stft-counter
"$build/signalsmith_header_test"
"$build/time_pitch_test"
