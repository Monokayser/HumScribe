# Performance report

Machine: AMD Ryzen 5 2400G (4 cores / 8 threads), 32 GB RAM, Windows 11 Pro 26200.
Build: Release, MSVC 14.44, `/O2`, static CRT. All numbers were measured with the test executables
named in each section (`[metric]` lines) on 2026-11-16, unless marked otherwise.

## 1. Real-time audio thread (`HumScribeProcessorTests processblock_cost_metrics`)

Cost of one `processBlock` call at 512 samples / 48 kHz; the budget for one block is 10,667 µs.

| State | Mean | Max | Share of budget (mean) |
|---|---|---|---|
| Idle (passing audio through) | 4.4 µs | 12 µs | 0.04 % |
| Recording | 4.7 µs | 19 µs | 0.04 % |
| Playing 16 notes + the recording through the preview synth | 184 µs | 566 µs | 1.7 % |

The audio thread does not allocate, lock or block. Recording goes through a lock-free FIFO and a
background thread drains it. Playback note lists are handed over with a try-lock pointer swap.
A stress test ran 55,546 randomly sized blocks against 2,000 concurrent message-thread
operations without failures.

## 2. Analysis speed (30 s clip unless stated)

| Engine | Speed | Test |
|---|---|---|
| Voice (pYIN) | 81–91× real time | `hs_tests_dsp` |
| Drums | 70× real time | `hs_tests_dsp` |
| Tempo | 149–242× real time | `hs_tests_dsp` |
| Instrument (Basic Pitch, ONNX Runtime, 4 threads) | 41× real time | `hs_tests_ai` |
| 10-minute clip, Instrument | 14.6 s | `hs_tests_ai perf_ten_minute_clip` |

A typical 20-second hummed idea analyses in about 0.25 s; the same length in Instrument mode
takes about 0.5 s.

**Re-detect on a knob move** (decode only; no audio processing):

| Engine | 30 s clip | 10 min clip |
|---|---|---|
| Voice | 0.44–0.52 ms | 5–8.5 ms (QA) |
| Drums | 0.02–0.03 ms | 0.2 ms (QA) |
| Instrument | 7.2 ms | 90–139 ms |

## 3. AI model loading and memory (`hs_tests_ai perf_*`)

| Measure | Value |
|---|---|
| Model load (ONNX Runtime + embedded 230 KB model) | 36–119 ms; lazy, on first Instrument analysis or setup-guide check |
| Memory held after loading | +1.3 MB working set |
| Idle memory after an analysis, CPU arena **on** (default ORT) | +14.5 MB |
| Idle memory after an analysis, CPU arena **off** (shipped) | +1.3–1.8 MB |
| Load/unload cycles | +0.12 MB private per cycle (12 cycles); no growth over 120 analyse cycles (QA pass 1) |

**Optimisation:** the CPU arena was turned off. That cut idle memory by about 13 MB for about a
6 % speed cost. Batching four windows was 8 % faster, but it was rejected: one window per run
keeps progress updates and cancel checks within about 50 ms.

## 4. Resampler and cancellation (optimisation after QA pass 1)

Every engine first converts audio to its analysis rate. The shared resampler was rewritten as a
polyphase filter bank for integer rate pairs (exact kernels instead of interpolating a table at
every tap). It now checks for cancel every 16,384 output samples. The DSP input clean-up also
became cancellable.

| Measure (600 s clip) | Before | After |
|---|---|---|
| Worst cancel latency, Instrument, 48 kHz | 4,600 ms | 16 ms |
| Worst cancel latency, Instrument, 192 kHz | 14,200 ms | 32 ms |
| Worst cancel latency, Voice / Drums, 192 kHz | 400 / 420 ms | 32 / 48 ms |
| Full analysis at 192 kHz, Voice | 34.2 s | 15.7 s |
| Full analysis at 192 kHz, Drums | 34.2 s | 18.4 s |
| Full analysis at 192 kHz, Instrument | 26.8 s | 20.5 s |

The accuracy tests were unchanged and still pass. The resampler's error on a 1 kHz tone is
2×10⁻⁶ and its alias rejection is better than −110 dB (`hs_tests_core`).

## 5. Editor

| Measure | Value |
|---|---|
| Full repaint, 980×640, 2,000 notes, 10 minutes visible | 7.8 ms (Release) |
| Same, zoomed in | 3.3 ms |
| UI timer | 30 Hz; only changed regions repaint |

## 6. Standalone app (measured by hand on this machine)

| Measure | Before | After |
|---|---|---|
| Time until the window appears | 8.4–9.2 s | 4.1–4.9 s |
| Memory with the window open | 90 MB working set | (unchanged) |
| Idle CPU | 0.6 % of one core | (unchanged) |

Most of the start-up time is JUCE's standalone wrapper scanning Windows audio devices before it
opens the window. Turning off the legacy DirectSound scan (`JUCE_DIRECTSOUND=0`; WASAPI covers
all devices on Windows 10/11) halved it. The rest is the scan of the three WASAPI modes, which
the JUCE standalone wrapper does not let us skip. This only affects the standalone app; the
plugin opens inside the DAW without it.

## 6b. Layer separation (1.1.0)

Spleeter 5 stems on ONNX Runtime (CPU, up to 8 threads), then the note engines on each layer.
Measured on this machine with `layers_*` and `qa_separation_*` tests (Release build).

| Measurement | Result |
|---|---|
| Separation alone, 17 s real mix | 2.6 s with 7 threads (0.15x real time); 3.0 s with 4 threads |
| Separation + notes of every layer, 17 s | 5.4 s |
| Separation + notes of every layer, 3-minute song | 33.0 s in 1.3.0 (separation 23.1 s; 0.18x real time); 36.7 s in 1.2.0; 42.9 s in 1.1.0 |
| Peak working set during a 3-minute song | about 650 MB |
| Memory kept after it finished | 139 MB private in 1.3.0 (the model is unloaded after separating; 1.1.0 before that change: 341 MB) |
| Separated audio in the temporary folder, 3-minute song | 151 MB (16-bit stereo; was 227 MB at 24-bit); deleted with the session |
| Match with Spleeter's TensorFlow pipeline | 107-117 dB per stem (same output) |
| Quality on a real mix (SDR gain over the unseparated mix) | vocals +13.1 dB, drums +12.5 dB, piano +6.7 dB |
| Sung melody F1 on that mix | 0.600 from the vocal layer, 0.109 from Voice mode on the whole mix |

**1.3.0 optimisation:** the separation model's large layers (60,000+ weights) are stored as 8-bit
integers with a float16 scale per kernel and rebuilt as float32 when ONNX Runtime loads the model:
98.4 MB → 53.6 MB with unchanged quality (vocals/drums/piano SDR 10.15/9.79/3.69 dB against
10.14/9.81/3.69 dB). Storing every layer as 8-bit cost 1.4 dB on vocals (the tiny first and last layers
are sensitive), so those stay 16-bit. Inference speed is unchanged (1.15 s per 12 s segment with
7 threads); running 2 or 4 segments per call was measured and gave no gain. Layers more than 35 dB
below the song (leakage only) are no longer analysed: 3 minutes 36.7 s → 33.0 s.

**1.2.0 optimisation:** separation uses every logical core but one (measured 0.18x real time with
4 threads, 0.16x with 6, 0.15x with 8 on a 4-core / 8-thread CPU), and the notes of the vocal and
drum layers are found on a second thread while the instrument layers use the AI model (notes phase
19.2 s → 13.9 s for 3 minutes).

**Optimisation:** the model is unloaded as soon as the separation is done (it is about 200 MB once
ONNX Runtime has expanded the 16-bit weights), which cut the memory a DAW session keeps by 191 MB.
The layers are written as 16-bit WAV files, which cut the temporary disk use by a third. The
song is processed in 12-second segments and every layer is streamed to disk, so memory does not
grow with the number of layers.

## 7. Size

Release build with link-time optimisation (`juce_recommended_lto_flags`), 2026-11-22. Since QA pass 3,
the binaries also embed the CC0 acoustic-piano samples (1.9 MB).

| File | Size |
|---|---|
| `HumScribe.vst3` (plugin binary, model and piano samples embedded) | 12.0 MB |
| `HumScribe.dll` (LV2) and `HumScribe.exe` (standalone) | 11.7 MB each |
| Shared AI runtime (`onnxruntime.dll` 19.7 MB + 4 VC runtime DLLs), installed **once** in `Common Files\HumScribe` | 20.4 MB |
| Installed total, all three formats | about 56 MB without layer separation (about 97 MB with one runtime copy per format, as before); plus 53.6 MB for the separation model |
| Installer (1 MB = 1,000,000 bytes) | 72.3 MB in 1.3.0 with the separation model (1.2.0: 109.4 MB; 1.0.0 without layer separation: 21.1 MB) |
| Zip | 77.2 MB in 1.3.0 (1.2.0: 117.1 MB) |

LTO made the binaries about 7 % smaller.

## 8. Not measured

* CPU and latency inside a real DAW (none is installed on this machine).
* Behaviour on slower CPUs, laptops in power-saving mode, or ARM64 Windows.
* Long-session memory inside a host over hours (only engine-level cycle tests were run).
