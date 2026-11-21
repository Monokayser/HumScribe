# HumScribe: independent QA report, pass 3 (feature round 2)

* Date: 2026-11-21. Branch `worktree-agent-a974fbdd2a738bcc6`
  (worktree `.claude/worktrees/agent-a974fbdd2a738bcc6`). Base: `main` at `1beb45e`.
* Raw logs: `docs/qa/results3/`.
* Status: IN PROGRESS (skeleton).

## 1. Verdict

(pending)

## 2. Environment

## 3. Baseline: the authors' suites, re-run by QA

## 4. Feature-by-feature results

### 4.1 Mute
### 4.2 Instrument sounds
### 4.3 Selected notes out (drag, copy/cut/paste, Windows clipboard)
### 4.4 Auto scale correction
### 4.5 Host audio hint
### 4.6 LV2 and bus pairing
### 4.7 App icon

## 5. Code review (66cc7ff..HEAD)

Reviewed `git diff --ignore-all-space 66cc7ff..HEAD -- core plugin` (about 2,500 changed lines after
whitespace; most of the raw diff is line-ending churn) plus the LV2 commit `3958436` and the host-hint
commit `dbecdf5`, which predate 66cc7ff but are in scope.

**Real-time safety: no problems found.** `processBlock` only reads the `instrument` parameter and calls
`PreviewSynth::setInstrument` (an integer clamp). The new voices (sampled piano, guitar, violin, flute,
harmonium) allocate nothing: the guitar delay lines are sized in `prepare()` for 20 Hz at the prepared
rate, and the piano samples are decoded once per process on a background thread and published with an
acquire/release flag. Until they are ready, Acoustic Piano plays the soft piano (by design). Muted notes
are left out of `NoteList` on the message thread, so the audio thread does no extra work for mute.
`ScopedNoDenormals` was added to `PreviewSynth::render`.

**Thread safety: fine, with one cosmetic note.** The detected key is three separate atomics that are read
one at a time. A reader racing a re-detect could pair the new root with the old scale for one UI frame.
This is display-only and is not filed as a defect.

**Correctness findings (each is verified by a test in section 6):**
* `PianoRoll::paste` ignores `NoteClipboard::kind`. Drum hits pasted into a melody become low
  pitched notes, and a melody pasted into a drum take becomes GM percussion (QA-202).
* `playNotes` (the toolbar "mute all notes" button) only gates new note-ons to the preview synth, so
  notes already sounding keep playing. MIDI to the host is not muted (QA-203).
* `playAudio` (recording mute) switches `renderClip` on or off at a block boundary with no fade (QA-204).
* Copying a selection of only muted notes fills the internal clipboard, shows "1 note copied", and
  sets the error status "Select some notes that are not muted first." at the same time. The toolbar
  "Drag notes" button is enabled for such a selection (QA-206).
* The toolbar mute buttons and `applyDetectedScale` call `setValueNotifyingHost` without
  `beginChangeGesture`/`endChangeGesture`. Hosts that record automation or keep their own undo history
  for plugin parameters may not register these clicks as user gestures (QA-207, Low, not testable without
  a host).
* `FileClipboard`: `OpenClipboard(nullptr)` followed by `EmptyClipboard` makes the clipboard owner NULL.
  MSDN warns that `SetClipboardData` can then fail. QA read the clipboard back to check this (section 4.3).
* `createTempMidiFileForNotes` bar alignment: it uses `floor(first / bar + 1e-9)` at the effective tempo
  in 4/4, which matches the piano-roll ruler. Edge cases were tested (section 4.3).
* `detectScale`: the Krumhansl–Kessler correlation is implemented correctly (profile index i compared
  with pitch class i + root). The duration weight is capped at 2 s. NaN, zero-length and reversed notes are
  skipped. Ties prefer major and the lower root. It is applied before the octave shift, which does not
  matter because the octave shift keeps the pitch class.

## 6. Defects

## 7. Regression status of earlier features

## 8. Not tested
