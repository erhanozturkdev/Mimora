# Status

Last update: 2 January 2027. Read this file first, then `DEVELOPMENT.md`. Use, test steps and libraries are described there and not
repeated here.

## Distribution (2 January 2027)

- The Microsoft Store was dropped. Mimora is free of charge; the setup file is downloaded from GitHub, and the code can be read there (all
  rights reserved).
- The setup file is not signed; Windows warns at the first start.
- `tools/setup` makes the setup file: 934 MB. A trial installation without the camera opened on the same computer, converted a voice and was
  removed cleanly. **The real installation with the camera, and another computer, have not been tried.**
- The interface is in English only. Voices are named after occupations, and the tabs are **Deep** and **High**.
- The anime avatar was removed (its licence did not allow distribution either). Remaining: Clara, Liam, Maya, Nora, Oliver.
- The terms are accepted at the first start; the documents are under Settings > General. ONNX Runtime's usage reporting was turned off.

## Our own pitch network (2 January 2027)

FCPE, which was trained on data closed to commercial use, was removed; `library/pitch.onnx` is now our own network (28 thousand weights, 196 KB
instead of 23 MB). It was trained on VCTK (p226, p231) and Thorsten-Voice; the method and the scripts are in `tools/pitch`. The setting is now
**on** at first, and the confirmation by YIN (`confirmPitch`) stays. The FCPE measurements further below are about the old network.

Eight voices that were not in the training. Error = missed + more than 3 semitones off; the networks with YIN's confirmation, threshold 0.35.
YIN / FCPE / ours:

| Conditions | Error, pitch known exactly | False voice | Error, unprocessed recording (against Harvest) | Pitch in silence |
|---|---|---|---|---|
| Clean | 19.1 / 14.6 / 11.2% | 1.3 / 3.9 / 3.2% | 30.6 / 27.1 / 25.6% | 0 / 0 / 0% |
| White noise, 15 dB | 23.5 / 15.1 / 13.4% | 0.8 / 8.3 / 3.7% | 33.4 / 26.5 / 25.8% | 0 / 0.4 / 0% |
| Fan, 10 dB | 29.9 / 16.7 / 16.7% | 0.3 / 11.6 / 6.4% | not measured | not measured |
| Background speech, 10 dB | 25.0 / 20.5 / 16.3% | 22.6 / 27.4 / 25.1% | 33.4 / 29.7 / 28.8% | 21.1 / 22.1 / 22.0% |
| Very quiet voice | 39.7 / 23.9 / 20.0% | 0.3 / 3.8 / 2.1% | 43.6 / 33.5 / 31.4% | 0 / 0 / 0% |

In the output of Painter and Dancer (4 recordings of 10 seconds) the difference is smaller, YIN / FCPE / ours: frames that lose their voice, Painter
9.3 / 7.4 / 8.7%, Dancer 10.8 / 10.4 / 10.9%; trembling from frame to frame, Painter 62 / 60 / 56, Dancer 67 / 66 / 63 cents.

- The synthetic voices were made with the same method as the training (WORLD), which may favour our network. Harvest was also used for the labels in
  training. The threshold was chosen on these recordings.
- The first training took quiet mains hum for a voice; it was trained for 9 more minutes with hum and unprocessed recordings.
- The RTX 3060 (DirectML) and the processor give the same result. **Not tried with a real microphone.**
- By ear: the developer heard Painter and Dancer with three speakers, with the setting off and on, and chose "on" in all six. The samples were labelled,
  so this was not a blind test.

## Where the program stands

| Stage | Work | State |
|---|---|---|
| 0 | Repository and automatic builds | Done |
| 1 | Passing sound through | Code ready, not tried on Windows |
| 2 | Pitch (-12 to +12) | Code ready. The deepest voice could not be understood in WhatsApp; the timbre now stays in place, to be tried again |
| 3 | RVC voice model | Measured with a recording on an RTX 3060 Laptop (26 December 2026): a 100 ms block takes 56-67 ms (median), 111 ms at most; the delay without the sound devices is about 215 ms. Not tried in a live call |
| 4 | Training your own voice | There is a "Train a voice" screen. On 27 December 2026 it ran from start to finish from the window, on the processor only, with a 3.4-minute VCTK recording and 1 minute of training; the voice loaded in Mimora. In a run of the same script by hand, `mimora-cli --cpu` converted a file with the resulting voice. The sound quality of such a short training was not measured. The same training code ran on the graphics card on 27 December 2026 with 130 recordings and 2 minutes of training (167 seconds including preparation), and the voice converted a recording. **A full-length training from the window on the graphics card has not been done.** With the predecessors of the scripts, outside the repository, a VCTK voice was trained on the graphics card in 30 minutes and worked in Mimora; after 3 steps on the processor the new scripts gave exactly the same weights |
| 5 | Camera, 5 filters, face mask, mirroring, virtual camera | The filtered picture was seen in Google Meet (Opera) on 26 December 2026. The Windows 11 virtual camera worked in a WhatsApp video call on 26 December 2026. The first version of the mask fitted the developer's face; the version with light and relief was tried only on a drawn face. The live 3D avatar ran in the window with two open models and the test image; not tried with a real face |
| 6 | Interface and setup file | The persona interface exists: a persona changes voice and picture together; Ctrl+Alt+M changes it in any application. Tried with simulated sound and the test image. The setup file exists, see above |

The Windows build of 26 December 2026 (local) succeeded: all 70 tests passed and the packaged window opened. After voice training, avatars and ready content
were added (27 December 2026) all 148 tests passed; the same day the window packaged from a clean copy opened too. On 2 January 2027 all 203 tests passed.
Delay and hardware criteria of work marked "not tried" do not count as passed.

## Sound quality: cracking and cut-outs (30 December 2026)

Found and fixed in the cloud, on Linux and without a graphics card. `tests/voice_quality_test.cpp` fails with the old code. Built on Windows on
31 December 2026, all 186 tests passed. On an RTX 3060 Laptop with three trained voices and the same 12-second recording, old → new: in the noisy recording,
frames that lose their voice 7.4-12.9% → 3.8-6.5%, sound in the pauses -36…-38 dB → -47…-48 dB; no clear difference in the clean recording
(2.2-6.7% → 3.4-6.4%). The noise is artificial. **Not tried with a real microphone, live or by ear.**

| Symptom | Cause | Fix |
|---|---|---|
| Cracking in a deep voice | Joining blocks searched at most 12.5 ms; one period of a voice below 80 Hz does not fit in that | The search is 20 ms (delay +7.5 ms); the model gets no pitch outside 50-1100 Hz |
| Jumping pitch | The pitch of every 10 ms was chosen on its own | The cheapest path through all frames (Viterbi), the same as in `tools/training/features.py` |
| Cut-outs | The 15 ms margin was not enough for a block that took 110 ms instead of 60 | The margin learns from the first late block and grows by at most 60 ms; a dropout makes no click |
| Wavering in "s" and "sh" | The voice became quieter when two unlike blocks were added | The crossfade is balanced by their similarity |
| Slow computer | A 100 ms block was not ready in time | The block size is chosen by measuring while loading; the window warns if that is still not enough |
| Lips ahead of the voice | The picture did not wait for the voice | The picture is held back by the delay of the voice |

Measured with Praat on three speeches (5 seconds each) with the real RVC base model. Frames voiced in the source that lose their voice in the output: at -12
27.5% → 21.1%, at -7 21.3% → 13.5%, at +7 19.9% → 11.6%, at +12 21.8% → 17.6%. Frames more than 2 semitones off became fewer at -12 and +12, and more at -7
(2.7% → 4.5%) and +7 (3.3% → 5.8%). On a four-core processor RVC is still not fast enough.

### Comparing pitch finders (30 December 2026)

24 recordings (18 from MediaSpeech), produced again with WORLD so that the pitch is known exactly. "Error": voiced frames that are missed or more than 3
semitones off. "False voice": pitch found in an unvoiced frame. Time on the processor for a 1.3-second window (YIN with one thread, networks with two).

| Method | Error, clean | Error, white noise 15 dB | Error, background speech 10 dB | False voice, clean / background speech | Time |
|---|---|---|---|---|---|
| Old YIN | 28.8% | 37.3% | 44.7% | 2.7% / 16.9% | 22 ms |
| YIN + Viterbi | 21.6% | 29.3% | 33.0% | 2.1% / 14.4% | 22 ms |
| RMVPE | 13.3% | 13.4% | 15.5% | 9.0% / 70.3% | 133 ms |
| FCPE | 8.6% | 9.8% | 15.0% | 13.5% / 81.6% | 37 ms |

In the output of the real RVC network (8 recordings, -7 and +7) RMVPE and FCPE are equal, and both are better than YIN.

**FCPE was then a setting, off at first; it has since been replaced by our own network.** A piece of voice counts if YIN hears the same pitch in at least a
fifth of it; the threshold was 0.02 instead of FCPE's 0.006. Measured with C++ on the same recordings as in live use (clean: 24 recordings, background
speech: the first 8-10). YIN → FCPE on the same files: error 21.4% → 12.8% clean and 33.6% → 20.4% with background speech; false voice 2.1% → 6.2% clean and
11.8% → 29.2% with background speech. A gate that looks only at the level was not chosen because it cuts quiet voices.

### Noise and loudness (30 December 2026)

Noise reduction (RNNoise) was added, on at first. With a trained voice the model still hears the raw sound, because it understands words in noisy sound as well
as in cleaned sound; pitch and loudness are found from the cleaned sound. The output now follows the loudness of the speaker. Measured with the real RVC base
model (5 speeches of 4 seconds, +7, processor), old → new:

| Conditions | Frames that lose their voice | More than 2 semitones off | Sound between words | Following the loudness (correlation) |
|---|---|---|---|---|
| Clean | 23.6% → 23.3% | 5.0% → 5.1% | silent → silent | 0.79 → 0.86 |
| Fan, 10 dB | 35.7% → 27.5% | 11.6% → 9.1% | -31 dB → -80 dB | 0.74 → 0.87 |
| White noise, 15 dB | 21.4% → 20.6% | 9.5% → 5.5% | -28 dB → -77 dB | 0.74 → 0.92 |

The noises are artificial. YIN alone on 24 recordings: error 58.7% → 34.3% with a fan at 5 dB. With somebody talking in the background the error falls
(33.2% → 29.5%) but false voice rises (17.4% → 24.7%). Not tried with a real microphone or by ear.

## Breaks at the start of sentences and a robotic voice (1 January 2027)

Measured on an RTX 3060 Laptop with Painter, an English recording of a man, and an imitation of live use. **Not tried with a real microphone.**

| Symptom | Layer | Fix |
|---|---|---|
| Breaks at the start and end of sentences | Graphics card: the model stopped in silence, the card lowered its clock, and the first block took up to 200 ms. The 15 ms margin was also too small | The model also runs in silence, the margin is 50 ms. 25-32 dropouts in 48 seconds → 0 in two runs of 30 seconds; delay about 235 ms |
| Robotic voice | The pitch was pulled away from the model's own voice (clarity 7.4 → 5.1 dB at -5), with dropouts on top | A trained voice starts at its own pitch; the slider is under **Adjust this voice** |

Noise reduction lowers the edges by only 0.2 dB, so it is not the cause. The model's own pitch is in the field `mimora.pitch_hz` of the ONNX file. It was
measured for Painter and Dancer; the other five voices have typical values (115 and 200 Hz).

**The sleeping graphics card (same day).** While the card rests, its memory clock is 810 instead of 7001 MHz and the model takes 300 instead of 50 ms.

| Situation | Before | After |
|---|---|---|
| A voice is loaded at that time | A 500 ms block is chosen; the card has so little to do that it never wakes; delay 930-970 ms, 1-5 dropouts | It is tried until the card wakes (2.5 s at most). Checked only with a simulation; the card could not be put to sleep at that moment |
| A loaded voice waits for a while, then goes on air | 2 dropouts, delay 428 ms for the whole broadcast | The card is woken first (about 0.5 s); 0 dropouts, 232 ms |

## Your own voice: three flaws and a limiter (1 January 2027)

Four changes were made to the "deeper or higher" path (`pitch_shifter.cpp`). Measured on 4 speech files, 30 seconds each.

- **Buzzing:** the pieces of "s", "sh" and "f" are now read at their own speed. The 167 Hz line at +12 fell from 12.0 dB to 0.9 dB.
- **Level:** the pieces are centred on the beat of the vocal cords, and the loudness of the output is matched to the input. The spread fell from 4.2 dB to 1.3 dB.
- **Melody:** the floor was lowered from 60 Hz to 35 Hz. The melody at -12 rose from 0.60 to 0.91.
- **The delay rose from 12 ms to 24 ms.** In return the gross pitch error (at -12) fell from 37.6% to 11.9%.

`peak_limiter.cpp` runs at the end of both voice paths, keeps the peak at -1 dBFS and adds 1 ms.

Not met: voiced frames lost at -7 and -12 (A4). In the blind test (A6) the developer found both the old and the new version crackly and buzzing throughout:
**not met**. Details: the acceptance table in `AUDIT.md`.

### Looking for another method (1 January 2027)

Tried outside Mimora, not in the product code. 4 recordings, 7 settings. The ranges are the averages of ±4 and ±7.

| Method | Gross pitch error | Clarity (1.5-5 kHz) | Delay |
|---|---|---|---|
| Current (TD-PSOLA) | 3.7-4.9% | 3.6-10.3 dB | 24 ms |
| Signalsmith Stretch, 60 ms (MIT) | 3.0-6.1% | 1.8-8.6 dB | 60 ms |
| WORLD with Harvest (modified BSD) | 2.2-3.0% | 3.8-14.3 dB | Does not work live as it is |

- The pitch-jump measure has a floor of about 5%: WORLD gives 5.4% even without changing the pitch, the current method 6.4%. This measure alone is not enough to
  say that the method trembles.
- The developer found all three methods crackly (WORLD "like a guitar"): **both alternatives were dropped.** The next candidate is to make deeper and higher
  voices the way the trained voices are made.

## Swallowed sounds and crackling in the ready voices: which layer (1 January 2027)

The same speech (2 recordings, at normal speed and 1.35 times faster) went through Painter, Waiter, Baker and Dancer.

- **Crackling differs between voices:** 0-53 new clicks per minute in Painter, 80-137 in Dancer. They do not gather where blocks join, and do not become fewer with
  1-second blocks. So they come from the voice model, not from running live.
- **Fast speech harms every voice:** pitch jumps rise from 4-11% to 9-18%. The shared chain is suspected, first the pitch finder (B1); not proven.
- **Dropouts by themselves:** in a 50-second live run there were 2 dropouts in a row at second 43 (one slow block of 91 ms; a second Mimora was open at the time).
  Playing starts according to the first block, which happened to be fast (43 ms); the usual time is 64 ms. Part of the margin is used up from the start.
  **Fixed:** `AsyncBlockProcessor` watches the remaining margin; below 35 ms it grows it in 10 ms steps in a gap in the speech. In 36-second live runs with a 95 ms
  stall added every 10 seconds, dropouts fell from 1 to 0 (1 old run, 3 new runs) and the delay rose from 259 ms to 291-295 ms. A 25 ms margin was not enough
  (1 dropout in each of 2 runs). The long run (B3) has not been done.
- A new deep voice, Baker (Thorsten-Voice, CC0), was added to the library.
- **Trembling, mostly in the high voices:** small deviations of the pitch finder went to the model as they were. `steadyF0` (`f0_detector.cpp`) smooths the curve with a
  median and a weighted average over 5 frames, and fills gaps of up to 20 ms. On a 12-second recording that was not used for choosing the setting (a male speaker,
  5 voices) trembling fell in all five: average 47.4 → 39.5 cents, jumps 14.3% → 11.9%. The number of clicks in the high voices **did not change** (59 → 60 per minute
  on average). FCPE, 1-second blocks and a longer average gave no consistent further gain.
- **Crackling, cause still open:** the click counter also counts natural consonants. The real recording of the person Dancer was trained on (p231) has 52 clicks per
  minute, Dancer 45-85 depending on the input; so this number alone does not show a flaw of the model, and the conclusion "it comes from the model" above is not proven.
  Most clicks are at transitions between voiced and unvoiced sounds. Noise input, following the level, a constant pitch, the speaker's own pitch and the limiter
  (0.2% of the blocks at most) were tried one by one; none was the cause. Measurements on the same input can differ by 35. Speech 1.4 times faster raises the clicks
  (Dancer 45 → 85-106, Florist 40 → 49-70).
  - **Tried and dropped:** filling pitch gaps of up to 150 ms and extending the pitch by 30 ms at the edges. At normal speed clicks went 58 → 48 and 52, but in fast
    speech 67 → 106 and 85; the hum in consonants rose too.
  - The next step needs a recording by the developer; the ready recordings are clean studio sound or synthetic voices.

"Hear myself" no longer ends after a fixed time: the second press ends the recording and plays it, 2 minutes at most.

## Shelved

- **Realistic face (30 December 2026):** masks and virtual characters are enough; sound comes first. The character that was made was deleted. Recognising the 52
  expressions by geometry and a "photo" mode were dropped before they were begun.

## Next steps

1. Doing the tests in DEVELOPMENT.md on Windows (stages 1, 2, 3 and 5) and fixing what they show.
2. Stage 4: a full-length training from the window on the graphics card, and seeing how much live voice and mask stall meanwhile.
3. Trying the avatar with a real face.
4. Trying the setup file on another computer.

## Rules that do not change

- A voice model is trained only on the user's own voice or on people who have given clear permission; consent is asked for first.
- Ready voice models of celebrities or other real people are not distributed.
- The face of a real person is made into a mask only with that person's clear consent; consent is asked for when it is added. Ready masks of celebrities are not distributed.
- Exported sound is marked as artificially produced.
- Recordings and models stay on the user's computer.
- No GPL code is used. Criteria that need hardware are not written as passed before they have been tried.
