# Phase 2 — Skill discovery and technical research

Date: 2026-11-15. Everything below was checked on this machine or against the linked
sources on that date; items marked *(prior knowledge)* were not re-verified.

## 1. Environment found

| Item | Result |
|---|---|
| OS / CPU / RAM | Windows 11 Pro 10.0.26200, Ryzen 5 2400G (4C/8T), 32 GB |
| Compiler | Visual Studio Build Tools 2022, MSVC 14.44, Windows SDK 10.0.26100 |
| CMake / Ninja | 3.31.6 / bundled with Build Tools (not on PATH) |
| Python | 3.12 with numpy 2.5.4 and onnxruntime 1.31.1 (enough for reference checks) |
| Git, gh, ffmpeg, node | present |
| **DAWs** | **None installed.** Only "FL Studio ASIO" exists under `Program Files\Image-Line`. No REAPER, Ableton, Cubase. |
| Audio devices | USB Audio Device, Realtek HD Audio |
| Inno Setup | not installed (needed for the installer) |

**Consequence:** in-DAW testing cannot be done on this machine. Host compatibility is
verified with `pluginval` (the industry-standard VST3 validator) and the standalone app; FL
Studio itself remains an untested target until it is installed.

## 2. Claude Code skill discovery

| Where searched | Result |
|---|---|
| Skills enabled on this account (`SearchSkills`: JUCE, audio plugin, DSP, C++, CMake, VST3, MIDI, ONNX) | **No matches** |
| Anthropic plugin directory (`SearchPlugins`: audio plugin, JUCE, C++, CMake, DSP, ML, testing, installer) | Nothing audio- or C++-plugin-related (results were WordPress, Flutter, Drupal, generic "Engineering"/"Testing") |
| Built-in skills in this session | `code-review` (used for the QA pass), `run`, `security-review`; document skills are irrelevant here |
| Community skills found on the web | `iPlug3/audio-plugin-dev-skills` (pluginval/validator wrappers, MIT), `yebot/juce-dev-team`, `danielraffel` juce-dev (scaffolding + signing), "JUCE best practices" SKILL.md, `shortwavlabs/agent-skills` juce-plugin, "Sonic Skills" (JUCE forum) |

### Evaluation and decision: no third-party skill installed

| Criterion | Finding |
|---|---|
| Relevance | Good on paper: realtime-safety checklists, pluginval wrappers, CMake scaffolding. |
| Security | A skill is a set of instructions and scripts that run with this session's permissions. These are unreviewed community repositories with no publisher verification. |
| Currency | Written against JUCE 7/8. JUCE **9.0.5** is current and has breaking changes (message-box API, `Drawable`, window creation). Stale guidance is worse than none. |
| Marginal value | What they wrap is available first-hand: `pluginval` (downloaded from Tracktion's releases), JUCE's own `docs/CMake API.md` and module sources (now in `third_party/JUCE`), ONNX Runtime's C API header. |

**Alternatives used instead (per the brief's fallback rule):** official documentation and
source in the pinned dependency trees, `pluginval` run directly, a dependency-free test
harness in `tests/harness`, and independent review agents for QA.

## 3. Existing solutions

| Product | Approach | Limits relevant to us |
|---|---|---|
| noteGRABBER2 (reference) | Live pitch map + threshold, drag MIDI | Samples only; no voice, drums, import; activation |
| **NeuralNote** (open source, Apache-2.0) | Basic Pitch model; drag MIDI; file drop | States it cannot transcribe in real time; no drum mode; no voice-specific tracker |
| Spotify **Basic Pitch** (Apache-2.0) | ~17k-parameter CNN on harmonic CQT; polyphonic, instrument-agnostic | 2 s windows, 11.6 ms frames; weaker on dense mixes and percussion |
| Ableton "Convert Melody/Harmony/Drums to MIDI" *(prior knowledge)* | Three separate converters | Live only |
| FL Studio Edison / NewTone *(prior knowledge)* | Built-in audio→score | Monophonic bias, no drums-to-GM |
| Melodyne (DNA) *(prior knowledge)* | Commercial polyphonic analysis | Price, weight |
| Dubler 2 *(prior knowledge)* | Realtime voice→MIDI with per-user calibration | Subscription/hardware focus |

Take-away: nobody in the low-cost space combines a **humming-specific** tracker, **drums**
and a **polyphonic model** behind one three-button workflow.

## 4. Algorithm comparison

### Monophonic pitch (voice / humming)
| Method | Accuracy on voice | Cost | Licence / risk | Verdict |
|---|---|---|---|---|
| FFT peak / HPS | Poor: octave errors, 43 Hz bins at 1024/44.1k | Very low | none | Rejected |
| YIN | Good on clean voice; hard voiced/unvoiced decision; octave jumps on breathy onsets | Low | algorithm only | Superseded |
| **pYIN** (YIN candidates + HMM/Viterbi) | Best classical method; smooth track, voicing probability per frame | Low (tens × real time) | algorithm only, own implementation | **Selected** |
| CREPE (full) | Excellent, robust to noise | 22 M params; heavy on CPU | MIT; large model | Rejected (weight) |
| CREPE tiny / other small nets | Good | Moderate | need to source and validate weights | Not needed for v1 |
| Basic Pitch on voice | Works, but 1-semitone bins, splits vibrato, no voicing track | Moderate | Apache-2.0 | Used for polyphonic only |

pYIN gives exactly the frame-wise data the two-stage design needs (pitch, voicing
probability, level, onset strength), so every voice control re-decodes without re-analysis.

### Polyphonic (instrument / samples)
**Basic Pitch `nmp.onnx`** — verified locally: 230,444 bytes, SHA-256
`2c3c1d14…a0ec`; input `serving_default_input_2:0` `[N, 43844, 1]` float (2 s at 22.05 kHz
minus 256); outputs `StatefulPartitionedCall:1` note `[N,172,88]`, `:2` onset `[N,172,88]`,
`:0` contour `[N,172,264]`. Windows overlap by 30 frames; 15 frames are trimmed from each
side when stitching. Runs with **ONNX Runtime 1.32.0** (MIT) on CPU.

### Drums
| Option | Verdict |
|---|---|
| Neural ADT models (e.g. ADTOF) | Licences are non-commercial (CC BY-NC-SA) or models are large; rejected for a redistributable plugin |
| **Band-wise onset detection + feature rules** (low/mid/high spectral flux, centroid, decay, tonalness) | **Selected.** Handles simultaneous kick+hat, zero model weight, transparent failure modes. Per-hit class scores drive the "uncertain" flag in the UI. |

Documented limit: works on isolated drum loops, beatboxing and single hits; not on full mixes.

### Onsets, offsets, tempo
Spectral-flux onset envelope (log-compressed, half-wave rectified) for attack detection;
offsets from voicing/level for voice and from note posteriors for polyphonic; tempo by
autocorrelation of the onset envelope with a log-normal prior around 115 BPM (60–200 BPM),
with a note-grid fallback. Tempo octave errors (half/double) are inherent and the tempo is
user-overridable.

## 5. Framework and format decisions

| Decision | Choice | Why |
|---|---|---|
| Framework | **JUCE 9.0.5** (pinned) | Current release; CMake-native; VST3/AU/Standalone from one target |
| Formats | **VST3 + Standalone** on Windows; AU added on macOS | FL Studio loads VST3. JUCE 9's `FORMATS` list is `Standalone Unity VST3 AU AUv3 AAX VST LV2` — **no native CLAP**; `clap-juce-extensions` is not yet confirmed against JUCE 9, so CLAP is deferred |
| Plugin type | Audio effect with MIDI output | Sits on a mixer track like the reference; MIDI out lets hosts route the preview to an instrument |
| Inference | ONNX Runtime prebuilt shared library, **opened dynamically by absolute path** (`LoadLibraryExW`) via the C API with `ORT_API_MANUAL_INIT` | No import-lib dependency; avoids the well-known clash with other plugins' or System32's `onnxruntime.dll`; if it fails, voice and drum modes still work |
| Model delivery | Embedded as JUCE binary data | 230 KB; no downloader, no network, no first-run wait |
| C runtime | Static (`/MT`) for the plugin and app | No VC++ redistributable needed for our binaries. ONNX Runtime itself needs the VC++ runtime; the installer ships app-local copies next to it |
| Build | CMake ≥ 3.22, Visual Studio 17 2022 generator | Works with the installed Build Tools without environment scripts |
| Installer | Inno Setup 6 | Free, scriptable, standard for Windows plugins |
| CI | GitHub Actions matrix (Windows build+tests+pluginval+installer; macOS build) | macOS cannot be built locally |
| Python | Only for reference checks of the ONNX model | End users never need it |

## 6. Licensing — needs your attention

* **JUCE is dual-licensed: AGPLv3 or the commercial JUCE 9 licence.** JUCE's README carries a
  notice asking AI tools to tell users that a commercial licence may be required, and that is
  accurate here: if HumScribe is distributed **closed-source**, you must hold a JUCE licence
  (see <https://juce.com/get-juce/> for tiers and revenue limits) and accept its EULA. If it
  is released as open source under AGPLv3, no JUCE licence is needed. Nothing in the code
  depends on which you choose; this project has not accepted the EULA on your behalf.
* Basic Pitch model and code: Apache-2.0 (attribution + NOTICE). ONNX Runtime: MIT.
* The VST3 SDK is bundled inside JUCE under its own terms; "VST" is a Steinberg trademark.
* `pluginval` is GPLv3 and is used only as a test tool; it is not shipped.

## 7. Sources

* <https://www.youtube.com/shorts/M2GHiD0HtUo>, <https://notegrabber.com/>
* <https://github.com/juce-framework/JUCE/releases> (9.0.5), `BREAKING_CHANGES.md`, `LICENSE.md`, `docs/CMake API.md`
* <https://github.com/spotify/basic-pitch> (`inference.py`, `saved_models/icassp_2022/nmp.onnx`)
* <https://github.com/microsoft/onnxruntime/releases> (v1.32.0)
* <https://github.com/DamRsn/NeuralNote>
* <https://github.com/Tracktion/pluginval/releases> (v1.0.4)
* <https://forum.juce.com/t/juce8-license-and-open-source-projects/60987>
