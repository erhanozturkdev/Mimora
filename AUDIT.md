# Mimora: audit, comparison and test plan

1 January 2027. This document was written for approval; when it was written, none of its suggestions had been carried out. Results added later are marked in the acceptance table at the end.

**Priority (the developer's decision):** When goals conflict, sound quality comes first. When a colour filter changes, the old look may be sent for at most 0.2 seconds more. With a mask or an avatar, the bare face is never shown.

**Codes:** S and T are the sound files of Part 1. K are the performance runs of Part 2.

**Three corrected facts**

1. "232-242 ms delay" is not end to end. With the microphone and output buffers the calculated total is about 275 ms, and VB-Cable adds more.
2. The conclusion "clarity falls from 7.4 to 5.1 dB at -5, and this causes the robotic voice" is weak. The same measure also falls for a deep voice that was produced naturally.
3. "0 dropouts" holds only for runs of 6-30 seconds made from a recording.

---


# Part 1: Sound quality and signal processing

Labels: **[M]** measured for this audit, **[E]** measured earlier (STATUS.md or the brief), **[S]** a source says so, **[I]** inference.
The repository, graphics card, microphone and camera were not touched. Nothing was judged by ear.

### Current state and bottlenecks

**Method [M].** The plain pitch shifter was run on recordings of 3 men (one noisy, one German) and 1 woman, on 3 synthetic vowels and on white noise. The "0" row is 0.01 semitones, because the program skips the shifter at exactly 0.

#### Path (a): your own voice, "deeper / higher"

Man (clean recording, 115 Hz) / woman (180 Hz) [M]:

| Shift | Pitch deviation (median, cents) | HNR (dB) | Formant shift (semitones) | Level spread in voiced parts (p90-p10, dB) | Average level (dB) | Voiced frames lost | Clicks/min |
|---|---|---|---|---|---|---|---|
| Source | 0 / 0 | 12.6 / 14.9 | 0 | 0 | 0 | 0 | 21 / 17 |
| -12 | **53** / 23 | 7.4 / 9.4 | -3.5 | 1.4 / 1.5 | -1.2 / -1.4 | 7.2% / 1.7% | 35 / 27 |
| -7 | 24 / 21 | 8.5 / 11.9 | -2.0 | 1.6 / 1.5 | -1.2 / -0.9 | 3.8% / 1.5% | 25 / 27 |
| -4 | 20 / 18 | 9.9 / 13.3 | -1.0 | 1.7 / 1.6 | -1.5 / -1.1 | 1.8% / 0.5% | 22 / 20 |
| 0 | 14 / 15 | 12.8 / 15.3 | 0 | 0.7 / 0.1 | -0.2 / -0.1 | 0.8% / 0% | 19 / 23 |
| +4 | 13 / 13 | 12.9 / 16.5 | +1.25 | 2.1 / 2.2 | -1.7 / -1.0 | 0.8% / 0.1% | 15 / 10 |
| +7 | 11 / 12 | 12.7 / 16.5 | +2.25 | **4.2** / 2.3 | -2.1 / -1.4 | 1.7% / 1.0% | 19 / 7 |
| +12 | 12 / 10 | 14.6 / 15.1 | +3.75 | 2.7 / **3.8** | -1.8 / -2.9 | 4.8% / 6.7% | 12 / 10 |

(HNR: ratio of regular voice to hiss. Formant: the timbre of the mouth cavity. 100 cents = 1 semitone.)

No file has a sample above 1. Formants are largely kept: in the code the timbre moves by 30% of the pitch, and the measurement confirms it.

**Three flaws found:**

1. **When the voice is made higher, "s", "sh" and "f" buzz.**
   - Unvoiced sounds are cut and joined every 6 ms; 1/6 ms = 167 Hz.
   - In white noise the 167 Hz line is -0.2 dB in the source and **23.4 dB** at +12. Power fluctuation 0.1 → **6.8 dB** [M].
   - In real hard consonants the line is -1.2…0.8 dB in the source and **7.8-10.5 dB** at +12 [M].
   - This is the strongest candidate for the crackling the developer heard at +12 [I].
2. **When the voice is made higher, the loudness varies at random.**
   - Starting the same synthetic vowel from places only 1 ms apart changed the level at +7 between **-1.8 and -9.2 dB** [M].
   - Cause: the cutting windows are not placed on the moment the vocal cords close; overlapping pieces cancel each other [I, from the code].
   - In speech, the worst voiced part is at -12 dB at +12 (German recording) [M].
3. **At -12 the melody of a man's voice is flattened (robotic).**
   - The code does not go below 60 Hz. For men, the target of **54-67%** of the voiced frames is below that [M].
   - A synthetic melody of 5.7 semitones fell to **0.05**. In real recordings 6.1 → 4.4 and 3.8 → 2.2 [M].

**Other candidates:**

| Candidate | Result |
|---|---|
| Clipping | None in the files. But the peak grows by up to +1.6 dB in speech and +2.1 dB in vowels [M]; no limiter was found in the sound path. A microphone that peaks above -1.6 dBFS may clip [I] |
| Pitch finding errors | Frames that fall one octave at +12: man 3.7%, German 9.7%, woman 1.2%. Most errors are at the border between voiced and unvoiced [M] |
| Noise reduction | At +12, HNR 14.6 → 15.1 dB, lost frames 4.8% → 7.2% [M]. Nothing suggests that it causes crackling |
| Resampling | At 0, HNR differs from the source by at most 0.4 dB; no clear flaw [M] |
| Clicks | Shifting does not raise clicks consistently [M] |

#### Path (b): RVC

This path was not measured; the graphics card was in use.

- **The largest gap is the pitch finder [E]:** the default YIN has a 21.6% error on clean voices. FCPE on the same files: 21.4% → 12.8%, but false voice in silence 2.1% → 6.2%.
- **Joining blocks is not the main cause [E]:** the difference is below 0.5 dB.
- **Late blocks [E]:** these came from the sleeping card; 0 dropouts in two runs after the fix.
- **No limiter:** the gain that follows loudness can reach 1.6 (+4.1 dB) [from the code]. The measured peak is 0.89 [E]; only 1 dB of room is left.
- **A warning about an earlier conclusion:** "clarity 7.4 → 5.1 dB at -5, therefore robotic" is weak on its own. For a vowel produced naturally at the target pitch, HNR also fell from 20.8 to 16.3 at -4 and to 13.6 at -7 [M]. Part of the fall may come from the measure [I].

#### How reliable are the measures?

| Measure | Check [M] | Trust |
|---|---|---|
| Formant | Read known shifts of ±4 and ±7 exactly | High (steps of 0.25) |
| Median pitch | 2-4 cents error for a known shift | High; medium for a single frame (the delay varies) |
| 167 Hz line | About 0 dB in the source | High |
| Level in voiced parts | 0.1-0.7 dB at 0 | High |
| HNR | Moved by 0.1-0.4 dB with speed, but changes naturally with pitch | Medium; cannot decide pass or fail alone |
| Clicks | Of 40 added clicks, 28 (amplitude 0.02) and 40 (0.1) were found; 17 false alarms in the clean source | Low; only the difference from the source |

### Similar projects and lessons

| Project | How it solved this, what it accepted | Licence | Lesson for us |
|---|---|---|---|
| TD-PSOLA and Microsoft's mixed-source model | Repeating pieces causes buzzing. A good place for the window is the moment the vocal cords close. Replacing an unvoiced piece with random noise of the same spectrum caused no audible damage [S: [paper](https://www.microsoft.com/en-us/research/wp-content/uploads/1998/12/1998-alexac-icslp.pdf)] | Paper | The known explanation and cure for flaws 1 and 2 |
| zplane élastique Pitch | ±12 pitch and ±12 timbre separately; 150 ms at 48 kHz; the maker does not recommend live use [S: [product](https://products.zplane.de/products/elastiquepitch)] | Commercial | Quality is paid for with delay; ours is 12 ms |
| Signalsmith Stretch | Has a formant setting; its own documentation says the correction is not as sharp as single-voice methods like PSOLA [S: [repository](https://github.com/Signalsmith-Audio/signalsmith-stretch)] | MIT | Candidate for comparison; it cannot be assumed to be better for speech |
| Rubber Band | Phase vocoder; resets the phase at onsets [S: [technical notes](https://breakfastquay.com/rubberband/technical.html)]. In R3 the formant moves separately and a short window reduces delay [S: [changes](https://raw.githubusercontent.com/breakfastquay/rubberband/default/CHANGELOG)] | [GPL/commercial](https://breakfastquay.com/rubberband/license.html) | **The code cannot be used** |
| SoundTouch | Similar to WSOLA; about 100 ms; no formant preservation in its documentation [S: [documentation](https://www.surina.net/soundtouch/README.html)] | LGPL 2.1 | A step back for us [I] |
| WORLD | Splits the voice into pitch + envelope + breath and builds it again; states that it is free of patents [S: [repository](https://github.com/mmorise/World)] | BSD | The idea of treating breath separately; live quality must be measured |
| RVC live interface (a fork) | Block 0.25 s, crossfade 40 ms, search 10 ms, history 2 s; RMVPE at first [S: [code](https://huggingface.co/spaces/r3gm/RVC_HFv2/raw/main/gui_v1.py)] | Not verified for this copy | Ours: 100 ms / 20 ms / 20 ms / 1.2 s. They pay with delay for a longer crossfade |
| Auto-Tune | Finds the pitch with autocorrelation, at the level of the wave cycle [S, search summary: [patent](https://patents.google.com/patent/US5973252)] | Patent | Correct pitch comes first [I] |

**Main lesson [I]:** Our family of algorithms is right for speech. What is missing are three details the industry knows: aligning to the closing moment, treating breath separately, and keeping the melody.

### Suggested approaches and test scenarios

**Order (after approval, each measured alone):**

1. **Pass unvoiced sounds through without shifting** (speed 1, continuous reading). At 0 the shifter already does this and the line is -0.2 dB. If new clicks appear at the border between voiced and unvoiced, plan B: noise with a matched spectrum.
2. **Place the window on the energy peak or the closing moment.** It may cost a few ms of delay. If not enough, plan B: PSOLA on the LPC residual (the voice without the timbre of the mouth).
3. **Keep the melody instead of cutting it at 60 Hz:** hold the person's average pitch above the floor and apply the rise and fall unchanged. The price: for some men "-12" will not be a true -12; the interface must say so.
4. **A peak limiter at the output**, for both paths.
5. **Deciding whether FCPE becomes the default for RVC**, with recordings in the user's language and a blind test.

If 1-3 are not enough, Signalsmith (MIT) and WORLD (BSD) are compared with the same script.

#### Fixed test set

48 kHz, one channel, 24 bit, unprocessed. Speech peaks at -12…-6 dBFS. The developer records the T files once, in their own language.

| No. | Content | Length | Measured |
|---|---|---|---|
| S1 | The 4 existing speech files | 17-49 s | All measures |
| S2 | Synthetic vowels (100/120/220 Hz) and 8 different starting points | 12 s / 4 s | Pitch, melody, level |
| S3 | White noise | 12 s | 167 Hz line |
| T1 | All vowels, held for 3 s each | 30 s | HNR, formant |
| T2 | A tongue twister full of "s" and "sh" ×2 | 20 s | Buzzing |
| T3 | A sentence full of "p", "t" and "k" ×3 | 20 s | Plosives, clicks |
| T4 | A question, an exclamation and a statement ×2; flat, asking, excited | 30 s | Melody, octave errors |
| T5 | 5 short sentences with 3 s of silence between them | 40 s | Starts of sentences, dropouts |
| T6 | T4 in a low voice (peak -30 dBFS) | 30 s | Lost frames |
| T7 | T4 shouted (peak -3…-1 dBFS) | 30 s | Clipping |
| T8 | T4 with a fan running | 30 s | Noise reduction |
| T9 | 10 s of room silence | 10 s | False voice |

Path (a): -12, -7, -4, 0, +4, +7, +12. Path (b): own pitch, -5, +5; 3 runs each, with the card both awake and rested.

#### Blind listening with one person

1. A script picks pieces of 5-8 s from T2, T4 and T5, matches their levels within 0.5 dB, shuffles the names and keeps the key.
2. **Can a difference be heard (ABX):** A old, B new, X one of the two; 16 trials. At least 12 correct are needed (probability by chance 3.8%, calculated).
3. **Which is preferred:** 16 pairs; the new version must be chosen at least 12 times.
4. **Score (0-100):** crackling, roboticness and intelligibility separately. A hidden original and a deliberately damaged sample are included; the idea is from [MUSHRA](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1534-3-201510-I!!PDF-E.pdf). If the hidden original scores below 90 the session does not count.
5. The same headphones and volume, 20 minutes at most, repeated the next day. The result holds only for that person.

#### Suggested acceptance criteria

Most targets are **suggestions** derived from the source and the "0" baseline, not standards.

| Measure | Now | Target | Test |
|---|---|---|---|
| 167 Hz buzz, hard consonants | 7.8-10.5 dB at +12 | ≤ 3 dB at every setting | S1, T2 |
| Power fluctuation in noise | 6.8 dB at +12 | ≤ 1 dB (today 1.0 at -12) | S3 |
| Level spread in voiced parts | Up to 4.2 dB | ≤ 1.5 dB | S1, T4 |
| Level depending on the starting point | 7.4 dB at +7 | ≤ 1.5 dB | S2 |
| Melody range (output/source) | -12, men 0.58-0.83; synthetic 0.01 | ≥ 0.90 | S1, S2, T4 |
| Pitch deviation, median | 10-61 cents | ≤ 25 cents (with suggestion 3, against the new target) | S1, T4 |
| Voiced frames lost, path (a) | Up to 8.1% | ≤ 3% | S1, T4, T6 |
| Octave errors, path (a) | Up to 11.3% (lower + upper) | ≤ 2% | S1, T4 |
| Formant shift | 3.5-3.75 at ±12 | ≤ 4 semitones | S1, T1 |
| Clipped samples | 0 (not tried with a loud input) | 0, peak ≤ -1 dBFS | T7, both paths |
| Clicks, difference from the source | Up to +14/min | ≤ +5/min, and confirmed by ear | S1, T3, T5 |
| Delay of the path (a) algorithm | 12 ms | ≤ 25 ms | Existing unit test |
| RVC pitch error, clean | YIN 21.6% / FCPE 12.8% | ≤ 13% | The 24 existing recordings |
| RVC false voice, clean | 2.1% / 6.2% | ≤ 5% | The 24 existing recordings, T9 |
| RVC dropouts | 0 in 2 runs of 30 s | 0 in 10 minutes | T5 in a loop |
| Blind listening | None | ≥ 12/16 preferred | T2, T4, T5 |

#### Not verified

- Whether the crackling the developer heard comes from these three flaws; there is no recording from a real microphone in their own language.
- The whole RVC path; nothing new was measured for this audit.
- The effect of the suggested solutions; none was tried.
- The delay figures of Rubber Band R3 and Signalsmith, the settings of w-okada v3, the inner method of Melodyne, the licence of TANDEM-STRAIGHT.
- The limit of formant shift that is acceptable by ear; 4 semitones rests on the current design.

The measuring scripts and the sounds they made are kept outside the repository.

---

# Part 2: Performance and delay

Labels: **[M]** measured (given or from the records of the repository), **[D]** written in the code or a document, **[I]** inference. No new timings were measured, because the card was training.

### Current state and bottlenecks

**Most important finding:** 232-242 ms is not the end-to-end delay. The measuring program only writes the value of `AsyncBlockProcessor::latencyMs()`. The microphone, the bridge and the output buffer are left out. With them the total is about 275 ms [I], and VB-Cable adds more.

#### Delay budget for sound

| Stage | Now (ms) | Target (ms) | Source |
|---|---|---|---|
| Microphone period (half, on average) | ~5 | 5 | 5 ms is asked for, the device often gives 10: `audio_engine.cpp:16-19` [D], the real value was not measured |
| Bridge queue (input period + 3 ms of safety) | ~13 | 13 | `audio_engine.cpp:210-213`, `audio_engine.h:27` [I] |
| Collecting a block | 100 | 100, later 80 | `voice_converter.h:17` [D] |
| Crossfade (20) + search for the best alignment (20) | 40 | 40 | `voice_converter.h:59-60` [D]; really 20-40 depending on the search [I] |
| Calculation (the time of the first block is locked in) | 42-50 | ≤40 | `async_block_processor.cpp:241-248` [M] |
| Margin | 50 (at most 110) | 50, able to shrink again | `audio_control.cpp:17`, `async_block_processor.h:25` [D] |
| Output buffer | ~20 | ≤20 | Not measured [I] |
| **Total** | **~275** | **≤270, later ≤245** | |
| VB-Cable | Not measured | To be measured | The default pipe is 7168 samples, at most 149 ms at 48 kHz [D]: https://vb-audio.com/Cable/VBCABLE_ReferenceManual.pdf |

#### Picture budget and synchronisation

The picture is held back: time = reported sound delay − 40 ms. Changes smaller than 30 ms are not followed (`video_control.cpp:394-403`).

| Stage | Time (ms) |
|---|---|
| Camera | Not measured |
| Deliberate waiting | ~235 ± 30 |
| Frame step (30 fps) | 0-33, 17 on average [I] |
| The avatar being read one frame late | 33 (`avatar_renderer.h:23`, `avatar_renderer.cpp:555-558`) |
| Virtual camera and the other application | Not measured |

**Risk [I]:** The delay of the camera and the avatar's frame are not taken into account. If the camera takes 50 ms (an assumption) and VB-Cable adds little, sound may run about 60 ms **ahead** of the picture. The difference is noticed from 45 ms with sound ahead and 125 ms with sound behind [D]: https://www.itu.int/dms_pubrec/itu-r/rec/bt/R-REC-BT.1359-1-199811-I!!PDF-E.pdf

#### Bottlenecks

1. **The card slows down because it has little to do.** The records show 840-1042 MHz and 24-47% use in P3; the reason code is 0x1, meaning "idle" [M]. No heat or power limit is visible in these records.
2. **The model is opened with variable sizes.** `frames` and `samples` are free in the inputs. The voice model has 85 `Shape` and 25 `Range` nodes [M, the file was read]. `onnx_session.cpp:12-29` does not fix the sizes.
3. **The margin grows but never shrinks.** At most +60 ms, for as long as the voice is loaded (`async_block_processor.cpp:43-44`, `:75-79`).
4. **The block size is chosen only at loading, by the fastest of three tries** (`voice_converter.cpp:63-78`, `:278-304`). It does not adapt to a game opened later.
5. **Every change of voice also loads the encoder again** (`audio_control.cpp:245-255`). That is 378 MB of the 493 MB of weights (77%). The broadcast stops meanwhile; for how long was not measured.
6. **With every block, pitch is searched again in the whole 1.3 seconds** (`voice_converter.cpp:134`): 7.7 ms [M].
7. **The card's queue has normal priority.** ONNX Runtime opens its queue without a priority [D]: https://raw.githubusercontent.com/microsoft/onnxruntime/v1.24.4/onnxruntime/core/providers/dml/dml_provider_factory.cc

**Threads:** The sound callbacks ask for MMCSS "Pro Audio", the sound priority of Windows (`audio_engine.cpp:119`). The model worker only has `TIME_CRITICAL` (`async_block_processor.cpp`, `hurryThisThread`). The picture has normal priority. No memory allocation or lock was seen in the callbacks; the allocations are in the model worker.

**Not a bottleneck:** copying between processor and card is about 0.8 MB per block [I]. Keeping data on the card (IO binding) is therefore expected to gain less than 1 ms.

#### Baseline that can be measured

| Measure | Value |
|---|---|
| Time per block, warm / live P3 / P0 | 42-49 / 50-69 / 34-50 ms (average) [M] |
| Time per block, sleeping card | 230-340 ms [M] |
| p95, p99, p99.9 | **Not measured** |
| Dropouts | 0 in runs of 6-30 s [M]; hourly rate **not measured** |
| GPU memory | ~690 MB more [M] |
| Avatar + camera | ~1.2 cores [M] |
| RAM, loading time, time to change the voice | **Not measured** |
| Battery, game, video call, 10+ minutes | **Not measured** |

### Similar projects and lessons

| Project | Solution and price | Lesson for us |
|---|---|---|
| RVC live interface | Announced delay 170 ms, 90 ms with ASIO; depends strongly on the driver: https://raw.githubusercontent.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/main/docs/en/README.en.md. In the local copy the default block is 250 ms, crossfade 50 ms, history 2.5 s (`realtime_gui.py:53-56`) | Our block is shorter. 170 ms was not measured under the same conditions and cannot be a direct target |
| RVC pitch finding | Only the new block + 50 ms is scanned (`rtrvc.py:282-286`) | An example for bottleneck 6 |
| w-okada v3 | A lighter pitch finder in 3.0.5, ~43 → ~40 ms on a Linux processor: https://newreleases.io/project/github/w-okada/voice-changer/release/v.3.0.5 | No delay figure was found for the "native engine" |
| WebRTC NetEq | The buffer target comes from statistics; it is adjusted in **both directions** by speeding sound up and slowing it down: https://webrtc.googlesource.com/src/+/refs/heads/main/modules/audio_coding/neteq/g3doc/index.md | Our margin only grows |
| Jamulus | The automatic buffer follows the measured jitter; a small buffer means more dropouts: https://jamulus.app/wiki/Software-Manual | The margin should be chosen by measuring, not by hand |
| OBS | Raises GPU priority on cards other than Intel; may need administrator rights: https://raw.githubusercontent.com/obsproject/obs-studio/master/libobs-d3d11/d3d11-subsystem.cpp | Priority should be tried against a game. The code is GPL and cannot be copied |
| NVIDIA Maxine | Acceptance: p95 < 10 ms of frame budget; cold and warm separately; 215 MiB for noise removal: https://docs.nvidia.com/maxine/afx/latest/WindowsAFXSDK/ReleaseReadiness.html | Percentiles instead of averages. Its work is lighter than ours |
| Discord | Turns Krisp off and says so when the processor is overloaded: https://support.discord.com/hc/en-us/articles/360040843952 | Gradual reduction under load, with a warning |
| Rule for real-time sound (the JUCE/ASIO world) | The worst case matters, not the average: http://www.rossbencina.com/code/real-time-audio-programming-101-time-waits-for-nothing (read in summary) | Our callbacks follow it |
| DirectML | Most efficient when sizes are known at opening; only maintained now, new work is in WinML: https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html | Fix the sizes first, then consider WinML |

Altered Studio gives no official delay figure and was not compared.

### Suggested approaches and test scenarios

The gains were not measured; they are **hypotheses**. Order: expected gain / effort.

| # | Suggestion | Expected | Effort | Dropped if |
|---|---|---|---|---|
| 0 | Record the time of every block and the ms that stayed silent | Precondition | Small | – |
| 1 | Fix the sizes (`AddFreeDimensionOverrideByName`) | Model 34 → 24-31 ms | Small | p50 gain < 2 ms |
| 2 | Search pitch only in new frames | 7.7 → ~1.5 ms | Medium | Pitch error rises by > 0.5 points |
| 3 | Keep the encoder in memory | Weights loaded on a change of voice −77% | Small | Time falls by less than 40% |
| 4 | Shrink the margin slowly | Up to −60 ms after a stall | Medium | Dropouts rise |
| 5 | High-priority queue (DML1) | p99 ≤ 95 ms during a game | Medium | p99 falls < 10%, or the game's fps falls > 5% |
| 6 | 80 ms block | −20 ms | Small, after 1-2 | p95 > 60 ms, or the quality limit of Part 1 is broken |
| 7 | FP16 (half precision) | Weights 493 → ~247 MB | Medium | The quality limit is broken, or memory falls by < 150 MB |
| 8 | Add a share for camera and avatar to the synchronisation | Error −33 ms and more | Small | The clap test is already within the limit |

The speed gain of FP16 is uncertain: 173 → 42 ms in an NVIDIA example (https://developer.nvidia.com/blog/end-to-end-ai-for-nvidia-based-pcs-optimizing-ai-by-transitioning-from-fp32-to-fp16), no gain for another user (https://learn.microsoft.com/en-us/answers/questions/937696/float16-vs-float-winml-model-performance). IO binding is not suggested.

#### Test scenarios

| Code | Situation | Length × repeats |
|---|---|---|
| K1 | Warm card, plugged in, sound only | 5 min × 5 |
| K2 | Card rested for 60 s, then on air | 1 min × 10 |
| K3 | Sound + avatar + camera | 5 min × 5 |
| K4 | K3 + WhatsApp video call (with the developer) | 10 min × 3 |
| K5 | K3 + game: limited to 60 fps and unlimited | 10 min × 3 each |
| K6 | K1 and K3 on battery | 5 min × 5 |
| K7 | Endurance, K3 | 30 min × 6 |
| K8 | Changing the voice | 20 times |
| K9 | Clap: delay and synchronisation, recorded from the output of VB-Cable | 20 claps |

**Rules**
- Nothing starts before training has ended. The state of the card (P-state, clock, heat, power, memory) is written once per second.
- Old and new versions run alternately (A-B-B-A) with the same recording.
- The unit is the **run**, not the block, because blocks in a row are not independent. A difference is accepted if the 95% interval excludes zero. With five runs this interval is rough; borderline cases get 10 runs.
- A run is discarded only for a reason written beforehand (such as a Windows update), and the discarded run is reported too.
- 0 dropouts in 30 minutes only means "fewer than 6 per hour" (95% confidence). Saying ≤1 per hour needs 0 in 3 hours in total; that is why K7 has 6 repeats.

A script for evaluating the runs (percentiles, blocks over the limit, confidence interval per run) was tried only with synthetic data and is kept outside the repository.

#### Suggested acceptance criteria

| Measure | Now | Target | Test |
|---|---|---|---|
| Time per block p50 / p95 / p99 | 42-69 avg. / none / none | ≤45 / ≤70 / ≤90 ms | K1, K3 |
| The same during a game, p99 | Not measured | ≤95 ms | K5 |
| Sound delay without VB-Cable | ~275 ms [I] | ≤270, later ≤245 ms | K1, K9 |
| Real end-to-end delay | Not measured | Measure first; temporary limit 300 ms | K9 |
| Growth of the delay after 30 min | Not measured | ≤10 ms | K7 |
| Dropouts, normal | 0 in a short run | ≤1/hour (0 in 3 hours) | K7 |
| Dropouts, game/call | Not measured | ≤6/hour, ≤300 ms/hour in total | K4, K5 |
| Cold start | ~0.5 s, 0 dropouts | p95 ≤1.3 s, 0 dropouts | K2 |
| Changing the voice | Not measured | p95 ≤2 s | K8 |
| Growth of GPU memory | ~690 MB | ≤750, with FP16 ≤550 MB | K3 |
| RAM | Not measured | ≤1.5 GB, growth in 30 min ≤20 MB | K7 |
| CPU, sound + avatar | ≥1.2 cores | ≤1.5 cores | K3 |
| GPU use at 1 GHz | 24-47% | p95 ≤60% | K3 |
| Difference between sound and picture | Not measured | Sound at most 40 ms ahead, 100 ms behind | K9 |
| Picture | 30 fps intended, not measured | ≥28 fps, p95 work per frame ≤25 ms | K3, K4 |
| Battery | Not measured | p95 ≤75 ms; otherwise a longer block + a warning | K6 |

**Reasons:** A block is heard as late when it comes 50 ms later than the first one, so the limit is about 95 ms. p99 ≤ 90 stays below it. If the time per block is permanently above 100 ms, no margin is enough. The limits for memory, RAM, CPU and changing the voice are engineering decisions and should be reviewed after the first measurement.

#### Not verified

- The real periods of the devices and the actual delay of VB-Cable.
- The delay of the camera; the difference between sound and picture is therefore only calculated.
- The effect of a high-priority queue with this driver, and all gains from 1 to 8.
- What the 690 MB consist of (weights / working memory).
- Whether Windows slows the program down when the window is minimised. The code has no setting against this; K3 should be run once minimised.
- The current inner buffer settings of NVIDIA Broadcast, Altered, Discord and JackTrip.
- Other computers. All figures come from a single RTX 3060 Laptop.

---

# Part 3: The filter chain and variants

Labels: **[M]** measured, **[D]** written in the code or a source, **[I]** inference or estimate.

Conditions: the unchanged sources were compiled outside the repository. i7-11800H, processor only, with training in the background, a synthetic 720p test image, one run. Camera, microphone and graphics card were not used; the repository was not touched.

### Current state and bottlenecks

**Picture**
- The order is fixed: mask/avatar → cartoon → grey → negative → blur → blocks (`video_engine.cpp:123-124`, `video_filter.cpp:71-95`). [D]
- Filters have no settings. Blur and blocks turn each other off (`video_filter.cpp:41-42`). The number of sets that can be reached is 2³ × 3 = **24**. [D]

**Sound**
- There is no general chain. The noise reducer wraps a single effect (`noise_reducer.h:97`). The choice is one of three: own voice, pitch or model (`audio_control.cpp:218-242`). [D]
- When the kind of voice, the model or the noise setting changes, the sound engine stops and starts again (`audio_control.cpp:130-151, 174-184`). [D] The length of the interruption was not measured.

**Most important finding: changing a setting on air freezes the picture.** Every change of filter deletes the queue of frames waiting for the sound (`video_engine.cpp:40, 112`). With a voice model the queue is about 195 ms (235 − 40; `video_control.cpp:396-402`). [M]

| Picture delay | Time between changes | Frames sent | Longest gap |
|---|---|---|---|
| 0 ms | 100 ms | 328 / 10.9 s | 52 ms |
| 195 ms | none | 266 / 10 s | 81 ms |
| 195 ms | 500 ms | 160 / 10.1 s | 299 ms |
| 195 ms | 100 ms | **0 / 11 s** | **10,952 ms** |

- If a slider is added to today's structure, the other side gets no frames at all while it is dragged.
- Even without changes about 11% of the frames are missing. Possible cause: if two frames are ready in the same round, only the last is sent (`video_engine.cpp:136-141`). [I]
- When the queue is deleted, the last old frame may stay in the virtual camera. So while a mask is put on no new bare frame is sent, but the last bare frame may stay frozen for about 200 ms. [I]

**Cost** [M]

| Picture, per frame | p50 / p99 ms | Sound, per 10 ms block | p50 / p99 ms |
|---|---|---|---|
| Grey | 0.26 / 1.08 | Noise reduction (20 ms delay) | 0.33 / 0.69 |
| Negative | 0.23 / 0.66 | Pitch (12 ms delay) | 0.23 / 0.34 |
| Blocks | 1.62 / 2.85 | 5-band equaliser* | 0.01 / 0.01 |
| Blur | 4.26 / 12.1 | Compressor* | <0.01 / 0.01 |
| Cartoon | 4.98 / 11.3 | Room reverb* | 0.01 / 0.02 |
| Four together (with blur) | 9.23 / **22.5** | | |

\* Simple trial code, not product code. p99: 99 of 100 measurements are below it. The time for mask and avatar is not included.

**Does the order really matter?** In 5 of 10 pairs the average difference is at most 0.12 levels (of 255), which is none. The 5 pairs that differ: the four pairs with cartoon (6.2-9.0) and blur/blocks (3.7). [M] The gain of free ordering is limited to these pairs.

**Saving**
- A persona stores filters as a number. Unknown bits are lost when it is read (`video_filter.cpp:45-53`). [D]
- Saving deletes the whole list and writes it again (`persona.cpp:90`). If an old version opens and saves a new file, the new fields are gone. [I]
- At most 9 personas are kept (`persona.h:27`). [D]
- The key of the sample pictures is only the bits (`video_control.cpp:244`). When order and settings are added, the key must change too. [D]

### Similar projects and lessons

| Source | How it solved this | Price accepted | Lesson for us |
|---|---|---|---|
| [OBS](https://docs.obsproject.com/reference-sources) | Ordered list; moving, on/off, backing up the list | No branches | The main model should be an ordered list |
| [OBS source loading](https://raw.githubusercontent.com/obsproject/obs-studio/master/libobs/obs-source.c) | Creates an empty placeholder for an unknown kind; no data is lost | The effect does not run | Keep unknown effects. OBS is GPL: the idea only, no code |
| [CLAP](https://raw.githubusercontent.com/free-audio/clap/main/include/clap/ext/latency.h), [VST3](https://steinbergmedia.github.io/vst3_dev_portal/pages/FAQ/Processing.html) | In CLAP the delay changes only on activation. In VST3 a bypassed plug-in delays the sound by its latency | A restart; delay even when off | An effect turned off on air should keep its delay |
| [LV2](https://lv2plug.in/ns/lv2core) | Turning on and off must be free of clicks; a deliberate echo does not count as delay | Extra work for the plug-in | The same two rules |
| [Ableton](https://www.ableton.com/en/manual/instrument-drum-and-effect-racks/) | Chain from left to right, up to 16 macro knobs (8 by default), variations of the settings | Branches add complexity | 1-3 main sliders per variant |
| [REAPER](https://dlz.reaper.fm/userguide/REAPER%20main%20changes%20665%20to%20668.pdf) | "Bypass" stays loaded and uses the processor; "offline" does not | Two separate concepts | One button for the user, the distinction inside |
| [JUCE graph](https://docs.juce.com/master/classAudioProcessorGraph.html) | Nodes and connections; rebuilt on the main thread | Users report a [latency compensation bug](https://forum.juce.com/t/bug-incorrect-internal-latency-compensation-in-juce-audio-graph/66385) | Without branches this class of bugs does not exist |
| [GStreamer](https://gstreamer.freedesktop.org/documentation/application-development/advanced/pipeline-manipulation.html) | Stop the flow, drain the old, connect the new | A short wait | Prepare the new chain first, then switch in one step |
| [FFmpeg](https://ffmpeg.org/ffmpeg-filters.html) | Chain with commas, graph with labels; some settings change while running | Not every setting changes live | "Changes live" should be written per setting |
| [PipeWire](https://docs.pipewire.org/page_module_filter_chain.html) | A single filter needs no connections written | Connecting by hand for several | Show no cables in the simple case |
| [Web Audio](https://developer.mozilla.org/en-US/docs/Web/API/AudioParam) | Settings change spread over time | A calculation per sample | A slider should spread over 20 ms |
| [Blender](https://docs.blender.org/manual/en/4.0/interface/controls/nodes/editing.html), [Nuke](https://learn.foundry.com/nuke/content/getting_started/using_interface/working_nodes.html) | A node is turned off without deleting it | A burden of learning | On/off for every effect |
| [NVIDIA Broadcast](https://www.nvidia.com/en-us/geforce/broadcasting/broadcast-app/faq.md) | As many effects as the card can carry; some do not combine | The load is left to the user | Show conflicts and the budget in the interface |
| [Lens Studio](https://docs.lensstudio.com/publish/submit-and-review/submission-guidelines) | Limits in numbers: ≥27 fps on an iPhone, 150 MB, 8 MB | Limits creativity | Acceptance limits in numbers |
| [Voicemod Voicelab 2](https://www.gamespress.com/Voicemod-launches-powerful-new-voice-creation-tool-built-with-ethicall) | Modules for "character, device, environment"; advanced settings stay separate | Two interfaces | Name the sound groups in this language |

In these examples, graphs are used for expert work with many sources and linear lists for live broadcasting. Mimora has one voice and one picture. [I]

### Suggested approaches and test scenarios

| Measure | A: Fixed slots | B: Ordered list with locked zones | C: Free graph |
|---|---|---|---|
| Clicks for "2 filters + a new variant" | 3 | 3 (+1 drag for the order) | about 8 |
| Arrangements with 5 filters (without settings) | 32 | 326 | unlimited |
| Estimated code (lines) | 350 | 900-1,200 | 3,000+ |
| Target for extra load, per frame | <0.05 ms | <0.05 ms | +0.67 ms of copying per branch [M] |
| Ordered pairs to try | 10 | 20 | infinite |
| Balancing the delay of branches | not needed | not needed | needed |

Lines of code and clicks in the graph are estimates. [I]

**Suggestion: B.** A new effect goes to the suggested place by itself; those who want to can drag it. For pairs where no difference in order was measured, the interface does not offer ordering.

```
Picture: [Mask/Avatar – locked, first] → colour/drawing → hiding (blur, blocks)
Sound:   noise reduction → [Own | Pitch | Model – one, locked]
         → formant*/robot → telephone/EQ → compressor → echo → room → [Limiter – locked, last]
```
\* Formant (the timbre of the mouth) becomes a setting inside the pitch shifter. Echo is not placed before the model: the model finds the words in this sound. [I] With a model today's behaviour stays: the model hears the raw sound, the pitch is found from the clean sound (`voice_converter.h:43-45`).

**Conflict rules**
- The same effect cannot be added twice.
- Blur + blocks: the second replaces the first (today's behaviour).
- Unusual pairs such as negative + avatar are allowed, without a warning.
- If the budget is exceeded, adding is not prevented; a warning with the measured time is shown. A hiding effect never turns itself off.

**Privacy rule (needs approval).** The queue is not deleted; waiting frames are covered with `hidePicture`.

| Change | Queue |
|---|---|
| A mask, avatar or hiding effect was added or made stronger | Waiting frames are covered |
| A colour or drawing setting changed | Left alone; the old look is sent for at most the length of the queue |
| An effect could not load, failed, or a hiding effect is unknown | The picture stays covered |

The second row loosens today's rule "the old look is never sent". `video_test.cpp:241` checks this rule with the negative filter; the test must change too.

**Draft of the interface**
```cpp
struct EffectInfo { const char* id; int version; Zone zone; bool hides;
                    std::vector<ParamInfo> params; };   // name, min, max, default, changes live
struct EffectSpec { std::string id; int version; bool on;
                    std::map<std::string, float> params; QJsonObject unknown; };
struct Variant    { QString name; std::vector<EffectSpec> picture, sound; /* + today's persona */ };

class SoundEffect : public AudioProcessor {            // prepare/process/latencyMs stay as they are
    virtual void setParam(int index, float v) noexcept = 0;  // atomic target, spread over 20 ms
};
class PictureEffect { virtual void apply(cv::Mat&) = 0;
                      virtual void setParam(int, float) noexcept = 0; };
```

**Changing while running**
- The interface thread builds the new chain and calls `prepare`. The sound thread takes the pointer at the start of a block and crossfades for 20 ms; the old chain is deleted on the interface side.
- The model is a single shared node; only the parts before and after it change.
- For the picture, mask and filter change together in one call. Today these are two calls (`video_control.cpp:330-332`).

**Delay:** total = the sum of the effects that are on and those bypassed on air; echo does not count. The picture delay follows this total. Because of today's 40 ms share and 30 ms dead zone, a difference of up to 70 ms can stay uncorrected (`video_control.cpp:396-400`). [I]

**Saving and moving over**
```json
{"schema":2,"name":"Night","voice":{"kind":"pitch","pitch":-4},
 "picture":[{"id":"mimora.cartoon","v":1,"on":true,"params":{"lines":0.5}},
            {"id":"mimora.blur","v":1,"on":true,"hides":true,"params":{"amount":0.4}}],
 "sound":[{"id":"mimora.echo","v":1,"on":false,"params":{"ms":180}}]}
```
1. The new format is written to a separate key, `variants`. The old `personas` is not deleted; an old version keeps reading it.
2. Old bits are turned into a list in today's fixed order. The default settings are today's numbers, so the output stays the same.
3. The even older single field `effect` is read too (`persona.cpp:67-71`).
4. An unknown effect is shown in grey, skipped and written back unchanged. With `hides:true` the picture is covered.

**Plug-ins by users: not for now.** Licences are no obstacle: [VST3](https://www.soundonsound.com/news/steinberg-adopt-mit-license-vst3) and [CLAP](https://raw.githubusercontent.com/free-audio/clap/main/LICENSE) are MIT. The obstacle is that a plug-in in the same process takes the broadcast down when it crashes, and that its time cannot be controlled. [I] The scheme of identities and versions leaves the door open; later they could run in a separate process.

**Order of work:** (1) behaviour of the queue, (2) picture list and saving, (3) sound chain, (4) new sound effects. No slider should be added before the first is done.

**Suggested acceptance criteria**

| Measure | Now | Target | How it is tested |
|---|---|---|---|
| 100 changes of a colour setting 100 ms apart, at 195 ms delay | 0 frames / 11 s [M] | ≥99% of frames, gap ≤100 ms | Test image, fake output |
| Frames at 195 ms delay without changes | 89% [M] | ≥99% | 60 s |
| Bare frames when a mask is put on | at most 1 (the limit of the test, `video_test.cpp:236`) | at most 1; covered frame within ≤67 ms | 0/195/300 ms delay, 100 repeats |
| Picture chain p99 | 22.5 ms (four together, during training) [M] | ≤15 ms; ≤28 ms with mask/avatar | 1,000 frames, idle and busy computer |
| Sound chain p99 (without the model) | about 1.0 ms (sum) [I] | ≤2 ms / 10 ms | 3,000 blocks |
| Memory allocation on the sound thread | no chain | 0 | `allocation_counter`, 100 changes |
| Clicks on a change | not measured | For a 440 Hz tone, difference between neighbouring samples ≤ 1.5 times the normal; 0 dropouts | 100 times on/off |
| Reported delay | noise 20, pitch 12 ms on average | 0 samples of error for fixed delays; ±3 ms for pitch | Impulse / cross-correlation |
| Change of delay when bypassed on air | the engine restarts | 0 samples | The same impulse test |
| All ordered pairs | 1 pair is tested | 20/20: format kept, no crash | Every pair |
| Save → load → save | bits only | Identical byte for byte; unknown fields kept | 1,000 random variants |
| Moving over from an old save | – | 0 pixels different in 24/24 sets | Old and new code side by side |
| "2 filters + variant" | 3 clicks [D] | ≤3 | Counting in the interface |

**Not verified**
- Time per frame of mask and avatar (the graphics card was not used); times on an idle computer.
- The difference in order with a real camera, freezing in a real call, and the last frame that stays in the virtual camera.
- The length of the interruption when the sound engine restarts.
- Order of effects and their maximum number in Voicelab: the official help page did not open.
- The full list of pairs that NVIDIA does not combine; REAPER's behaviour with a missing plug-in; the order of effects in Lens Studio.
- The documents of OBS, Web Audio and FFmpeg were read in part; some of the facts about Ableton, REAPER, Blender, Nuke, the VST3 licence and the JUCE bug rest on search summaries.

---

# Part 4: Interface and interaction

**Labels:** [M] measured or calculated, [D] a source or the code says so, [I] inference.
**Method:** Code, three screenshots (u1, u3, u4) and calculation. The program was not opened and there was no user test. Sizes are "logical pixels" (px): screen pixels divided by the Windows scale. The pictures are at 125%. The interface has been redrawn since; this part describes the earlier one.

### Current state and bottlenecks

**Main result:** The problem is not a lack of colour. A single white accent carries many meanings, and almost half of the problems on air are not shown in the window at all.

**Clutter**
- On the filter tab **32 controls** are visible at once (u1). On the mask and avatar tabs 33 (u3, u4). [M]
- In u1, **7 items** use the same white accent: the chosen voice, 3 filters, the tab, the persona and "Go on air". "Selected" and "press this" look the same (style.cpp:37, 42, 46; widgets.cpp:143). [M]
- Four actions look like plain text, not like buttons: Add a file, Train a voice, Adjust this voice, New persona (style.cpp:44). [M]
- In the resting window the only coloured control is the yellow icon of the closed camera. So an ordinary choice looks like a warning (widgets.cpp:96-97). [M]

**Eight frequent tasks** (starting from the middle of the preview) [M]

| Task | Clicks | Pointer travel |
|---|---|---|
| Go on air | 1 | 475 px |
| Mute the microphone | 1 | 365 px |
| Change the persona | 1 (or Ctrl+Alt+M + number) | 456 px |
| Choose a voice and hear it | 2 + about 10 s | 1265 px |
| Add a filter | 1 | 631 px |
| Choose a mask | 2 | 740 px |
| Adjust the voice | 2 + a drag | 873 px |
| New persona (name, voice, filter) | 3 + typing | about 1700 px |

Hearing yourself is 5 s of recording, then playing (audio_control.cpp:14). Comparing 7 voices takes at least **70 s**, without loading the models. [I]

**Contrast** (WCAG minimum: text 4.5:1, states and icons 3:1) [M]

| Pair | Ratio | Result |
|---|---|---|
| Main text / background | 14.26 | Passes |
| Pale text / background | 7.27 | Passes |
| White / red "Stop broadcasting" | 4.69 | Passes |
| The same button under the pointer | 4.00 | **Fails** |
| "On air" badge (#F1F1EF / red) | 4.15 | **Fails** |
| Red persona border / strip | 2.98 | **Fails** |
| Keyboard focus on the selected voice button | 2.82 | **Fails** |
| Option button / background | 1.15 | The edge is invisible; not a WCAG violation by itself because its text can be read |
| Slider line / background | 1.85 | Weak |

**Target size:** Voice buttons 32 px, tabs 34, tool buttons about 44, the slider knob 16 px. The WCAG 2.2 minimum is 24×24 px ([W3C](https://www.w3.org/WAI/WCAG22/Understanding/target-size-minimum.html)). Microsoft suggests 40×40 for touch ([Learn](https://learn.microsoft.com/en-us/windows/apps/develop/input/guidelines-for-targeting)).

**Feedback: 7 of 16 states are not shown in the window at all** [M, from the code]

| Visible (6) | Text only (3) | None (7) |
|---|---|---|
| On air, microphone off, camera off, sound device lost, camera lost, slow while loading a model | Model loading, training percentage, training finished | Dropout, slowing down while running, microphone overload, silent microphone, no face found, persona changed by shortcut, on air in the tray icon |

- The number of dropouts is only in Settings (settings_dialog.cpp:285).
- The microphone level is cut at 1.0 and overload is not mentioned (audio_control.cpp:344).
- Slowness is measured only while loading (audio_control.cpp:271).
- When the face is lost the picture is blurred, without a reason.
- A search for animations, warning sounds, tray messages and shortcuts inside the window gave **0 results** in the interface code.

**Window and text**
- The window opens 820 px high (main_window.cpp:79). On this computer (1920×1080, 125%) 816 px are usable. With the title bar it **overflows by about 36 px**. [M/I]
- The smallest height is about 575 px. It does not fit on a 1080p screen at 200% (510 px). [I]
- The interface had two languages then, with texts of equal length on average (ratio 0.99, 188 texts). Still, the English training line overflows in the right panel (296 px): percentage 316, "The new voice is ready" 325, "The voice could not be trained" 378 px. [M, calculated]

**Filter chain:** The order is fixed in the code: cartoon, grey, negative, blur/blocks (video_filter.cpp). The user does not see this order. Choosing blur turns blocks off without an explanation (video_filter.cpp:41-42).

**Keyboard:** A selected picture button looks the same when it has the focus (widgets.cpp:143). [D]

### Similar projects and lessons

| Program | How it solved this | Price | Lesson for us |
|---|---|---|---|
| Ableton Live | For every effect an on button, folding, ordering by dragging, a level meter between effects ([manual](https://www.ableton.com/en/live-manual/12/working-with-instruments-and-effects/)) | A dense screen | Chain = rows that fold |
| FL Studio | An on light in the slot, a master switch for all; name, colour, icon for a slot ([manual](https://www.image-line.com/fl-studio-learning/fl-studio-online-manual/html/mixer.htm)) | Free colours scatter the meaning [I] | Keep colour in a small icon area |
| SoundSource | Effects run from top to bottom; a warning appears when all are bypassed, single states are kept ([manual](https://rogueamoeba.com/support/manuals/soundsource?page=effects-overview)) | Bypass is in a menu | "Show without filters" must be reversible |
| OBS | On/off with an eye, the order changes the result ([forum](https://obsproject.com/forum/threads/rgb-filters-make-preview-window-too-bright.185350/post-678381)); green/yellow/red level ([guide](https://obsproject.com/kb/audio-mixer-guide)) | Users must know the order | Show the real order with numbers |
| NVIDIA Broadcast | Record yourself, turn the effect on and off while it plays; some effects do not combine; GPU meter ([guide](https://www.nvidia.com/en-us/geforce/guides/broadcast-app-setup-guide/)) | Every effect adds GPU load | **Speak once, hear every voice with the same recording** |
| Wave Link 3 | A name and an icon for every mix; target about -12 dB ([Elgato](https://www.elgato.com/explorer/products/wave/wave-link-3-0-software-overview/)) | The mix table must be learned [I] | A level meter with a target zone |
| Stream Deck | Icon from the library or a file; separate icons for on and off ([help](https://help.elgato.com/hc/en-us/articles/360028237271-Elgato-Stream-Deck-Customizing-Key-Icons)) | Effort to prepare | Give ready icons, leave changing them optional |
| GarageBand | The icon comes with the sound and changes with a right click ([Apple](https://support.apple.com/guide/garageband/gbndabebc9f9/mac)) | None | The default icon is automatic |
| macOS Control Centre | Few items, details on a click; a dot while the microphone is in use ([Apple](https://support.apple.com/guide/mac-help/mchl50f94f8f)) | An extra click | Open the details inside the row |
| Voicemod | Switches for the voice changer and for hearing yourself ([third party](https://www.positioniseverything.net/voicemods-most-common-issues-and-how-to-solve-them/)) | Could not be verified | Hearing yourself should always stay visible |
| Krisp | A test recording for noise removal ([release notes](https://mac.softpedia.com/progChangelog/Krisp-Changelog-142852.html)) | The flow could not be verified | Supports the lesson from NVIDIA |
| Snap Camera | When it closed, users missed shortcuts and favourites ([PetaPixel](https://petapixel.com/2023/01/06/the-snap-camera-filter-app-for-zoom-video-calls-is-shutting-down)) | Closed | Keep the shortcut |
| Windows 11 | The accent colour is used sparingly and for states ([Learn](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/color)); motion 83/167/250 ms ([Learn](https://learn.microsoft.com/en-us/windows/apps/design/motion/timing-and-easing)) | None | Take the durations as they are |

### Suggested approaches and test scenarios

**Solving the conflict between "colour only for states" and "more colour"**
1. The colour of the interface says three states: blue = active, red = going out, yellow = attention.
2. Identity colours stay inside the 28 px icon of a persona or voice. They do not spread to borders and buttons.
3. Everything else is grey. Every state is also told by an icon or text.

**Main window** (opens at 1180×740)

```
┌──────────────────────────────────────┬──────────────────────────┐
│ ● ON AIR                     232 ms  │ [🦊] Night           [⚙] │
│                                      │                          │
│              preview                 │ VOICE                    │
│                                      │ [◉] Painter  +2   [▶][▾] │
│                                      │ [◉] Reduce noise     [▾] │
│                                      │ [+ Sound effect]         │
│ Microphone ▮▮▮▮▮▮▯▯│▯  target │ loud │                          │
├──────────────────────────────────────┤ PICTURE   [No filters]   │
│ Others see and hear you              │ 🔒 Mask: Fox         [▾] │
│ [Listen] [Mic] [Cam] [■ STOP]        │ 1 [◉] Cartoon        [▾] │
├──────────────────────────────────────┤ 2 [◉] Black and white[▾] │
│ [🙂 Me 1] [🦊 Night 2] [✏ Comic 3] [+]│ [+ Add to picture]       │
└──────────────────────────────────────┴──────────────────────────┘
```

**An open row and the list for adding**

```
[◉] Painter  +2             [▶][▴]    + Add to picture
  Deep ───────●─── High   [Default]   Filter | Mask | Avatar
  [Change] [Icon] [Remove]            [picture ✓][picture ✓][picture]
                                      Blur takes the place of Blocks
```

- **Order:** As long as the core uses a fixed order, numbers are shown and dragging is not offered. Dragging and Alt+↑/↓ are added with the architecture of Part 3.
- **Privacy rule:** "No filters" affects only the preview. It never removes a mask or an avatar.
- **Price:** Choosing a voice or filter takes 2 clicks instead of 1. If the test time grows by more than 20%, the last 3 voices stay in the row as buttons.
- **Hearing a voice:** The last 5 s of raw recording are kept in memory, and [▶] plays them with the chosen voice. Waiting for seven voices falls from at least 70 s to about 40 s (5 + 7×5). [I]

**Colours** [M]

| Colour | Meaning | Contrast |
|---|---|---|
| #6FB3FF | Selected, running in the chain | background 7.35; strip 6.37; dark text on it 7.92 |
| #D93429 | On air, fill | white text 4.69 |
| #C22D23 | On-air button under the pointer | white text 5.69 |
| #F05A4A | On air, border | background 4.81; strip 4.17 |
| #E8B13A | Attention, something is needed | background 8.28 |
| #85878D | Slider, edge of a control | background 4.49 |
| #F1F1EF / #ADAEB1 | Text / secondary text | 14.26 / 7.27 |
| Identity: #3FBFA9 #B79CFF #E58BC1 #A5C95A #9AA3AD #C49A7A | No meaning, chosen by the user | strip at least 5.47; dark icon at least 6.80 |

- There is no green state colour. The difference between blue and green falls to 14 in blue-yellow colour blindness (colour difference ΔE, normally 78).
- The difference between yellow and red falls from 63 to 27 in green blindness. So both always come with an icon and text.
- "Go on air" stays neutral white, selected items turn blue. This separates the two meanings.

**Icons:** [Fluent UI System Icons](https://raw.githubusercontent.com/microsoft/fluentui-system-icons/main/LICENSE) (MIT). Reserve: [Lucide](https://lucide.dev/license) (ISC). The licence text is added to the package. Every persona and voice comes with an icon. Clicking the icon opens 24 ready icons, 6 colours and "Choose a picture".

**Feedback**

| Event | Visual | Sound | Duration |
|---|---|---|---|
| Broadcast started/ended | Red border, badge, tray icon | A short tone, only for the user, can be turned off | 167 ms |
| Persona changed (shortcut) | Icon and name on the screen | None | 167 ms in, 1.5 s |
| Model loading | Turning ring in the row, "no sound is sent" | None | Until done |
| Microphone overload | End of the meter yellow, "Too loud" | None | At least 2 s |
| No signal for 5 s on air | Yellow "No sound from the microphone" | None | Until fixed |
| Dropout | Yellow "1 dropout" | None | 5 s, the counter stays |
| Model too slow | Yellow icon in the row and a remedy | None | Until fixed |
| Camera or device lost | Yellow row, button with the remedy | One tone | Until solved |
| No face found | "Looking for a face, the picture is blurred" in the preview | None | Until found |
| Training | Thin bar in the button; a message at the end | None | Continuous |

- A warning sound never goes to the virtual cable.
- If the Windows flag for turning animations off ([SPI_GETCLIENTAREAANIMATION](https://learn.microsoft.com/en-gb/windows/win32/winauto/client-area-animation)) is set, the duration of motion is 0 ms. Text and colour stay.

**Order of work**
1. The 7 missing kinds of feedback, 4 contrast errors, window size, overflowing English text.
2. The colour system and separating selected from action.
3. Chain rows and the list for adding.
4. Comparing voices with one recording.
5. Icons that can be changed.
6. Ordering by dragging (depends on Part 3).

The same 8 tasks are measured before and after every step.

**Test scenarios**
- **5 seconds:** The screen is shown for 5 s. "On air? Which voice? How many filters?" Target: 3/3 per person.
- **First click:** 8 tasks on a screenshot. Success was found to be 87% when the first click is right and 46% when it is wrong ([Springer](https://link.springer.com/content/pdf/10.1007/978-3-642-02806-9_1.pdf)).
- **Number of people:** 5 people find about 85% of the problems, 3 people about 67% by the same model ([NN/g](https://www.nngroup.com/articles/why-you-only-need-to-test-with-5-users/)). A trial alone counts only as a comparison of times.
- **Time limits:** on air 3 s, microphone 2, persona 3, choosing and hearing a voice 15, filter 5, mask 6, adjusting 8, new persona 30 s. These are suggestions, calibrated with the current window in the first measurement.
- **Keyboard:** The mouse is unplugged and the 8 tasks are completed.
- **Scale:** 100, 125, 150, 175, 200% × two languages × 4 training states = 40 screenshots.
- **Colour blindness:** Three simulations and greyscale. The names of the states must be told correctly 10/10.
- **Acting out errors:** The 16 states are triggered one by one with fake sound and camera.

#### Suggested acceptance criteria

| Measure | Now | Target | How it is tested |
|---|---|---|---|
| Controls visible at once (2 filters, 4 personas) | 32 | ≤ 24 | Counting in a screenshot |
| Different meanings with the same accent | 2 (selected, action) | 1 | Checking the colour list |
| States without visible feedback | 7/16 | 0/16 | Acting out errors |
| Time from event to warning | Not measured | ≤ 300 ms (silent microphone 5 s) | Log with timestamps |
| Text contrast | Lowest 4.00 | ≥ 4.5 | Calculation script |
| State and focus contrast | Lowest 2.82 | ≥ 3.0 | Calculation script |
| Smallest target | 16 px (knob) | ≥ 24; frequently used ≥ 40 | Measuring widgets |
| Comparing 7 voices | ≥ 70 s | ≤ 45 s | Stopwatch |
| Correct first click | Not measured | ≥ 80% | 3-5 people × 8 tasks |
| Errors in 8 tasks | Not measured | ≤ 1 / person | Observation |
| Tasks finished by keyboard only | Not measured | 8/8 | Trial without a mouse |
| Window fits (1080p) | Overflows by about 36 px at 125% | 0 overflow at 100-200% | Screenshot |
| Cut-off text | 3 cases in English | 0 | Width test, two languages |
| Duration of motion | 0 (none) | 83-250 ms; 0 if turned off | Checking the code |

#### Not verified
- The overflows were calculated, not seen in the running window. u3 and u4 are from the previous version.
- The real tab order, screen reader behaviour and user times were not measured.
- No official source was found for the current screen, favourites and icon editing of Voicemod. The same holds for Krisp's test flow.
- The order of filters in OBS was not found in an official document; the source is a forum. The plug-in details of Logic Pro and Loopback could not be examined.
- Which switch in Settings controls SPI_GETCLIENTAREAANIMATION was not found in the documentation and must be tried on the machine.
- The real time for converting the raw recording again is unknown. The estimate of 40 s does not include loading the models.

---

# Synthesis and acceptance criteria

## Where the parts conflict

| # | Conflict | Suggested decision | Why |
|---|---|---|---|
| 1 | Delay / sound quality | Quality first. As long as the total delay does not exceed 300 ms, a few ms are spent on quality. The 80 ms block and half precision (FP16) are left for last | The developer's priority. Both can lower the quality and their gains were not measured |
| 2 | A true -12 / natural melody | The melody is kept, the shift becomes smaller if needed, and the interface says so | At -12, 54-67% of the targets of a man's voice are below 60 Hz and the melody is flattened |
| 3 | FCPE's small pitch error / its false voice | It does not become the default as it is today | The error falls from 21.4% to 12.8%, but false voice is 6.2%, above the 5% limit of Part 1. [AstraF0](https://github.com/KdaiP/AstraF0) and [SwiftF0](https://github.com/lars76/swift-f0) (both MIT) are compared on the same recordings first |
| 4 | Filters with settings / a flowing picture | No filter gets a slider before the frame queue is fixed | With changes 100 ms apart, 0 frames were sent in 11 seconds |
| 5 | A fast filter / privacy | A colour filter changes without waiting. When a mask, avatar, blur or blocks is added, the waiting frames are covered | 0.2 seconds of the old look was accepted, a bare face was not |
| 6 | A flexible chain / a simple interface | An ordered list is built, and only the chosen effects are on the screen. The right order comes by itself, dragging is optional | In 5 of 10 pairs the order makes no measurable difference |
| 7 | Few controls / few clicks | If choosing a voice takes 2 clicks instead of 1, the time is measured. If it grows by more than 20%, the last 3 voices stay on the screen | Simplicity is not a goal by itself |
| 8 | Hearing and comparing all voices / loading time | First the encoder is kept in memory, then listening is added | Every change of voice loads the encoder (77% of the weights) again |
| 9 | Two parts ask for the limiter | It is written once: at the end of both voice paths, locked | The same work is not done twice |
| 10 | Dropout criterion: 10 minutes / 3 hours | 10 minutes after every change, 3 hours in total before a release | 10 minutes is a quick check and does not prove an hourly rate |

## Order of work

A stage does not start before the previous one meets its own criteria. If a method does not improve its measure in two tries, it is dropped for the plan B in the table.

| Stage | Work | Condition to pass |
|---|---|---|
| 0. Measuring | The T1-T9 recordings (by the developer, about 4 minutes), graphics card runs, clap test, interface times | No "not measured" left in the table below |
| 1. Your own voice | The "s, sh, f" buzz, varying level, melody, limiter | A1-A6 |
| 2. Trained voice | Comparing pitch finders, fixing model sizes, keeping the encoder in memory | B1-B6 |
| 3. Picture flow and feedback | Frame queue, the 7 missing warnings, contrast, window size | C1-C3, D1-D3 |
| 4. Filter chain | Ordered list, save format, chain interface, icons | C4-C6, D4-D6 |
| 5. New effects | Telephone, echo, room and the like | The whole table again |

## Acceptance criteria

"Calculated" is an estimate that was not measured. Most targets are suggestions, not standards; if Stage 0 shows that a target makes no sense, the change comes up for approval again.

| No. | Measure | Now | Acceptance limit | Test |
|---|---|---|---|---|
| **A** | **Your own voice (deeper/higher)** | | | |
| A1 | Buzz in "s", "sh", "f" (167 Hz line) | 7.8-10.5 dB at +12 → **at most 2.0 dB, met** | ≤ 3 dB at every setting | S1, T2 |
| A2 | Varying level in voiced parts | Up to 4.2 dB → **at most 1.3 dB, met** | ≤ 1.5 dB | S1, T4 |
| A3 | Melody range (output / source) | 0.58-0.83 at -12 → **at least 0.91, met** | ≥ 0.90 | S1, T4 |
| A4 | Voiced frames lost | Up to 8.1% → at most 2.8% from -4 to +12; **3.1% at -7, 6.3% at -12: not met** | ≤ 3% | S1, T4, T6 |
| A5 | Clipping (paths A and B) | Path A, input at -0.2 dBFS: 0 clipped, peak -1.0 dBFS; **path B goes through the same limiter, not measured separately** | 0; peak ≤ -1 dBFS | T7 |
| A6 | Blind listening, old / new | The developer found both crackly: **not met** | ≥ 12 of 16 preferred | T2, T4, T5 |
| **B** | **Trained voice, delay, resources** | | | |
| B1 | Pitch error / false voice, clean recording | 21.6% / 2.1% | ≤ 13% / ≤ 5% | 24 recordings, T9 |
| B2 | Time for a 100 ms block, p95 / p99 | Not measured (average 42-69 ms) | ≤ 70 / ≤ 90 ms; p99 ≤ 95 during a game | K1, K3, K5 |
| B3 | Dropouts | 0 in 6-30 s | 0 in 10 minutes; 0 in 3 hours for a release | T5 in a loop, K7 |
| B4 | Delay without VB-Cable | About 275 ms (calculated) | ≤ 300 ms, growth in 30 minutes ≤ 10 ms | K7, K9 |
| B5 | Difference between sound and picture | Not measured | Sound at most 40 ms ahead, 100 ms behind | K9 |
| B6 | Changing the voice / graphics card memory | Not measured / about 690 MB | p95 ≤ 2 s / ≤ 750 MB | K8, K3 |
| **C** | **Picture and filter chain** | | | |
| C1 | 100 colour changes 100 ms apart | 0 frames / 11 s | ≥ 99% of frames, gap ≤ 100 ms | 195 ms delay |
| C2 | Frames sent without changes | 89% | ≥ 99% | 60 s |
| C3 | New bare frames when a mask is put on | At most 1 | 0 | 0/195/300 ms delay, 100 repeats |
| C4 | Picture chain, p99 | 22.5 ms (during training) | ≤ 15 ms; ≤ 28 ms with mask/avatar | 1,000 frames |
| C5 | Ordered pairs of effects | 1 pair is tested | 20/20 without a crash | Automatic test |
| C6 | Opening old personas | None | 0 pixels different in 24/24 combinations | Old and new code |
| **D** | **Interface** | | | |
| D1 | States without a visible warning | 7 of 16 | 0 | Every state is acted out |
| D2 | Text / state contrast, lowest | 4.00 / 2.82 | ≥ 4.5 / ≥ 3.0 | Calculation script |
| D3 | Window overflow and cut-off text | About 36 px, 3 texts (calculated) | 0 and 0 | 100-200%, two languages |
| D4 | Controls visible at once | 32 | ≤ 24 | Counting |
| D5 | Time to compare 7 voices | ≥ 70 s (calculated) | ≤ 45 s | Stopwatch |
| D6 | Right place on the first click | Not measured | ≥ 80% | 3-5 people × 8 tasks |

For C3, Part 3 suggested at most 1 frame. The limit was set to 0 because the rule about the bare face was not loosened.

## To know before approval

- In A1-A5 the values after "→" were measured on 1 January 2027: 4 speech files (S1), the first 30 seconds of each. They were not repeated with the developer's own recordings (T).
- The measure of A4 is not reliable at deep settings: a perfect synthetic voice made with the same pitch curve "loses" 4-14% of the frames at -12 and 1-12% at -7; our output loses 2-7%. Changing the limit is the developer's decision.
- The click measure rose from 27 to 39 per minute at -12 (source 16). Most new clicks are in voiced parts, so they may be widely spaced voice pulses; not confirmed by ear.
- The flaws in A1-A3 were measured. That they are the crackling the developer heard **has not been proven**; the T recordings and A6 will show it.
- The suggested gains are hypotheses until they are measured.
- All performance figures come from a single computer.
- The picture was measured in one run during training and must be repeated on an idle computer.
