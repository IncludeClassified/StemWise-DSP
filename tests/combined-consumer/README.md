# Combined installed-package smoke test

Install StemWise DSP and StemWise Mixer to separate prefixes using each repository's documented CMake command, then:

```sh
cmake -S tests/combined-consumer -B build/combined-consumer -DCMAKE_PREFIX_PATH="/absolute/dsp/prefix;/absolute/mixer/prefix"
cmake --build build/combined-consumer
ctest --test-dir build/combined-consumer --output-on-failure
```

Both executable tests instantiate the production mixer and time/pitch processor in opposite header orders, and check neutral control admission. Both passed against local clean installed packages with CMake 3.31.6 and GNU C++ 14.2. This does not test mixing through DSP or hardware I/O.
