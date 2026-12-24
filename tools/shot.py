"""Record a few seconds of the console while opening the Create menu; save the last frame.
usage: shot.py <out.png> [open]"""
import ftplib, socket, subprocess, sys, time, io, os
IP = "192.168.0.12"
def cmd(c):
    s = socket.create_connection((IP, 9788), 5); s.settimeout(25); s.sendall((c + "\n").encode())
    r = s.recv(2000).decode().strip(); s.close(); return r
r = cmd("START high /data/evo/recordings" + (" quiet" if "quiet" in sys.argv[2:] else "")); print(r)
if not r.startswith("OK rec_"): sys.exit("not started")
name = r.split()[1] + ".ts"
if "open" in sys.argv[2:]:
    subprocess.run([sys.executable, "tools/send.py", "build/open_uri.elf"], check=True)
time.sleep(float(os.environ.get("SHOT_SECS", "4")))
r = cmd("STOP"); print(r)
f = ftplib.FTP(); f.connect(IP, 2121, 10); f.login()
f.cwd("/data/evo/recordings")
with open("re/shot.ts", "wb") as o: f.retrbinary("RETR " + name, o.write)
for n in (name, name[:-3] + ".info"):  # our own test clip only
    try: f.sendcmd("DELE " + n)          # ftpsrv answers 226, which f.delete() rejects
    except ftplib.all_errors as e: print(e)
subprocess.run(["ffmpeg", "-v", "error", "-y", "-sseof", "-1", "-i", "re/shot.ts", "-frames:v", "1", "-vf", "scale=1600:-1", sys.argv[1]])
print(name, os.path.getsize("re/shot.ts"))
