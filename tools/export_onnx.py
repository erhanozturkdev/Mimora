#!/usr/bin/env python3
"""Converts an RVC voice model (.pth) to the ONNX file that Mimora loads.

Needs PyTorch, the `onnx` package and a checkout of the RVC WebUI, which provides the network code:

    git clone https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI rvc
    pip install torch onnx
    python export_onnx.py --rvc rvc voice.pth voice.onnx

Only convert voices that are your own or that you have explicit permission to use.
"""

import argparse
import sys
from pathlib import Path

import torch


class ExportModel(torch.nn.Module):
    """The inference path of the RVC synthesizer, with the random noise as an input.

    `skip` leaves out the first frames of the result, so that live conversion does not spend time
    on audio that was already played.
    """

    def __init__(self, net):
        super().__init__()
        self.net = net

    def forward(self, phone, phone_lengths, pitch, pitchf, ds, rnd, skip):
        g = self.net.emb_g(ds).unsqueeze(-1)
        m_p, logs_p, x_mask = self.net.enc_p(phone, pitch, phone_lengths)
        z_p = (m_p + torch.exp(logs_p) * rnd * 0.66666) * x_mask
        z = self.net.flow(z_p, x_mask, g=g, reverse=True) * x_mask
        return self.net.dec(z[:, :, skip:], pitchf[:, skip:], g=g)


def relative_embeddings(self, embeddings, length):
    index = torch.arange(1 - length, length) + self.window_size
    inside = (index >= 0) & (index <= 2 * self.window_size)
    picked = embeddings[:, index.clamp(0, 2 * self.window_size)]
    return picked * inside.to(picked.dtype).unsqueeze(-1)


def relative_to_absolute(self, x):
    batch, heads, length, _ = x.size()
    steps = torch.arange(length)
    index = steps.unsqueeze(0) - steps.unsqueeze(1) + length - 1
    return x.gather(3, index.expand(batch, heads, length, length))


def absolute_to_relative(self, x):
    batch, heads, length, _ = x.size()
    index = torch.arange(1 - length, length).unsqueeze(0) + torch.arange(length).unsqueeze(1)
    inside = (index >= 0) & (index < length)
    index = torch.minimum(index.clamp(min=0), torch.as_tensor(length) - 1)
    picked = x.gather(3, index.expand(batch, heads, length, 2 * length - 1))
    return picked * inside.to(x.dtype)


def allow_any_length(example, model):
    """Replaces RVC attention helpers that would fix the exported file to one input length."""
    from infer.module.attentions import MultiHeadAttention

    def run():
        torch.manual_seed(0)  # the network adds random noise of its own
        with torch.no_grad():
            return model(*example)

    before = run()
    MultiHeadAttention._get_relative_embeddings = relative_embeddings
    MultiHeadAttention._relative_position_to_absolute_position = relative_to_absolute
    MultiHeadAttention._absolute_position_to_relative_position = absolute_to_relative
    difference = (run() - before).abs().max().item()
    if difference > 1e-3:
        sys.exit(f"This RVC version is not supported (result changed by {difference}).")


def load(path):
    checkpoint = torch.load(path, map_location="cpu", weights_only=True)
    if "weight" not in checkpoint or "config" not in checkpoint:
        sys.exit(f"{path} is not a finished RVC voice model (no 'weight' and 'config').")
    if int(checkpoint.get("f0", 1)) != 1:
        sys.exit("Models trained without pitch guidance (f0 = 0) are not supported.")

    from infer.module.models import SynthesizerTrnMs256NSFsid, SynthesizerTrnMs768NSFsid

    version = checkpoint.get("version", "v1")
    config = list(checkpoint["config"])
    config[-3] = checkpoint["weight"]["emb_g.weight"].shape[0]
    network = SynthesizerTrnMs768NSFsid if version == "v2" else SynthesizerTrnMs256NSFsid
    net = network(*config, is_half=False)
    del net.enc_q  # only used in training
    missing, _ = net.load_state_dict(checkpoint["weight"], strict=False)
    if missing:
        sys.exit(f"The model file is incomplete; missing: {missing[:5]}")
    net.float().eval()
    net.remove_weight_norm()
    return ExportModel(net), 768 if version == "v2" else 256, int(config[-1])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--rvc", type=Path, required=True, help="folder of the RVC WebUI checkout")
    parser.add_argument("--pitch-hz", type=float, help="usual pitch of the speaker")
    args = parser.parse_args()
    input_path, output_path = args.input.resolve(), args.output.resolve()
    sys.path.insert(0, str(args.rvc.resolve()))

    model, features, sample_rate = load(input_path)
    frames = 200
    example = (
        torch.randn(1, frames, features),
        torch.tensor([frames]),
        torch.randint(1, 255, (1, frames)),
        torch.rand(1, frames) * 200 + 100,
        torch.tensor([0]),
        torch.randn(1, 192, frames),
        torch.tensor(100),
    )
    allow_any_length(example, model)
    torch.onnx.export(
        model,
        example,
        str(output_path),
        dynamo=False,
        opset_version=17,
        input_names=["phone", "phone_lengths", "pitch", "pitchf", "ds", "rnd", "skip"],
        output_names=["audio"],
        dynamic_axes={
            "phone": {1: "frames"},
            "pitch": {1: "frames"},
            "pitchf": {1: "frames"},
            "rnd": {2: "frames"},
            "audio": {2: "samples"},
        },
    )

    import onnx

    exported = onnx.load(str(output_path))
    properties = {"mimora.sample_rate": str(sample_rate)}
    if args.pitch_hz:
        properties["mimora.pitch_hz"] = f"{args.pitch_hz:.1f}"
    onnx.helper.set_model_props(exported, properties)
    onnx.checker.check_model(exported)
    onnx.save(exported, str(output_path))
    print(f"Wrote {output_path} ({features} features, {sample_rate} Hz)")


if __name__ == "__main__":
    main()
