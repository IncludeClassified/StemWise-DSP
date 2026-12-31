cmake_minimum_required(VERSION 3.22)
project(StemWiseDSP VERSION 0.1.0 LANGUAGES C CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
option(STEMWISE_DSP_BUILD_EXAMPLE "Build the synthetic PCM example" ON)

set(INCLUDE_STDINT "#include <stdint.h>")
set(SIZE16 int16_t)
set(USIZE16 uint16_t)
set(SIZE32 int32_t)
set(USIZE32 uint32_t)
configure_file(third_party/speexdsp/include/speex/speexdsp_config_types.h.in
    generated/speex/speexdsp_config_types.h @ONLY)
set(speex_definitions OUTSIDE_SPEEX RANDOM_PREFIX=stemwise_speex FLOATING_POINT EXPORT=)
set(speex_source third_party/speexdsp/libspeexdsp/resample.c)
set(speex_includes
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/speexdsp/libspeexdsp"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/speexdsp/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/speexdsp/include/speex"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/speex")
set(signalsmith_includes
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch/third_party/signalsmith-linear/include")
set(dsp_path src/native_engine/dsp)

add_library(stemwise_dsp STATIC ${dsp_path}/SampleRateConverter.cpp
    ${dsp_path}/TimePitchProcessor.cpp ${dsp_path}/TimePitchTransition.cpp ${speex_source})
add_library(StemWise::DSP ALIAS stemwise_dsp)
set_target_properties(stemwise_dsp PROPERTIES EXPORT_NAME DSP POSITION_INDEPENDENT_CODE ON)
target_compile_features(stemwise_dsp PUBLIC cxx_std_20)
target_compile_definitions(stemwise_dsp PRIVATE ${speex_definitions})
target_include_directories(stemwise_dsp PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/stemwise_dsp>)
target_include_directories(stemwise_dsp SYSTEM PRIVATE ${speex_includes} ${signalsmith_includes})
if(UNIX)
    target_link_libraries(stemwise_dsp PRIVATE m)
endif()

if(STEMWISE_DSP_BUILD_EXAMPLE)
    add_executable(stemwise_dsp_example examples/synthetic.cpp)
    target_link_libraries(stemwise_dsp_example PRIVATE StemWise::DSP)
endif()

if(BUILD_TESTING)
    function(strict_cpp target)
        target_compile_features(${target} PRIVATE cxx_std_20)
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /WX /wd4324 /UNDEBUG)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -UNDEBUG)
        endif()
    endfunction()
    add_executable(time_pitch_test tests/TimePitchProcessorTest.cpp)
    target_include_directories(time_pitch_test PRIVATE ${dsp_path})
    target_include_directories(time_pitch_test SYSTEM PRIVATE ${signalsmith_includes})
    target_link_libraries(time_pitch_test PRIVATE StemWise::DSP)
    strict_cpp(time_pitch_test)
    add_test(NAME time_pitch COMMAND time_pitch_test)
    add_test(NAME partial_prime_channels COMMAND time_pitch_test --partial-prime-channels)
    add_test(NAME stft_counter COMMAND time_pitch_test --stft-counter)
    # Probe build maps allocation calls in the vendor source to the fixture's counting hooks.
    add_library(speex_probe STATIC ${speex_source})
    target_compile_definitions(speex_probe PRIVATE ${speex_definitions}
        calloc=stemwise_test_calloc realloc=stemwise_test_realloc free=stemwise_test_free)
    target_include_directories(speex_probe PRIVATE ${speex_includes})
    add_executable(sample_rate_test tests/SampleRateConverterTest.cpp ${dsp_path}/SampleRateConverter.cpp)
    target_compile_definitions(sample_rate_test PRIVATE ${speex_definitions})
    target_include_directories(sample_rate_test PRIVATE src ${dsp_path})
    target_include_directories(sample_rate_test SYSTEM PRIVATE ${speex_includes})
    target_link_libraries(sample_rate_test PRIVATE speex_probe)
    if(UNIX)
        target_link_libraries(sample_rate_test PRIVATE m)
    endif()
    strict_cpp(sample_rate_test)
    add_test(NAME sample_rate COMMAND sample_rate_test)
    add_executable(signalsmith_header_test tests/SignalsmithHeaderTest.cpp)
    target_include_directories(signalsmith_header_test SYSTEM PRIVATE
        third_party/signalsmith-stretch/third_party/signalsmith-linear)
    strict_cpp(signalsmith_header_test)
    add_test(NAME signalsmith_header COMMAND signalsmith_header_test)
    if(STEMWISE_DSP_BUILD_EXAMPLE)
        add_test(NAME synthetic_example COMMAND stemwise_dsp_example)
    endif()
    set_tests_properties(time_pitch partial_prime_channels sample_rate PROPERTIES TIMEOUT 300)
endif()

install(TARGETS stemwise_dsp EXPORT StemWiseDSPTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES src/StemRoleLimits.h src/StemwiseMultibus.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/stemwise_dsp")
install(FILES ${dsp_path}/SampleRateConverter.h ${dsp_path}/TimePitchProcessor.h ${dsp_path}/TimePitchTransition.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/stemwise_dsp/native_engine/dsp")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/StemWiseDSP")
install(FILES third_party/speexdsp/COPYING DESTINATION "${CMAKE_INSTALL_DATADIR}/StemWiseDSP/licenses" RENAME SpeexDSP.txt)
install(FILES third_party/signalsmith-stretch/LICENSE.txt DESTINATION "${CMAKE_INSTALL_DATADIR}/StemWiseDSP/licenses" RENAME SignalsmithStretch.txt)
install(FILES third_party/signalsmith-stretch/third_party/signalsmith-linear/LICENSE.txt DESTINATION "${CMAKE_INSTALL_DATADIR}/StemWiseDSP/licenses" RENAME SignalsmithLinear.txt)
install(EXPORT StemWiseDSPTargets NAMESPACE StemWise:: DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/StemWiseDSP")
configure_package_config_file(cmake/StemWiseDSPConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/StemWiseDSPConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/StemWiseDSP")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/StemWiseDSPConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/StemWiseDSPConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/StemWiseDSPConfigVersion.cmake" DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/StemWiseDSP")
