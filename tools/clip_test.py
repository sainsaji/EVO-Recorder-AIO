"""Record a quiet test clip, check it, delete it from the console.
usage: clip_test.py <max|high|standard|low> <dir on the console> [seconds] [pad.py words...]"""
import ftplib, os, socket, subprocess, sys, time
IP = "192.168.0.12"
def cmd(c):
    s = socket.create_connection((IP, 9788), 5); s.settimeout(25); s.sendall((c + "\n").encode())
    r = s.recv(2000).decode().strip(); s.close(); return r
q, d = sys.argv[1:3]
secs = float(sys.argv[3]) if len(sys.argv) > 3 else 15
r = cmd(f"START {q} {d} quiet"); print(r)
if not r.startswith("OK rec_"): sys.exit("not started")
name = r.split()[1]; end = time.time() + secs
while time.time() < end:
    if sys.argv[4:]: subprocess.run([sys.executable, "tools/pad.py", *sys.argv[4:]], stdout=subprocess.DEVNULL)
    time.sleep(min(1, max(0, end - time.time())))
t = time.time(); r = cmd("STOP"); print(r, f"(stop took {time.time() - t:.1f} s)")
if not r.startswith("OK"): sys.exit("not stopped: clip kept, " + name)
f = ftplib.FTP(); f.connect(IP, 2121, 20); f.login(); f.cwd(d)
out = f"re/{name}.ts"
with open(out, "wb") as o: f.retrbinary("RETR " + name + ".ts", o.write)
for n in (name + ".ts", name + ".info"):   # our own test clip only
    try: f.sendcmd("DELE " + n)            # ftpsrv answers 226, which f.delete() rejects
    except ftplib.all_errors as e: print(e)
p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "packet=pts_time,size,flags",
                    "-of", "csv=p=0", out], capture_output=True, text=True).stdout.split()
keys = sorted(int(l.split(",")[1]) // 1024 for l in p if "K" in l.split(",")[2])
pk = sorted((float(a), int(b)) for a, b in (l.split(",")[:2] for l in p))
gaps = [b[0] - a[0] for a, b in zip(pk, pk[1:]) if b[0] - a[0] > 0.025]
dur = pk[-1][0] - pk[0][0]
per = {}
for t0, n in pk: per[int(t0 - pk[0][0])] = per.get(int(t0 - pk[0][0]), 0) + n * 8 / 1e6
print(f"{len(pk)} frames, {dur:.1f} s, {len(gaps)} gaps {['%.3f' % g for g in gaps[:5]]}, biggest frame {max(n for _, n in pk) // 1024} KB, "
      f"{sum(n < 1024 for _, n in pk)} nearly empty frames, biggest keyframes {keys[-5:]} KB")
size = os.path.getsize(out)
print(f"file {size / 1e6:.1f} MB = {size * 8 / dur / 1e6:.1f} Mbit/s average = {size / dur * 3600 / 1e9:.1f} GB/hour; Mbit/s by second:",
      " ".join(f"{v:.0f}" for v in per.values()))
e = subprocess.run(["ffmpeg", "-v", "error", "-i", out, "-f", "null", "-"], capture_output=True, text=True).stderr
print("decode:", e[:300] or "no errors")
