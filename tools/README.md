# Runtime tools

[Documentation](../docs/README.md)

- `tuner/`: persistent Dreamcast BBA server and Python client.
  Build with `make tools`; see [Tuner](../docs/tuner.md).
- `soundtest/`: plays a script of AICAflow calls on the host backend and on
  the console, and compares the two recordings sound by sound; see
  [Sound test](../docs/soundtest.md).
- `test/`: tuner client/server protocol tests, run by `make check`.

The asset validator is `driver/tools/afx_validate.c`; build it with
`make -C driver build/afx_validate`.

All native asset compilers, importers, bank/profile tools, authoring tests and
research utilities live in [AICAforge](https://github.com/dfchil/AICAforge).
See its [tool recipes](https://github.com/dfchil/AICAforge/blob/main/src/README.md).
