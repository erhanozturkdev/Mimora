"""Checks recordings and cuts them at the pauses into 48 kHz mono sentences."""

import math
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy.signal import butter, resample_poly, sosfilt

from report import TrainingError

RATE = 48000
FRAME = 480  # 10 ms
MIN_MINUTES = 3.0  # of speech; less than this is not worth the wait

# Outside of these the user is told, but the training goes on.
MIN_CONTRAST_DB = 30.0  # between the speech and the room
MIN_SPEECH_DB = -45.0
MAX_CLIPPED_PERCENT = 0.1

RUMBLE_FILTER = butter(5, 48, "high", fs=RATE, output="sos")


def decibels(value):
    return 20 * math.log10(max(value, 1e-9))


def read(path):
    """The louder channel at 48 kHz, and how much of it is clipped in percent."""
    try:
        audio, rate = sf.read(path, dtype="float32", always_2d=True)
    except (sf.SoundFileError, OSError) as error:
        raise TrainingError("unreadable", Path(path).name) from error
    if not len(audio):
        return np.zeros(1, np.float32), 0.0
    audio = audio[:, np.sqrt((audio**2).mean(0)).argmax()]
    clipped = (np.abs(audio) >= 0.999).mean() * 100
    if rate != RATE:
        divisor = math.gcd(rate, RATE)
        audio = resample_poly(audio, RATE // divisor, rate // divisor).astype(np.float32)
    return audio, float(clipped)


def find_speech(level, low, high):
    """Ranges of frames with speech, apart by pauses of at least 0.4 s."""
    loud = np.flatnonzero(level > max(low * 3, high * 0.03))
    if not len(loud):
        return []
    cuts = np.flatnonzero(np.diff(loud) > 40)
    return list(zip(np.r_[loud[0], loud[cuts + 1]], np.r_[loud[cuts], loud[-1]]))


def split(path, folder, first):
    """Writes the sentences of one recording. Returns their number and what was measured."""
    audio, clipped = read(path)
    filtered = sosfilt(RUMBLE_FILTER, audio)
    frames = len(filtered) // FRAME
    count = speech = 0
    low = high = 1e-9
    if frames:
        blocks = filtered[: frames * FRAME].reshape(frames, FRAME)
        level = np.sqrt((blocks**2).mean(1)) + 1e-9
        low, high = np.percentile(level, 5), np.percentile(level, 90)

        def write(begin, end):
            name = f"part_{first + count:05d}.flac"
            sf.write(str(folder / name), audio[begin * FRAME : end * FRAME], RATE)

        for begin, end in find_speech(level, low, high):
            while end - begin > 1200:  # over 12 s: cut at the quietest place in between
                window = np.convolve(level[begin + 400 : begin + 1100], np.ones(9) / 9, "same")
                middle = begin + 400 + int(window.argmin())
                write(begin, middle)
                count += 1
                speech += middle - begin
                begin = middle
            if end - begin < 60:
                continue
            write(max(0, begin - 15), end + 16)
            count += 1
            speech += end - begin

    contrast = decibels(high / low)
    warnings = []
    if count and contrast < MIN_CONTRAST_DB:
        warnings.append("noisy")
    if count and decibels(high) < MIN_SPEECH_DB:
        warnings.append("quiet")
    if clipped > MAX_CLIPPED_PERCENT:
        warnings.append("clipped")
    if not count:
        warnings.append("no_speech")
    return count, {
        "file": Path(path).name,
        "speech_minutes": round(float(speech) / 6000, 3),
        "speech_db": round(decibels(high), 1),
        "room_db": round(decibels(low), 1),
        "contrast_db": round(contrast, 1),
        "clipped_percent": round(clipped, 3),
        "warnings": warnings,
    }


def check(paths, folder, reporter):
    folder.mkdir(parents=True)
    parts = 0
    minutes = 0.0
    for done, path in enumerate(paths, 1):
        count, quality = split(path, folder, parts)
        parts += count
        minutes += quality["speech_minutes"]
        reporter.send("recording", **quality)
        reporter.progress(done / len(paths))
    if minutes < MIN_MINUTES:
        raise TrainingError("too_short", f"{minutes:.1f}")
    return minutes
