# Models

| File | In git | What | Licence |
|---|---|---|---|
| `nmp.onnx` (230 KB) | yes | Spotify's **Basic Pitch** note and multipitch model (ICASSP 2022), unmodified. Embedded in the plugin binary at build time. Used by Instrument mode and for the pitched layers. | Apache-2.0 (Spotify AB) |
| `spleeter-5stems.onnx` (54 MB) | no | Deezer's **Spleeter** 5-stem separation model (vocals, piano, drums, bass, other), converted by `tools/python/convert_spleeter.py` (large layers 8-bit with per-kernel scales, small ones 16-bit; same separation quality as 16-bit). Installed as the "Layer separation" component next to the AI runtime. | MIT (Deezer SA) |

* `nmp.onnx`: <https://github.com/spotify/basic-pitch> (`basic_pitch/saved_models/icassp_2022/nmp.onnx`),
  SHA-256 `2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec`.
  Bittner, Bosch, Rubinstein, Meseguer-Brocal, Ewert, "A Lightweight Instrument-Agnostic Model for
  Polyphonic Note Transcription and Multipitch Estimation", ICASSP 2022.
* `spleeter-5stems.onnx`: from <https://github.com/deezer/spleeter/releases/tag/v1.4.0> (`5stems.tar.gz`),
  SHA-256 `097277f91a9e5833bc80dff79152919c07ca62f3033245fc54baf49c1f248753`. Too large for git:
  `scripts/fetch-deps.ps1` downloads it from this repository's `models-2` release.
  Hennequin, Khlif, Voituret, Moussallam, "Spleeter: a fast and efficient music source separation
  tool with pre-trained models", JOSS 2020.
