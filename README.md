# Unfurl

An adaptive tone-shaping audio plugin. Unfurl listens to your audio, compares
its tonal balance with a target you shape, and gently pushes it there with
dynamic EQ, frequency-dependent compression and saturation.

Formats: VST3, AU and CLAP on macOS and Windows (VST3 and CLAP on Linux too).

Status: in development. See [docs/PLAN.md](docs/PLAN.md) and
[docs/PROGRESS.md](docs/PROGRESS.md).

## Building

CMake 3.25 or later and a C++20 compiler. Dependencies are fetched and pinned in
`cmake/Dependencies.cmake`.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

On Linux, install JUCE's dependencies first (the list is in
`.github/workflows/build.yml`).

The plug-ins are in `build/source/plugin/Unfurl_artefacts/Release/`.
