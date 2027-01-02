#!/usr/bin/env python3
"""Trains Mimora's pitch network, library/pitch.onnx. Needs a graphics card with CUDA.

    python train_pitch.py --lessons MADE [REAL] --minutes 15 --output pitch.pth
    python pitch_network.py pitch.pth pitch.onnx

A lessons folder has pairs of files: NAME.raw, float audio at 24 kHz, and NAME.f0, one float for
every 10 ms: the pitch in Hz, 0 for none, -1 for unknown. Each folder is used equally often.

The network in the repository learned from recordings that may be used commercially: speakers p226
and p231 of the CSTR VCTK Corpus (CC BY 4.0) and Thorsten-Voice (CC0), 1458 pieces of up to 9 s.

MADE   resynthesise.cpp turned each piece into four voices whose pitch is known exactly.
REAL   the same pieces untouched. The pitch is known where WORLD's Harvest and detectF0 of
       src/core/f0_detector.cpp agree to within 0.7 semitones; there is none where detectF0 finds
       none and Harvest neither, or the loudness is 45 dB below the peak.

It had 15 minutes with MADE alone and without hum, then 9 more (--start) with everything here.
"""

import argparse
import math
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import torch
from scipy.signal import resample_poly
from torch.nn import functional as F

from pitch_network import HOP, LOWEST, PITCHES, RATE, STEPS, PitchNetwork

FRAMES = 128
SAMPLES = FRAMES * HOP
BATCH = 24


def read(path):
    audio = resample_poly(np.fromfile(path, np.float32), 2, 3)
    pitch = np.fromfile(path.with_suffix(".f0"), np.float32)
    frames = min(len(audio) // HOP, len(pitch))
    audio = audio[: frames * HOP] / max(np.abs(audio).max(), 1e-3) * 0.7
    return (np.clip(audio, -1, 1) * 32767).astype(np.int16), pitch[:frames]


class Lessons:
    def __init__(self, folders):
        audio, pitch, self.ends = [], [], [0]
        for folder in folders:
            files = sorted(path for path in folder.glob("*.raw") if path.with_suffix(".f0").exists())
            with ThreadPoolExecutor(8) as pool:
                for a, p in pool.map(read, files):
                    audio.append(a)
                    pitch.append(p)
            self.ends.append(sum(map(len, pitch)))
            if self.ends[-1] - self.ends[-2] <= FRAMES:
                raise SystemExit(f"Not enough lessons in {folder}")
        self.audio = torch.from_numpy(np.concatenate(audio)).cuda()
        self.pitch = torch.from_numpy(np.concatenate(pitch)).cuda()

    def draw(self):
        folder = np.random.randint(len(self.ends) - 1, size=BATCH)
        begin = [np.random.randint(self.ends[i], self.ends[i + 1] - FRAMES) for i in folder]
        begin = torch.tensor(begin, device="cuda")[:, None]
        audio = self.audio[begin * HOP + torch.arange(SAMPLES, device="cuda")]
        return audio.float() / 32768, self.pitch[begin + torch.arange(FRAMES, device="cuda")]


def between(low, high):
    return torch.rand(BATCH, 1, device="cuda") * (high - low) + low


def sometimes(share):
    return (torch.rand(BATCH, 1, device="cuda") < share).float()


def level(x):
    return x.pow(2).mean(1, keepdim=True).sqrt() + 1e-5


def quieter(low, high):
    return 10 ** (-between(low, high) / 20)


def shaped(x, gain):
    return torch.fft.irfft(torch.fft.rfft(x) * gain, x.shape[1])


def coloured(x):
    """As through another microphone."""
    points = torch.randn(BATCH, 1, 9, device="cuda") * 0.8
    size = x.shape[1] // 2 + 1
    return shaped(x, F.interpolate(points, size, mode="linear", align_corners=True)[:, 0].exp())


def noise():
    return torch.randn(BATCH, SAMPLES, device="cuda")


def echo(x):
    tail = torch.randn(BATCH, 4000, device="cuda")
    tail *= torch.exp(-torch.arange(4000, device="cuda") / between(300, 1500))
    tail[:, :40] = 0
    tail /= tail.norm(dim=1, keepdim=True)
    size = 2 * SAMPLES
    return torch.fft.irfft(torch.fft.rfft(x, size) * torch.fft.rfft(tail, size), size)[:, :SAMPLES]


def hum():
    """What the mains leave in a recording: 50 or 60 Hz and its multiples."""
    seconds = torch.arange(SAMPLES, device="cuda") / RATE
    mains = 50 + 10 * sometimes(0.3) + between(-0.3, 0.3)
    result = sum(
        torch.sin(2 * math.pi * (mains * k * seconds + between(0, 1)))
        * between(0, 1) ** 2
        * (1 if k < 4 else 0.4)
        for k in range(1, 13)
    )
    return result / level(result)


def lesson(lessons):
    x, pitch = lessons.draw()
    x = coloured(x)
    x = x + echo(x) * between(0.1, 0.6) * sometimes(0.4)
    voice = level(x)

    kilohertz = torch.arange(SAMPLES // 2 + 1, device="cuda") * (RATE / SAMPLES / 1000)
    hiss = shaped(coloured(coloured(noise())), kilohertz.clamp(min=0.02) ** -between(0, 1))
    hiss = hiss / level(hiss)
    rumble = shaped(noise(), (kilohertz / 0.05).clamp(min=1) ** -2.5)
    rumble = rumble / level(rumble)
    mains = hum()
    others = coloured(lessons.draw()[0]) + lessons.draw()[0] * sometimes(0.5)
    x = x + hiss * voice * quieter(3, 40) * sometimes(0.7)
    x = x + others / level(others) * voice * quieter(8, 30) * sometimes(0.3)
    x = x + mains * voice * quieter(12, 60) * sometimes(0.5)
    x = x + rumble * voice * quieter(12, 55) * sometimes(0.35)

    # Now and then nobody speaks at all.
    empty = sometimes(0.06)
    rest = hiss * sometimes(0.6) + mains * sometimes(0.5) * between(0.1, 2)
    rest = rest + rumble * sometimes(0.3) * between(0.1, 2)
    x = x * (1 - empty) + rest * 0.05 * empty
    pitch = pitch * (1 - empty)
    return (x / level(x) * quieter(12, 50)).clamp(-1, 1), pitch


def train(lessons, network, minutes, output):
    optimizer = torch.optim.AdamW(network.parameters(), 2e-3, weight_decay=1e-3)
    steps = torch.arange(PITCHES, device="cuda").float()[None, :, None]
    begin, count = time.time(), 0
    while (done := (time.time() - begin) / (minutes * 60)) < 1:
        rate = 2e-3 * min(1, count / 300) * (0.5 + 0.5 * math.cos(math.pi * done)) + 1e-5
        for group in optimizer.param_groups:
            group["lr"] = rate
        audio, pitch = lesson(lessons)
        fit, voice = network.scores(audio)
        voiced, known = (pitch > 0).float(), (pitch >= 0).float()
        right = torch.log2(pitch.clamp(min=1) / LOWEST) * STEPS
        target = torch.exp(-0.5 * (steps - right[:, None]) ** 2)
        target = target / target.sum(1, keepdim=True).clamp(min=1e-6)
        wrong_pitch = -(target * F.log_softmax(fit, 1)).sum(1)
        wrong_pitch = (wrong_pitch * voiced).sum() / voiced.sum().clamp(min=1)
        wrong_voice = F.binary_cross_entropy_with_logits(voice, voiced, reduction="none")
        wrong_voice = (wrong_voice * known).sum() / known.sum().clamp(min=1)
        optimizer.zero_grad(set_to_none=True)
        (wrong_pitch + 2 * wrong_voice).backward()
        torch.nn.utils.clip_grad_norm_(network.parameters(), 1.0)
        optimizer.step()
        count += 1
        if count % 200 == 0:
            print(f"{count}: pitch {wrong_pitch.item():.3f}, voice {wrong_voice.item():.3f}")
    torch.save(network.state_dict(), output)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--lessons", type=Path, nargs="+", required=True)
    parser.add_argument("--minutes", type=float, default=15)
    parser.add_argument("--start", type=Path, help="continue with this network")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    network = PitchNetwork().cuda()
    if args.start:
        network.load_state_dict(torch.load(args.start, weights_only=True))
    train(Lessons(args.lessons), network, args.minutes, args.output)


if __name__ == "__main__":
    main()
