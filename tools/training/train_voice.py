#!/usr/bin/env python3
"""Trains a voice for Mimora from recordings of one person. Mimora starts this; by hand:

    python train_voice.py --home FOLDER --recordings LIST --work NEW_FOLDER --minutes 30

FOLDER is the training folder:

    venv                     Python with torch, transformers, onnx, scipy and soundfile
    models/f0G48k.pth      base models of RVC v2 at 48 kHz
    models/f0D48k.pth
    models/hubert_base     config.json and pytorch_model.bin, see ../export_encoder.py
    code/rvc                  checkout of the RVC WebUI, which provides the network code

LIST is a UTF-8 text file with the path of one WAV or FLAC file on each line. NEW_FOLDER receives
voice.onnx, and with --encoder also encoder.onnx. The standard output has one JSON object on each
line, see report.py; everything else goes to the standard error output.

Only train voices that are your own or that you have explicit permission to use.
"""

import argparse
import os
import shutil
import subprocess
import sys
import traceback
from pathlib import Path

from report import Reporter, TrainingError

TOOLS = Path(__file__).resolve().parent.parent
FREE_BYTES = 3 * 2**30
BATCH = 4  # needs 4.2 GB on the graphics card


def export(script, *arguments):
    # A process of its own, because the export replaces parts of the network code.
    command = [sys.executable, str(TOOLS / script), *map(str, arguments)]
    subprocess.run(command, check=True, stdout=sys.stderr, stderr=sys.stderr)


def run(args, reporter):
    recordings = [
        line for line in args.recordings.read_text(encoding="utf-8").splitlines() if line.strip()
    ]
    args.work.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(args.work).free < FREE_BYTES:
        raise TrainingError("disk_full")

    # Before loading PyTorch, so that unusable recordings are reported within seconds.
    from recordings import check

    reporter.stage("check")
    parts = args.work / "parts"
    minutes = check(recordings, parts, reporter)
    reporter.planned["prepare"] = 15 + minutes * 2

    reporter.stage("prepare")
    import torch

    device = "cpu" if args.cpu else "cuda"
    if not args.cpu and not torch.cuda.is_available():
        raise TrainingError("no_gpu")
    from features import prepare
    from network import train

    models, rvc = args.home / "models", args.home / "code/rvc"
    sys.path.insert(0, str(rvc))
    voice = args.work / "voice.pth"
    result = args.work / "voice.onnx"
    try:
        items = prepare(parts, models / "hubert_base", device, reporter)
        if device == "cuda":
            torch.cuda.empty_cache()
        reporter.stage("train")
        train(items, voice, models, rvc, args.minutes, args.batch, device, reporter)
    except torch.OutOfMemoryError as error:
        raise TrainingError("gpu_memory") from error

    reporter.stage("export")
    pitch = torch.cat([item["f0"].flatten() for item in items]).float()
    voiced = pitch[pitch > 0]
    # Mimora brings every speaker to this pitch.
    usual = ["--pitch-hz", float(voiced.median())] if len(voiced) else []
    export("export_onnx.py", "--rvc", rvc, *usual, voice, result)
    finished = {"file": str(result)}
    if args.encoder:
        encoder = args.work / "encoder.onnx"
        ready = args.home / "onnx/encoder.onnx"
        if ready.is_file():
            shutil.copyfile(ready, encoder)
        else:
            export("export_encoder.py", models / "hubert_base", encoder)
        finished["encoder"] = str(encoder)
    reporter.send("finished", **finished)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--home", type=Path, required=True, help="the training folder")
    parser.add_argument("--recordings", type=Path, required=True, help="text file with the paths")
    parser.add_argument("--work", type=Path, required=True, help="folder for the results")
    parser.add_argument("--minutes", type=float, default=30, help="length of the training itself")
    parser.add_argument("--batch", type=int, default=BATCH)
    parser.add_argument("--encoder", action="store_true", help="also provide the speech encoder")
    parser.add_argument(
        "--cpu",
        action="store_true",
        default=os.environ.get("MIMORA_TRAINING_CPU") == "1",
        help="use the processor; far too slow for anything but tests",
    )
    args = parser.parse_args()
    args.home, args.work = args.home.resolve(), args.work.resolve()

    reporter = Reporter(
        {"check": 5, "prepare": 45, "train": args.minutes * 60, "export": 40}
    )
    try:
        run(args, reporter)
    except TrainingError as error:
        traceback.print_exc()
        reporter.send("error", code=error.code, detail=error.detail)
        return 1
    except Exception as error:  # Mimora shows the reason; the log has the rest
        traceback.print_exc()
        reporter.send("error", code="failed", detail=f"{type(error).__name__}: {error}"[:300])
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
