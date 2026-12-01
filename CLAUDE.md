# Unfurl: working notes for Claude

- Product: an adaptive tone-shaping plugin (dynamic EQ towards a target
  balance, frequency-dependent compression, saturation). macOS and Windows;
  VST3, AU, CLAP (AAX later). Full plan: `docs/PLAN.md`; work milestone by
  milestone and tick them off in `docs/PROGRESS.md`.
- Clean room: never reverse-engineer, decompile, hook or import anything from
  oeksound Bloom or any other commercial plugin. Design from public DSP
  knowledge only. See "Clean-room rules" in `docs/PLAN.md`.
- `source/engine/` must stay JUCE-free and real-time safe: no allocation,
  locks or I/O on the audio path. Every engine component gets Catch2 tests.
- Mirror `simon-lowes/Drenched` for build, CI, packaging and conventions where
  sensible; read its `CLAUDE.md`, `CMakeLists.txt` and `cmake/` first.
- Old sessions must load and sound the same once v0.1 ships: a new
  parameter's default is how the plugin played before it.
- Licences: only MIT, BSD, zlib, ISC, Apache, BSL or bought licences. Never
  GPL, LGPL (unless dynamically linked and approved), or non-commercial code.
  Record each dependency in `NOTICE.md`.
- Style: JUCE-style formatting (Allman braces, a space before call
  parentheses), 4-space indent, `unfurl` namespace.
- One branch per repo besides short-lived PR branches; keep CI green.
