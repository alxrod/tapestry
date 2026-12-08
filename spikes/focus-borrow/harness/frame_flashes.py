#!/usr/bin/env python3
"""Counts frames in which a still region of a recording differs from its resting state.

usage: frame_flashes.py VIDEO X Y W H [THRESHOLD]

The region is a part of the user's window that should not change while the user is idle (a
textarea holding a selection, say). Each frame's mean absolute difference from the region's most
common state is computed; frames above THRESHOLD (default 3.0, on 0-255 channels) count as
changed, and consecutive changed frames as one flash. Prints JSON.
"""
import collections
import json
import subprocess
import sys

import numpy as np


def main():
    video, x, y, w, h = sys.argv[1], *map(int, sys.argv[2:6])
    threshold = float(sys.argv[6]) if len(sys.argv) > 6 else 3.0
    probe = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=r_frame_rate",
                            "-of", "csv=p=0", video], capture_output=True, text=True, check=True).stdout.strip()
    num, den = probe.split("/")
    fps = float(num) / float(den)
    sw, sh = w // 2, h // 2
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", video, "-vf", f"crop={w}:{h}:{x}:{y},scale={sw}:{sh}",
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    frames = np.frombuffer(raw, np.uint8).reshape(-1, sh, sw, 3).astype(np.int16)
    # The resting state: the most common frame, by a coarse hash.
    keys = [hash(f[::8, ::8].tobytes()) for f in frames]
    rest = frames[keys.index(collections.Counter(keys).most_common(1)[0][0])]
    diffs = np.abs(frames - rest).mean(axis=(1, 2, 3))
    changed = diffs > threshold
    flashes, start = [], None
    for i, c in enumerate(list(changed) + [False]):
        if c and start is None:
            start = i
        elif not c and start is not None:
            flashes.append({"at_s": round(start / fps, 3), "frames": i - start, "peak": round(float(diffs[start:i].max()), 1)})
            start = None
    print(json.dumps({"video": video, "fps": round(fps, 2), "frames": len(frames), "changed_frames": int(changed.sum()),
                      "flashes": len(flashes), "flash_list": flashes[:200]}))


if __name__ == "__main__":
    main()
