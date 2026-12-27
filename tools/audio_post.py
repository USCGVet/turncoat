#!/usr/bin/env python3
"""Turncoat local audio post-processing helper (FFmpeg + stdlib only).

Usage examples:
  python tools/audio_post.py in.wav out.wav --mono --rate 48000 --trim --norm -1.0
  python tools/audio_post.py voice.wav radio.wav --mono --rate 24000 --radio --norm -3.0
  python tools/audio_post.py bed.wav loop.wav --rate 44100 --loop-xfade 1.5 --norm -6.0
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path


def run_ffmpeg(args: list[str]) -> None:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        sys.exit("ERROR: ffmpeg not found on PATH")
    cmd = [ffmpeg, "-y", "-hide_banner", "-loglevel", "error", *args]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        sys.exit(f"ffmpeg failed ({res.returncode}):\n{res.stderr.strip()}")


def main() -> None:
    p = argparse.ArgumentParser(description="Clean, normalize, loop, or radio-filter WAV assets.")
    p.add_argument("input", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--rate", type=int, default=48000, help="Output sample rate (Hz)")
    p.add_argument("--mono", action="store_true", help="Downmix to mono (recommended for 3D spatial SFX)")
    p.add_argument("--trim", action="store_true", help="Trim leading/trailing silence")
    p.add_argument("--trim-db", type=float, default=-45.0, help="Silence threshold in dB for --trim")
    p.add_argument("--fade-in", type=float, default=0.0, help="Fade-in seconds")
    p.add_argument("--fade-out", type=float, default=0.0, help="Fade-out seconds")
    p.add_argument("--radio", action="store_true", help="Apply tactical radio bandpass + light compression/grit")
    p.add_argument("--norm", type=float, default=None, help="Normalize peak to target dBFS (e.g. -1.0)")
    p.add_argument("--loop-xfade", type=float, default=0.0, help="Crossfade tail into head (seconds) for seamless loops")
    a = p.parse_args()

    a.output.parent.mkdir(parents=True, exist_ok=True)
    filters: list[str] = []

    if a.trim:
        thr = f"{a.trim_db}dB"
        # Trim front, reverse, trim back, reverse
        filters.append(
            f"silenceremove=start_periods=1:start_duration=0.01:start_threshold={thr},"
            f"areverse,silenceremove=start_periods=1:start_duration=0.02:start_threshold={thr},areverse"
        )

    if a.radio:
        # Tactical comms bandpass (380-3200 Hz) + gentle saturation + compression
        filters.append(
            "highpass=f=380,lowpass=f=3200,"
            "acompressor=threshold=-20dB:ratio=4:attack=5:release=60:makeup=4,"
            "asoftclip=type=tanh:param=1.5"
        )

    if a.norm is not None:
        filters.append(f"loudnorm=I=-16:TP={a.norm}:LRA=11")

    if a.fade_in > 0:
        filters.append(f"afade=t=in:st=0:d={a.fade_in:.4f}")
    if a.fade_out > 0:
        # Requires reverse trick to avoid needing duration probe
        filters.append(f"areverse,afade=t=in:st=0:d={a.fade_out:.4f},areverse")

    if a.loop_xfade > 0:
        # Probe duration first using ffprobe
        ffprobe = shutil.which("ffprobe")
        if not ffprobe:
            sys.exit("ERROR: ffprobe not found on PATH")
        dur_out = subprocess.check_output(
            [ffprobe, "-v", "error", "-show_entries", "format=duration",
             "-of", "default=noprint_wrappers=1:nokey=1", str(a.input)],
            text=True,
        ).strip()
        dur = float(dur_out)
        xf = min(a.loop_xfade, dur * 0.4)
        split_at = dur - xf
        base = ",".join(filters) + "," if filters else ""
        fc = (
            f"[0:a]{base}asplit=2[a][b];"
            f"[a]atrim=0:{split_at:.4f},asetpts=PTS-STARTPTS[main];"
            f"[b]atrim={split_at:.4f}:{dur:.4f},asetpts=PTS-STARTPTS[tail];"
            f"[tail][main]acrossfade=d={xf:.4f}:c1=tri:c2=tri[out]"
        )
        args = ["-i", str(a.input), "-filter_complex", fc, "-map", "[out]", "-ar", str(a.rate)]
    else:
        args = ["-i", str(a.input)]
        if filters:
            args += ["-af", ",".join(filters)]
        args += ["-ar", str(a.rate)]

    if a.mono:
        args += ["-ac", "1"]
    args += ["-c:a", "pcm_s16le", str(a.output)]
    run_ffmpeg(args)
    print(f"Wrote {a.output}")


if __name__ == "__main__":
    main()
