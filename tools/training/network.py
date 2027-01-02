"""Trains one RVC v2 voice, starting from the published base models."""

import json
import os
import random
import time

import torch
import torch.nn.functional as F
from transformers.audio_utils import mel_filter_bank

from report import TrainingError

HOP = 480
CROP = 400  # frames of a sentence that are used at once
CONFIG_NAMES = (
    "inter_channels",
    "hidden_channels",
    "filter_channels",
    "n_heads",
    "n_layers",
    "kernel_size",
    "p_dropout",
    "resblock",
    "resblock_kernel_sizes",
    "resblock_dilation_sizes",
    "upsample_rates",
    "upsample_initial_channel",
    "upsample_kernel_sizes",
    "spk_embed_dim",
    "gin_channels",
)


class Spectrum:
    def __init__(self, device):
        bank = mel_filter_bank(
            1025, 128, 0.0, 24000.0, 48000, norm="slaney", mel_scale="slaney"
        )
        self.mel = torch.from_numpy(bank).float().T.to(device)
        self.window = torch.hann_window(2048).to(device)

    def linear(self, audio):
        audio = F.pad(audio.unsqueeze(1), (784, 784), mode="reflect").squeeze(1)
        s = torch.stft(
            audio, 2048, HOP, 2048, self.window, center=False, return_complex=True
        )
        return torch.sqrt(s.real**2 + s.imag**2 + 2e-7)

    def to_mel(self, linear):
        return torch.log(torch.clamp(self.mel @ linear, min=2e-6))


def make_batch(items, device):
    lengths = [min(CROP, len(item["f0"])) for item in items]
    longest = max(lengths)
    count = len(items)
    phone = torch.zeros(count, longest, 768)
    pitch = torch.ones(count, longest, dtype=torch.long)
    f0 = torch.zeros(count, longest)
    wav = torch.zeros(count, longest * HOP)
    for k, (item, n) in enumerate(zip(items, lengths)):
        first = random.randint(0, (len(item["f0"]) - n) // 2) * 2
        part = slice(first, first + n)
        phone[k, :n] = item["phone"][part].float()
        pitch[k, :n] = item["pitch"][part]
        f0[k, :n] = item["f0"][part]
        wav[k, : n * HOP] = item["wav"][first * HOP : (first + n) * HOP]
    return [x.to(device) for x in (phone, torch.tensor(lengths), pitch, f0, wav)]


def save(generator, model_config, epoch, path):
    """In the format of RVC's own finished voices, which export_onnx.py reads."""
    weight = {k: v.half().cpu() for k, v in generator.state_dict().items() if "enc_q" not in k}
    config = [1025, 32, *[model_config[name] for name in CONFIG_NAMES], 48000]
    voice = dict(
        weight=weight, config=config, info=f"{epoch}epoch", sr="48k", f0=1, version="v2"
    )
    temporary = path.with_suffix(".tmp")
    torch.save(voice, str(temporary))
    os.replace(temporary, path)


def train(items, output, models, rvc, minutes, batch, device, reporter):
    """`rvc` is the RVC checkout, which has to be on sys.path already."""
    from infer.module import commons
    from infer.module.models import MultiPeriodDiscriminatorV2, SynthesizerTrnMs768NSFsid

    if len(items) < batch:
        raise TrainingError("too_short", "0")
    config = json.loads((rvc / "configs/v2/48k.json").read_text(encoding="utf-8"))
    settings, model_config = config["train"], config["model"]
    segment = settings["segment_size"]
    torch.manual_seed(1)
    random.seed(1)
    torch.backends.cudnn.benchmark = True
    spectrum = Spectrum(device)

    generator = SynthesizerTrnMs768NSFsid(
        1025, segment // HOP, **model_config, is_half=False, sr=48000
    ).to(device)
    discriminator = MultiPeriodDiscriminatorV2(False).to(device)
    for net, name in ((generator, "f0G48k.pth"), (discriminator, "f0D48k.pth")):
        base = torch.load(str(models / name), map_location="cpu", weights_only=True)
        net.load_state_dict(base["model"])

    # Half precision needs the graphics card. The processor, which is only for tests, does without.
    half = device == "cuda"
    precision = lambda: torch.autocast(device, torch.float16 if half else None, enabled=half)
    optimizers = [
        torch.optim.AdamW(
            net.parameters(), settings["learning_rate"], betas=settings["betas"], eps=settings["eps"]
        )
        for net in (generator, discriminator)
    ]
    schedules = [
        torch.optim.lr_scheduler.ExponentialLR(o, settings["lr_decay"]) for o in optimizers
    ]
    optimizer_g, optimizer_d = optimizers
    scaler = torch.amp.GradScaler(device, enabled=half)
    speaker = torch.zeros(batch, dtype=torch.long).to(device)

    seconds = minutes * 60
    started = last = time.monotonic()
    step = epoch = 0
    sums = {}
    while time.monotonic() - started < seconds:
        epoch += 1
        random.shuffle(items)
        generator.train()
        discriminator.train()
        for first in range(0, len(items) - batch + 1, batch):
            phone, lengths, pitch, f0, wav = make_batch(items[first : first + batch], device)
            linear = spectrum.linear(wav)
            with precision():
                made, ids, _, mask, (_, z_p, m_p, logs_p, _, logs_q) = generator(
                    phone, lengths, pitch, f0, linear, lengths, speaker
                )
            made = made.float()
            real = commons.slice_segments(wav.unsqueeze(1), ids * HOP, segment)
            real_mel = commons.slice_segments(spectrum.to_mel(linear), ids, segment // HOP)

            with precision():
                on_real, on_made, _, _ = discriminator(real, made.detach())
            loss_d = sum(
                ((1 - r.float()) ** 2).mean() + (m.float() ** 2).mean()
                for r, m in zip(on_real, on_made)
            )
            optimizer_d.zero_grad(set_to_none=True)
            scaler.scale(loss_d).backward()
            scaler.step(optimizer_d)

            with precision():
                _, on_made, features_real, features_made = discriminator(real, made)
            loss_mel = (
                F.l1_loss(real_mel, spectrum.to_mel(spectrum.linear(made.squeeze(1))))
                * settings["c_mel"]
            )
            loss_features = 2 * sum(
                (r.float().detach() - m.float()).abs().mean()
                for layers_real, layers_made in zip(features_real, features_made)
                for r, m in zip(layers_real, layers_made)
            )
            loss_g = sum(((1 - m.float()) ** 2).mean() for m in on_made)
            z_p, logs_q, m_p, logs_p, mask = (
                v.float() for v in (z_p, logs_q, m_p, logs_p, mask)
            )
            divergence = logs_p - logs_q - 0.5 + 0.5 * (z_p - m_p) ** 2 * torch.exp(-2 * logs_p)
            loss_kl = (divergence * mask).sum() / mask.sum()
            optimizer_g.zero_grad(set_to_none=True)
            scaler.scale(loss_mel + loss_features + loss_g + loss_kl).backward()
            scaler.step(optimizer_g)
            scaler.update()
            step += 1

            losses = dict(mel=loss_mel, kl=loss_kl, fm=loss_features, gen=loss_g, disc=loss_d)
            for name, value in losses.items():
                sums.setdefault(name, []).append(value.detach())
            now = time.monotonic()
            if step % 50 == 0:
                means = {k: round(torch.stack(v).mean().item(), 3) for k, v in sums.items()}
                memory = torch.cuda.max_memory_reserved() / 2**30 if half else 0
                print(
                    f"step {step}, epoch {epoch}, {50 / (now - last):.2f} steps/s,"
                    f" {memory:.2f} GB, {means}",
                    flush=True,
                )
                sums = {}
                last = now
            reporter.progress(min(1.0, (now - started) / seconds))
            if now - started >= seconds:
                break
        for schedule in schedules:
            schedule.step()
    save(generator, model_config, epoch, output)
    print(f"finished: epoch {epoch}, step {step}")
