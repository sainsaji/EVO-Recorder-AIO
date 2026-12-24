"""Check a downloaded recording: missing frames, freezes, sizes. usage: check_clip.py <file.ts>
A freeze is the encoder repeating the old picture because the next keyframe is too big:
nearly empty frames while a keyframe is overdue (they come every 60 frames)."""
import os, subprocess, sys
f = sys.argv[1]
out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "packet=codec_type,pts_time,size,flags", "-of", "csv=p=0", f],
                     capture_output=True, text=True).stdout
v, a = [], []
for l in out.splitlines():
    c = l.split(",")
    if len(c) > 3 and c[1] != "N/A": (v if c[0] == "video" else a).append((float(c[1]), int(c[2]), "K" in c[3]))
v.sort(); a.sort(); t0 = v[0][0]; d = v[-1][0] - t0
print(f"{len(v)} of {round(d * 60000 / 1001) + 1} frames, {d:.1f} s, sound gaps {sum(y[0] - x[0] > .03 for x, y in zip(a, a[1:]))}")
g = [(round(x[0] - t0, 2), x[1] // 1024) for x, y in zip(v, v[1:]) if y[0] - x[0] > .025]
print(f"missing frames at {len(g)} places (second, KB of the frame before):", g[:8])
since, run, start, fr = 0, 0, 0, []
for t, n, k in v + [(v[-1][0], 9999, True)]:
    since = 0 if k else since + 1
    if n < 1024 and since >= 60:
        start = start if run else t; run += 1
    elif run:
        fr.append((round(start - t0, 2), run)); run = 0
print(f"freezes {len(fr)}, longest {max([r for _, r in fr], default=0) / 59.94:.2f} s (second, frames):", fr[:8])
K = sorted(n // 1024 for _, n, k in v if k)
print(f"keyframes {len(K)}: median {K[len(K) // 2]} KB, biggest {K[-3:]} KB (limit 1984 at Maximum)")
s = os.path.getsize(f)
print(f"{s / 1e6:.0f} MB, {s * 8 / d / 1e6:.1f} Mbit/s, {s / d * 3.6e-6:.1f} GB/hour")
