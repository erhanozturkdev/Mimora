# Mimora: developer notes

Download and use: [README.md](README.md)

A real-time voice and picture changer for Windows. It processes the sound of the microphone and the
picture of the camera and passes them to Discord, OBS, games and video calls as a virtual microphone
and a virtual camera.

## State

Current state and next steps: [STATUS.md](STATUS.md).

| Stage | Work | State |
|---|---|---|
| 0 | Repository, CMake, vcpkg, automatic builds | Done |
| 1 | Passing sound through unchanged | Code ready, **to be tested locally** |
| 2 | Pitch shifting | Code ready, **to be tested locally** |
| 3 | RVC inference (C++) | Code ready, **to be tested on an RTX 3060** |
| 4 | Training tool | Code ready, **to be tested from the window on a graphics card** |
| 5 | Camera, filters, virtual camera | Code ready, **to be tested locally** |
| 6 | Interface and packaging | The persona interface and a setup file exist |

Verified in the cloud (without a microphone, camera or graphics card):

- **Passing sound through:** no dropouts in a 10-minute simulation with two virtual devices whose clocks
  differ by up to 300 ppm.
- **Pitch:** correct pitch from -12 to +12, no clicks, 24 ms average delay. The timbre of the mouth stays
  in place, so even the deepest voice can be understood.
- **RVC:** a speech recording was converted with the real ContentVec and RVC v2 networks (on the
  processor). Speech recognition gave the same text as the source except for two words. On the processor
  it ran about 3 times slower than real time; the speed on a graphics card was not measured there.
- **Picture:** the heaviest filter takes about 5 ms at 720p; the test image runs at 30 fps.

## Product decisions

- **Free of charge.** The setup file is on GitHub. The code is public, but all rights are reserved: see [LICENSE](LICENSE).
- **No GPL code.** LGPL libraries are only linked dynamically.
- **Filters were built first,** avatars after them. There is no face swapping.
- Whether the RVC weights may be used commercially is verified before a release.
- VB-Cable is not bundled without permission; users install it themselves.

## Setup and stage 1 test (Windows)

1. Install the [VB-Cable](https://vb-audio.com/Cable/) driver and restart the computer.
2. In the Windows sound settings, set the default format of `CABLE Input` and `CABLE Output` to **48000 Hz**.
   At any other rate Windows converts the sound and the low-latency mode cannot be used.
3. On GitHub, download `mimora-windows-x64` from the last successful run under **Actions > Windows**,
   unpack it and run `mimora.exe`.
4. The microphone and `CABLE Input` are chosen automatically; **Settings** changes them. Press **Go on air**.
5. In Discord, choose `CABLE Output` as the input device.

| Criterion | How to check |
|---|---|
| Discord hears the sound | Discord's microphone test, or a friend |
| 10 minutes without interruption | Run for 10 minutes: **Dropouts** must stay 0 and no skips may be heard |
| Delay < 50 ms | The measurement below |

**Measuring the delay:** The figures are in **Settings**. The delay shown there is an estimate calculated from
the buffer sizes. It does not include the driver, VB-Cable or the receiving application, so it is not enough for
the criterion. Record the microphone and `CABLE Output` on separate tracks in OBS, clap once, and read the
distance between the two peaks in an audio editor.

**Adjusting:** If there are dropouts, raise the **Safety buffer** in **Settings**. Every 1 ms adds 1 ms of delay.

**Limit:** The *dropouts* counter watches the application's own queue. It cannot see skips inside the driver. If
*late calls* rises, Windows cannot run the application in time.

## Testing pitch, RVC and picture

**Pitch of a trained voice.** A trained voice starts at its own pitch. To make it deeper or higher, open
**Adjust this voice** while the voice is selected; **Back to default** undoes it. The further from the middle, the more
artificial the voice. `tools/export_onnx.py --pitch-hz` writes the pitch of the model into the file; without it your own
pitch is used unchanged.

**Pitch (stage 2).** Choose **Adjust my voice** under **My voice**, go on air, and move the slider while speaking. The
total delay must stay below 100 ms.

**RVC (stage 3).** Two `.onnx` files are needed: the shared speech encoder and the voice model. RVC's `.pth` files cannot
be opened directly. To convert them (needs Python):

1. `tools/export_encoder.py` makes the encoder, once.
2. `tools/export_onnx.py` converts each `.pth` voice model.

Both files begin with step-by-step instructions. Use only your own voice or voices you have clear permission for; the
application asks you to confirm this when a voice file is added. **Model runs on** in **Settings** must show
`GPU (DirectML)`, and the first time shown (the calculation of one block) must stay clearly below 100 ms. The limit for the
total delay is 300 ms.

**Noise.** **Reduce background noise** in **Settings** is on at first; it removes fans, keyboards and traffic, but not people
talking in the background. It adds 20 ms of delay to your own voice and to the pitch setting, and none to a trained voice.
Turn it off when singing or playing an instrument. The option for `mimora-cli` is `--reduce-noise`.

**Finer pitch.** **Finer pitch for trained voices** in **Settings** is on at first; it reduces trembling and cracking in
trained voices. A small network of our own finds the pitch, and Mimora's simple method confirms it. Try turning it off if
people talking in the background get mixed in. The network is the bundled file `library/pitch.onnx`; `tools/pitch` trains it
again.

**Training a voice (stage 4).** Press **Train one from recordings...** under **My voice**. Choose the recordings (WAV or
FLAC), a name and a duration, and start. Mimora checks the recordings, trains the voice and adds it to your list; if no speech
encoder is selected, it sets that too. The recordings must be clear speech of one person without music: at least 3 minutes,
preferably 10-20. You may close the window and training continues; if you quit Mimora it stops and the training so far is
deleted. An NVIDIA graphics card with more than 4 GB of free memory is needed. The recordings never leave the computer; the cut
pieces are deleted when training ends.

Training is a Python program that is not part of Mimora. A **Training folder** is chosen once in the window:

| Path | Content |
|---|---|
| `venv` | Python: `torch` (CUDA), `transformers`, `onnx`, `scipy`, `soundfile` |
| `models/f0G48k.pth`, `models/f0D48k.pth` | The 48 kHz starting models of RVC v2 |
| `models/hubert_base` | `config.json` and `pytorch_model.bin` (see `tools/export_encoder.py`) |
| `code/rvc` | The RVC WebUI repository |
| `onnx/encoder.onnx` | Optional: a ready speech encoder; made if missing |

Mimora does not download these; the window names what is missing. How to run it by hand is at the start of
`tools/training/train_voice.py`.

**Picture (stage 5).** Install the virtual camera in **Settings** (Windows asks for administrator permission), choose your
camera and a filter, and go on air. Windows sees two virtual cameras:

- **Mimora:** Windows 11's own kind of virtual camera. Applications such as WhatsApp see only this one.
- **DirectShow Softcam:** the older kind, for Windows 10 and older applications. If you move the application folder after
  installing, install it again. 32-bit applications do not see it.

Mimora must be open when the other application selects the camera; while it is not on air, a picture saying that the camera is
off is sent. The picture is never written to disk; only your account and the camera service of Windows can read it.

**Mask.** Under **My picture**, choose Fox or Crystal in **Mask**, or add your own. Draw on the picture you get from **Save an
empty template**, hide the lines of the template and save it as a transparent PNG. Your face shows through the transparent parts;
in pictures without any, Mimora opens the eyes and the mouth. The mask measures the light of the room from your face. If no face
is found the picture is blurred; your face is never sent without the mask. Only one face is followed; if you put your hand in front
of your face, the mask stays on top of the hand. The face of a real person needs that person's clear consent.

**Avatar.** Under **My picture**, choose a GLB or VRM character with **Add an avatar** in **Avatar**. The file must have ARKit
expressions (blendshapes) and no compression such as Draco. The character replaces the whole picture and follows your head and
face; a mask cannot be used at the same time. While the character loads, or after an error, the picture is blurred and you are not
visible. If you leave the camera, the character returns to rest. The first second after the camera opens counts as your relaxed
face; if the character always smiles or frowns, relax your face and press **Measure my face again**. You are responsible for
following the licence of the files you add.

**Ready voices and avatars.** Whatever is in the folder `library` next to `mimora.exe` appears in the window by itself: the `.onnx`
files in `library/voices/deep` and `high`, `library/avatars/*.glb` or `*.vrm`, and `library/encoder.onnx` as the speech encoder.
The file name is the name shown. The repository holds only `pitch.onnx`; the setup file also brings the voices, the avatars and the
encoder.

## Structure

| Folder | Content |
|---|---|
| `src/core` | Logic without hardware: queue, clock drift, pitch, fundamental frequency, noise reduction, filters, file processing |
| `src/rvc` | The RVC model (ONNX Runtime) and its use on live sound |
| `src/training` | Running and watching voice training in a separate process |
| `src/avatar` | 3D character: reading files, following expressions and head, drawing with Direct3D 11 |
| `src/face` | Following the face and fitting the mask to it |
| `src/audio_io` | Microphone and output device (WASAPI) |
| `src/video_io` | Camera, virtual camera and the picture thread |
| `src/windows_camera` | The component loaded by the camera service of Windows |
| `src/ui` | The Qt window, in English only |
| `src/cli` | `mimora-cli`: does the same work on files |
| `legal` | Privacy policy, terms of use and licences; copied next to the application |
| `assets` | Face model, ready masks and the empty template |
| `tools` | Python tools that convert models to ONNX and draw the masks |
| `tools/pitch` | Training our own pitch network |
| `tools/setup` | Making the setup file |
| `tools/training` | Voice training (Python); copied next to the application |
| `tests` | GoogleTest tests |

Sound: microphone → `AudioBridge` → `AudioProcessor` → VB-Cable. The microphone and VB-Cable run on separate clocks;
`AudioBridge` keeps the queue steady by changing the reading speed by at most 0.5%. Slow work such as RVC runs on its own thread in
`AsyncBlockProcessor`; if it is late, the audio thread does not wait but plays silence and counts a dropout.

Picture: camera → fitted to 720p → mask or avatar → filters → virtual camera and preview.

Trying it on a file (without arguments it prints the options):

```
mimora-cli input.wav output.wav --pitch 4
mimora-cli input.wav output.wav --encoder encoder.onnx --voice voice.onnx
mimora-cli input.wav output.wav --encoder encoder.onnx --voice voice.onnx --pitch-model library/pitch.onnx
```

Files with a changed voice are marked as artificially produced (in the comment field of the WAV file).

## Building

GitHub Actions builds the Windows version on every push, so no local compiler is needed. To build locally you need Visual Studio
(C++), CMake 3.25+ and the environment variable `VCPKG_ROOT`:

```
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

On Linux (development and tests only) use the preset `linux`. Qt comes from the system (`qt6-base-dev`). `mimora --null-audio`
opens the window with virtual sound devices; timing is rough in this mode, so its counters mean nothing. **Test image** can be
chosen instead of a camera.

**Setup file.** Needs Inno Setup 6 or 7. The voices, avatars and speech encoder are not in the repository; pass the `library`
folder that holds them with `-Library`. The result is written to `build/setup`:

```
powershell -File tools/setup/build_setup.ps1 -Library D:\mimora-library
```

## Libraries

| Library | Use | Licence |
|---|---|---|
| miniaudio | Sound input and output, sound files | MIT-0 or public domain |
| ONNX Runtime 1.24.4 | Running models | MIT |
| MediaPipe Face Landmarker | Face points and expressions (`assets/face`) | Apache 2.0 |
| RNNoise 0.1.1 | Background noise reduction (`src/third_party/rnnoise`) | BSD-3-Clause |
| Our own pitch network | Finding the pitch (`library/pitch.onnx`) | Ours; trained on VCTK (CC BY 4.0) and Thorsten-Voice (CC0) |
| cgltf 1.15 | Reading character files | MIT |
| DirectML 1.15.4 | Calculation on the graphics card | Microsoft licence; allows distribution with the application |
| OpenCV 4 | Camera, image processing | Apache-2.0 |
| Softcam | Virtual camera | MIT |
| Qt 6 (qtbase) | Interface | LGPL-3.0; linked dynamically |
| GoogleTest | Tests only | BSD-3-Clause |

Choices that differ from the candidates in the specification:

- **miniaudio instead of RtAudio.** For WASAPI output, RtAudio 6.0.1 keeps a second buffer permanently full in front of the device
  buffer. According to its source, this costs about 40-52 ms on the output side alone with a 10 ms device period.
- **Our own pitch shifter instead of SoundTouch.** In the setting tried, SoundTouch added about 45 ms of delay and allocated memory
  on the audio thread whenever the pitch changed.
- **DirectML instead of CUDA.** Users do not have to install CUDA, and AMD and Intel cards work too. CUDA will be reconsidered if it
  is too slow on an RTX 3060.
