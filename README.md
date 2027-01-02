# Mimora

Mimora changes your voice and your camera picture live and passes them on to other applications, such
as video calls, games and OBS. Everything is calculated on your own computer. It is free.

![Mimora](docs/mimora.jpg)

## What it does

- **Voices:** eight ready voices, deep and high, your own voice made deeper or higher, or a voice that
  you train from your own recordings
- **Picture:** filters, masks and 3D characters that follow your face
- **Personas:** change voice and picture together with a shortcut, in any application
- **Noise:** takes fans, keyboards and traffic out

## Install

1. Download `Mimora-Setup.exe` from [Releases](https://github.com/erhanozturkdev/Mimora/releases).
2. Open it. The file is not signed, so Windows may say "Windows protected your PC". Choose **More info**,
   then **Run anyway**. The setup asks for administrator permission, because it installs the virtual
   camera.
3. For the voice, install [VB-Cable](https://vb-audio.com/Cable/) as well and restart the computer. It
   is made by VB-Audio and not part of Mimora.

## Use

1. Choose a voice and a picture, then **Go on air**.
2. In the other application choose **CABLE Output** as the microphone and **Mimora** as the camera.

**Hear myself** lets you listen to the result before anybody else does.

## What you need

- 64-bit Windows 10 or 11
- About 2 GB of free space
- For the ready voices, a graphics card with DirectX 12. Tested on an RTX 3060 Laptop only; without a
  graphics card they are too slow.

This is a first version. It has been tested on one computer, so please
[report](https://github.com/erhanozturkdev/Mimora/issues) what does not work.

## Please use it fairly

Use the voice or face of a real person only with their consent, and do not pretend to be somebody else to
deceive. See the [terms of use](legal/terms.html) and the [privacy policy](legal/privacy.html). Mimora
sends nothing to the developer.

## Source code

You may read the code, but it is not open source: see [LICENSE](LICENSE). Notes for developers:
[DEVELOPMENT.md](DEVELOPMENT.md). Software and recordings by others:
[third-party-notices.txt](legal/third-party-notices.txt).
