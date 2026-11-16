# HumScribe

Turn humming, singing, beatboxing, drums and instrument recordings into editable MIDI:
**Record → Analyze → Export MIDI.** VST3 plugin (FL Studio first) and standalone app for Windows.

* **Users:** run the installer, then read the [User Manual](docs/User-Manual.html) and the
  [Installation Guide](docs/Installation-Guide.md).
* **Developers:** [Build Instructions](docs/Build-Instructions.md) · [Architecture](docs/03-architecture.md)

## Documentation

| Document | Contents |
|---|---|
| [01 Reference video analysis](docs/01-reference-video-analysis.md) | The reference product, its gaps, and the functional requirements |
| [02 Research and skills](docs/02-research-and-skills.md) | Skill discovery, algorithm and library comparison, licensing |
| [03 Architecture](docs/03-architecture.md) | Modules, threads, the two-stage engine, failure containment |
| [User Manual](docs/User-Manual.html) | For end users |
| [Installation Guide](docs/Installation-Guide.md) | Install, DAW setup, troubleshooting |
| [Build Instructions](docs/Build-Instructions.md) | Building, testing, packaging |
| [Performance Report](docs/Performance-Report.md) | CPU, memory, latency, before/after optimisation |
| [DAW Compatibility](docs/DAW-Compatibility.md) | What was verified, and what remains untested |
| [QA pass 1](docs/qa/QA-Report-pass1.md) / [QA pass 2](docs/qa/QA-Report-pass2.md) | Independent QA reports |
| [Release Notes](docs/Release-Notes.md) | Version 1.0.0 |
| [Development log](docs/DEVLOG.md) | Decisions and history |

## Layout

```
core/      transcription engine (C++17, no JUCE): voice (pYIN), drums, Basic Pitch via ONNX Runtime, MIDI
plugin/    JUCE 9 plugin: processor, editor, piano roll
tools/     hs_cli command-line converter
tests/     engine, AI, processor, UI and QA test suites
installer/ Inno Setup script and licence notices
scripts/   fetch-deps.ps1, package-windows.ps1
models/    Basic Pitch model (Apache-2.0)
```

## Licence note
HumScribe is built on JUCE. JUCE is available under AGPLv3 or a commercial licence; a commercial
JUCE licence is required to distribute HumScribe closed-source. Third-party notices are in
[installer/THIRD-PARTY-NOTICES.txt](installer/THIRD-PARTY-NOTICES.txt).
