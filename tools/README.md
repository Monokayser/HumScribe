# Tools

| Path | Purpose |
|---|---|
| `hs_cli/` | Command-line converter built with the engine: `hs_cli in.wav out.mid --mode voice` (also `drums`, `instrument`). |
| `python/convert_spleeter.py` | Rebuilds `models/spleeter-5stems.onnx` from Deezer's original checkpoint and checks it against the original TensorFlow graph. Needs TensorFlow, PyTorch and ONNX (see `docs/developer/Build-Instructions.md`). |
| `python/separation_reference.py` | Builds the real-mix material for the separation QA tests (a singer, a drum kit and a piano from `qa_data`) and Spleeter's own reference output. |
| `python/make_reference.py` | Builds the Basic Pitch reference data in `tests/data/ai/` used by the AI tests. |

`pluginval/` and `innosetup/` (validation and installer tools) are downloaded here by
`scripts/fetch-deps.ps1` and are not part of the repository.
