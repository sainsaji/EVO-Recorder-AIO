"""Picture the Create menu as the agent leaves it, checking its state in the agent's log.
usage: menu_shot.py <strip.png> [idle]   recording while open (default), or opened before recording
The strip has 2 frames a second, top to bottom."""
import ftplib, io, subprocess, sys, time
def state():
    b = io.BytesIO(); f = ftplib.FTP(); f.connect("192.168.0.12", 2121, 10); f.login()
    f.retrbinary("RETR /user/temp/evo_agent.log", b.write); f.close()
    L = [l for l in b.getvalue().decode("utf-8", "replace").splitlines() if "] menu opened" in l or "] menu closed" in l]
    return bool(L) and "opened" in L[-1]
def toggle(): subprocess.run([sys.executable, "tools/send.py", "build/open_uri.elf"], check=True); time.sleep(1.5)
def want(o):
    for _ in range(3):
        if state() == o: return
        toggle()
    sys.exit("menu state not reached")
if "sync" in sys.argv: toggle()          # after a new agent: its log knows nothing yet
want(False)
if "idle" in sys.argv: want(True)
subprocess.run([sys.executable, "tools/shot.py", "re/last.png"] + ([] if "idle" in sys.argv else ["open"]), check=True)
print("open:", state()); want(False)
subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", "re/shot.ts", "-vf",
    "fps=2,crop=iw:ih*0.14:0:ih*0.8,scale=1200:-1,tile=1x16", "-frames:v", "1", sys.argv[1]])
