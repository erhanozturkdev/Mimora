"""Turns sentences into training data: 48 kHz audio, ContentVec features, pitch as in Mimora."""

import numpy as np
import soundfile as sf
import torch
from scipy.signal import resample_poly, sosfilt
from transformers import HubertModel

from recordings import FRAME, RATE, RUMBLE_FILTER
from report import TrainingError


def candidates(dip, min_lag, max_lag):
    """The possible periods of one frame: log2 of the period, pitch and cost. First: no pitch."""
    lags = np.arange(min_lag, max_lag + 1)
    before, at, after = dip[lags - 1], dip[lags], dip[lags + 1]
    chosen = (at <= 0.7) & (at <= before) & (at < after)
    lags, before, at, after = lags[chosen], before[chosen], at[chosen], after[chosen]
    period = lags + np.clip(0.5 * (before - after) / (before - 2 * at + after), -0.5, 0.5)
    octave = np.log2(period)
    cost = at + 0.03 * (octave - 7.3)
    best = np.sort(np.argsort(cost, kind="stable")[:8])
    return np.r_[0, octave[best]], np.r_[0, 16000 / period[best]], np.r_[0.45, cost[best]]


def detect_pitch(audio, device):
    """The same method as src/core/f0_detector.cpp, for all frames of 16 kHz audio at once."""
    window, min_lag, max_lag = 480, 14, 320
    span = window + max_lag + 1
    frames = len(audio) // 160
    starts = np.clip(np.arange(frames) * 160 + 80 - (window + 100) // 2, 0, len(audio) - span)
    x = torch.from_numpy(audio[starts[:, None] + np.arange(span)]).to(device).float()
    energy = (x[:, :window] ** 2).sum(1).cpu().numpy()
    difference = torch.stack(
        [((x[:, :window] - x[:, lag : lag + window]) ** 2).sum(1) for lag in range(1, max_lag + 2)],
        1,
    )
    lags = torch.arange(1, max_lag + 2, device=device)
    running = difference.cumsum(1)
    dips = torch.where(
        running > 0, difference * lags / running.clamp(min=1e-30), torch.ones_like(difference)
    )
    dips = torch.cat([torch.ones(frames, 1, device=device), dips], 1).cpu().numpy()

    # The cheapest path through the candidates of all frames.
    pitches, origins = [], []
    for i in range(frames):
        octave, hz, cost = candidates(dips[i], min_lag, max_lag)
        if energy[i] < 1e-6 * window:
            octave, hz, cost = octave[:1], hz[:1], cost[:1]
        if i:
            switch = (last_hz[:, None] > 0) != (hz[None] > 0)
            change = np.where(switch, 0.4, 1.2 * np.abs(last_octave[:, None] - octave[None]))
            total = last_cost[:, None] + change
            origins.append(total.argmin(0))
            cost = cost + total.min(0)
        pitches.append(hz)
        last_octave, last_hz, last_cost = octave, hz, cost

    pitch = np.zeros(frames, np.float32)
    at = int(last_cost.argmin())
    for i in range(frames - 1, -1, -1):
        pitch[i] = pitches[i][at]
        if i:
            at = origins[i - 1][at]
    return pitch


def coarse_pitch(pitch):
    mel = 1127 * np.log(1 + pitch / 700)
    scaled = (mel - 77.754974) * 254 / (1064.408020 - 77.754974) + 1
    return np.rint(np.clip(scaled, 1, 255)).astype(np.int64)


def trim(audio):
    """Without the silence around the sentence. Empty when there is nothing to hear."""
    if np.abs(audio).max() < 0.01:
        return audio[:0]
    frames = len(audio) // FRAME
    level = np.sqrt((audio[: frames * FRAME].reshape(frames, FRAME) ** 2).mean(1))
    loud = np.flatnonzero(level > level.max() * 0.02)
    begin, end = max(0, loud[0] - 15), min(frames, loud[-1] + 16)
    end -= (end - begin) % 2
    return audio[begin * FRAME : end * FRAME]


def prepare(folder, speech_model, device, reporter):
    """A list with the audio, features and pitch of every sentence in `folder`."""
    hubert = HubertModel.from_pretrained(str(speech_model), local_files_only=True)
    hubert = hubert.float().to(device).eval()
    files = sorted(folder.glob("*.flac"))
    items = []
    voiced = []
    for done, path in enumerate(files, 1):
        audio, _ = sf.read(str(path), dtype="float32")
        audio = sosfilt(RUMBLE_FILTER, audio).astype(np.float32)
        peak = np.abs(audio).max()
        audio = trim(audio)
        if len(audio) < 60 * FRAME:
            continue
        audio = audio / peak * 0.675 + audio * 0.25
        speech = resample_poly(audio, 1, 3).astype(np.float32)
        frames = len(speech) // 160
        with torch.no_grad():
            source = torch.from_numpy(np.pad(speech, (0, 80)))[None].to(device)
            phone = hubert(source).last_hidden_state[0]
        assert phone.shape[0] >= frames // 2
        phone = phone[: frames // 2].repeat_interleave(2, 0).half().cpu()
        pitch = detect_pitch(speech, device)
        voiced.append(pitch[pitch > 0])
        items.append(
            {
                "wav": torch.from_numpy(audio),
                "phone": phone,
                "f0": torch.from_numpy(pitch),
                "pitch": torch.from_numpy(coarse_pitch(pitch)),
            }
        )
        reporter.progress(done / len(files))
    voiced = np.concatenate(voiced) if voiced else np.zeros(0)
    if not len(voiced):
        raise TrainingError("no_speech")
    minutes = sum(len(item["wav"]) for item in items) / RATE / 60
    print(f"{len(items)} sentences, {minutes:.1f} min, median pitch {np.median(voiced):.0f} Hz")
    return items
