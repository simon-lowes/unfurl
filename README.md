# Unfurl

An adaptive tone-shaping audio plugin. Unfurl listens to your audio, compares
its tonal balance with a target you shape, and gently pushes it there with
dynamic EQ, frequency-dependent compression and saturation.

Formats: VST3 and CLAP on macOS, Windows and Linux; Audio Unit on macOS; plus a standalone app.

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

## Beta installers

Every CI run builds what testers download, unsigned for now (no Developer ID or
code-signing certificate yet), and checks it by installing it:

- macOS: `Unfurl-<version>-build-<run>-macOS.dmg`, holding a .pkg (AU, VST3, CLAP and the
  app as components) and the user guide (`packaging/macos/build-pkg.sh`).
- Windows: `Unfurl-<version>-build-<run>-Windows-Setup.exe`, 64-bit, Inno Setup
  (`packaging/windows/Unfurl.iss`).
- Linux: a .tar.gz of the VST3, CLAP and app.

They are the run's artifacts on GitHub Actions. The user guide is `docs/user-guide.md`;
after editing it run `tools/user_guide_html.sh` (pandoc 3.1.3), and after changing
`NOTICE.md` or a dependency run `python3 tools/third_party_licences.py`, and commit the
results (CI checks both).
