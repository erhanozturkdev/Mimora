#!/usr/bin/env python3
"""Mimora's own pitch network, and the writer of library/pitch.onnx.

    python pitch_network.py pitch.pth pitch.onnx

The file takes 16 kHz audio and gives one pitch in Hz for every 10 ms, 0 where there is none, for
the middle of each 10 ms like src/core/f0_detector.cpp. Everything between the two is part of it.

The spectrum is laid out on a logarithmic scale of pitch, once for each harmonic, so that all the
harmonics of a voice lie on top of each other. A small network then looks for the place where they
meet. See train_pitch.py for the recordings and the training.
"""

import math
import sys
from pathlib import Path

import torch
from torch import nn
from torch.nn import functional as F

RATE = 16000
HOP = 160
LOWEST = 50.0  # Hz
STEPS = 36  # to the octave
PITCHES = 162  # up to 1107 Hz
WINDOWS = (1024, 2048)
HARMONICS = (0.5, 1, 2, 3, 4, 5, 6, 8)
THRESHOLD = 0.35  # how sure the network must be that there is a voice


class PitchNetwork(nn.Module):
    def __init__(self, width=24, layers=5):
        super().__init__()
        self.first = nn.Conv2d(len(HARMONICS) * len(WINDOWS), width, 1)
        self.around = nn.ModuleList(
            nn.Conv2d(width, width, (5, size), padding=(2, size // 2), groups=width)
            for size in (7 if i % 2 else 5 for i in range(layers))
        )
        self.norm = nn.ModuleList(nn.BatchNorm2d(width) for _ in range(layers))
        self.mix = nn.ModuleList(
            nn.Sequential(nn.Conv2d(width, 2 * width, 1), nn.ReLU(), nn.Conv2d(2 * width, width, 1))
            for _ in range(layers)
        )
        self.pitch = nn.Conv2d(width, 1, 1)
        self.voice = nn.Sequential(
            nn.Conv1d(2 * width + 1, 48, 5, padding=2), nn.ReLU(), nn.Conv1d(48, 1, 5, padding=2)
        )

    @staticmethod
    def spectrum(audio, size):
        """Loudness of [batch, harmonic, pitch, frame]."""
        # The Fourier transform as a convolution, which every graphics card can run.
        numbers = torch.arange(size, device=audio.device)
        turns = (numbers[: size // 2 + 1, None] * numbers[None]) % size
        angle = turns.float() * (2 * math.pi / size)
        window = 0.5 - 0.5 * torch.cos(numbers.float() * (2 * math.pi / size))
        waves = torch.cat([torch.cos(angle), torch.sin(angle)]) * window * (2 / size)
        side = (size - HOP) // 2
        padded = F.pad(audio[:, None], (side, side), mode="reflect")
        real, imaginary = F.conv1d(padded, waves[:, None], stride=HOP).chunk(2, 1)
        loud = torch.sqrt(real**2 + imaginary**2 + 1e-12)

        # Between two lines of the spectrum the loudness is interpolated; above it there is none.
        pitches = LOWEST * 2 ** (torch.arange(PITCHES).double() / STEPS)
        line = torch.cat([pitches * h for h in HARMONICS]) * size / RATE
        below = line.floor().long().clamp(max=size // 2 - 1)
        inside = (line < size // 2).double()
        upper = ((line - below) * inside).float()[:, None].to(audio.device)
        lower = ((1 - (line - below)) * inside).float()[:, None].to(audio.device)
        below = below.to(audio.device)
        result = loud[:, below] * lower + loud[:, below + 1] * upper
        return result.reshape(audio.shape[0], len(HARMONICS), PITCHES, -1)

    def scores(self, audio):
        """How well each pitch fits, [batch, pitch, frame], and whether there is one."""
        x = torch.log(torch.cat([self.spectrum(audio, size) for size in WINDOWS], 1) + 1e-5)
        loudest = x.amax((1, 2), keepdim=True)
        x = F.relu(self.first((x - loudest + 4) / 2))
        for around, norm, mix in zip(self.around, self.norm, self.mix):
            x = x + mix(norm(around(x)))
        seen = torch.cat([x.amax(2), x.mean(2), (loudest[:, 0] + 6) / 3], 1)
        return self.pitch(x)[:, 0], self.voice(seen)[:, 0]

    def forward(self, audio):
        """The pitch in Hz and how sure a voice is, 0 to 1."""
        fit, voice = self.scores(audio)
        steps = torch.arange(PITCHES, device=audio.device).float()[None, :, None]
        # The mean of the best pitches, weighted by how well they fit.
        near = ((steps - fit.argmax(1, keepdim=True)).abs() <= 3).float()
        weight = torch.softmax(fit, 1) * near
        step = (weight * steps).sum(1) / weight.sum(1)
        return LOWEST * torch.pow(2.0, step / STEPS), torch.sigmoid(voice)


class Exported(nn.Module):
    def __init__(self, network):
        super().__init__()
        self.network = network

    def forward(self, audio):
        hz, voice = self.network(audio)
        return hz * (voice > THRESHOLD).float()


def load(path):
    network = PitchNetwork()
    network.load_state_dict(torch.load(path, map_location="cpu", weights_only=True))
    return network.eval()


def export(network, path):
    torch.onnx.export(
        Exported(network).eval(),
        (torch.randn(1, 130 * HOP) * 0.1,),
        str(path),
        dynamo=False,
        opset_version=17,
        input_names=["audio"],
        output_names=["f0"],
        dynamic_axes={"audio": {1: "samples"}, "f0": {1: "frames"}},
    )
    leave_out_tables(path)


def leave_out_tables(path):
    """Replaces the tables of the Fourier transform, 20 MB, with the few steps that make them.

    ONNX Runtime takes these steps once, when it loads the file.
    """
    import onnx

    model = onnx.load(str(path))
    nodes = []
    for node in model.graph.node:
        size = next(
            (n for n in WINDOWS if node.op_type == "Constant"
             and list(node.attribute[0].t.dims) == [n + 2, 1, n]),
            None,
        )
        if size is None:
            nodes.append(node)
            continue
        steps = onnx.parser.parse_graph(f"""table () => (float[a, b, c] waves) {{
            zero = Constant <value_int = 0> ()
            one = Constant <value_int = 1> ()
            first = Constant <value_ints = [1]> ()
            size = Constant <value_int = {size}> ()
            lines = Constant <value_int = {size // 2 + 1}> ()
            line = Range (zero, lines, one)
            row = Unsqueeze (line, first)
            sample = Range (zero, size, one)
            product = Mul (row, sample)
            turns = Mod (product, size)
            number = Cast <to = 1> (turns)
            step = Constant <value_float = {2 * math.pi / size}> ()
            angle = Mul (number, step)
            cosine = Cos (angle)
            sine = Sin (angle)
            both = Concat <axis = 0> (cosine, sine)
            window = HannWindow (size)
            share = Constant <value_float = {2 / size}> ()
            scaled = Mul (window, share)
            table = Mul (both, scaled)
            waves = Unsqueeze (table, first)
        }}""").node
        for step in steps:
            for names in (step.input, step.output):
                names[:] = [node.output[0] if n == "waves" else f"{n}_{size}" for n in names]
        nodes.extend(steps)
    del model.graph.node[:]
    model.graph.node.extend(nodes)
    onnx.checker.check_model(model)
    onnx.save(model, str(path))


def check(network, path):
    """Compares the file with the network on sounds of several lengths."""
    import onnxruntime

    session = onnxruntime.InferenceSession(str(path), providers=["CPUExecutionProvider"])
    for frames in (96, 130, 301):
        time = torch.arange(frames * HOP) / RATE
        phase = torch.cumsum(180 + 60 * torch.sin(5 * time), 0) * (2 * math.pi / RATE)
        audio = sum(torch.sin(phase * k) / k for k in range(1, 12))[None] * 0.2
        audio[:, : frames * HOP // 5] = 0
        found = torch.from_numpy(session.run(None, {"audio": audio.numpy()})[0])
        with torch.no_grad():
            expected = Exported(network)(audio)
        if found.shape != (1, frames) or (found - expected).abs().max() > 0.5:
            raise SystemExit(f"{path} does not agree with the network")


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    network, output = load(sys.argv[1]), Path(sys.argv[2])
    export(network, output)
    check(network, output)
    print(f"Wrote {output}, {output.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
