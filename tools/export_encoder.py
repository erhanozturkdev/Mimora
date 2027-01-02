#!/usr/bin/env python3
"""Writes the ContentVec speech encoder that every RVC voice model needs, as an ONNX file.

The weights are the MIT-licensed `hubert_base` files published by the RVC project:

    https://huggingface.co/lj1995/VoiceConversionWebUI/tree/main/hubert_base

Download config.json and pytorch_model.bin into one folder, then:

    pip install torch transformers onnx
    python export_encoder.py hubert_base encoder.onnx

RVC v2 voices, the usual kind, need the default. Use --v1 for older voices.
"""

import argparse
from pathlib import Path

import torch
from transformers import HubertModel


class HubertWithProjection(HubertModel):
    """The checkpoint has one more layer than the standard class; only v1 uses it."""

    def __init__(self, config):
        super().__init__(config)
        self.final_proj = torch.nn.Linear(config.hidden_size, config.classifier_proj_size)


class Encoder(torch.nn.Module):
    def __init__(self, hubert, v1):
        super().__init__()
        self.hubert = hubert
        self.v1 = v1

    def forward(self, source):
        result = self.hubert(source.squeeze(1), output_hidden_states=self.v1)
        if self.v1:
            return self.hubert.final_proj(result.hidden_states[9])
        return result.last_hidden_state


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("folder", type=Path, help="folder with config.json and pytorch_model.bin")
    parser.add_argument("output", type=Path)
    parser.add_argument("--v1", action="store_true", help="for RVC v1 voices (256 features)")
    args = parser.parse_args()

    hubert = HubertWithProjection.from_pretrained(
        str(args.folder), local_files_only=True, attn_implementation="eager"
    )
    torch.onnx.export(
        Encoder(hubert.float().eval(), args.v1),
        (torch.randn(1, 1, 16080),),
        str(args.output),
        dynamo=False,
        opset_version=17,
        input_names=["source"],
        output_names=["embed"],
        dynamic_axes={"source": {2: "samples"}, "embed": {1: "frames"}},
    )
    print(f"Wrote {args.output} ({256 if args.v1 else 768} features)")


if __name__ == "__main__":
    main()
