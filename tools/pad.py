"""Press buttons in the PS5's menus. usage: pad.py down down cross wait500 circle
Words: up down left right cross circle square triangle options l1 r1 l2 r2 wait<ms>"""
import ftplib, io, sys, time
OK = "up down left right cross circle square triangle options l1 r1 l2 r2".split()
for w in sys.argv[1:]:
    if w not in OK and not (w.startswith("wait") and w[4:].isdigit()): sys.exit(f"unknown word {w}")
f = ftplib.FTP(); f.connect("192.168.0.12", 2121, 10); f.login(); f.cwd("/user/temp")
f.storbinary("STOR evo_pad.new", io.BytesIO((" ".join(sys.argv[1:]) + "\n").encode()))
f.rename("evo_pad.new", "evo_pad"); f.quit()       # rename: the agent never sees half a file
time.sleep(0.6 + sum(int(w[4:]) / 1000 if w.startswith("wait") else 0.3 for w in sys.argv[1:]))
