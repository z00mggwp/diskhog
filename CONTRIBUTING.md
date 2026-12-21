# Contributing

Thanks for helping!

1. Build: `cmake -S . -B build && cmake --build build`.
2. Test: `ctest --test-dir build --output-on-failure`. Add a test in `tests/tests.cpp` for new behaviour.
3. Code must build without warnings on GCC, Clang and MSVC (CI uses `-DDISKHOG_WERROR=ON`).
4. Keep it dependency-free.

By contributing you agree your work is released under the MIT license.
