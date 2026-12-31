cmake_minimum_required(VERSION 3.22)
project(StemWiseDSPInstalledConsumer LANGUAGES CXX)
find_package(StemWiseDSP CONFIG REQUIRED)
include(CTest)
# This is the public example compiled against the installed library and public
# include directories only; deliberately no source-tree include or link flags.
add_executable(installed_dsp_example ../../examples/synthetic.cpp)
target_link_libraries(installed_dsp_example PRIVATE StemWise::DSP)
add_test(NAME installed_dsp_example COMMAND installed_dsp_example)
