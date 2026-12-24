"""One Create-menu test: set rules, open the menu, picture it, close it, remove the rules.
Checks the menu's real state in the trace (the deeplink is a toggle).
usage: menu_test.py <rules file|-> <out.png>"""
import ftplib, io, re, subprocess, sys, time
def ftp():
    f = ftplib.FTP(); f.connect("192.168.0.12", 2121, 10); f.login(); return f
def trace():
    b = io.BytesIO(); f = ftp(); f.retrbinary("RETR /user/temp/rec_trace.log", b.write); f.close()
    return b.getvalue().decode("utf-8", "replace").splitlines()
def is_open(L):
    br = [re.search(r"C>J\*? (\w+)", l).group(1) for l in L if "C>J" in l and "pscapturemenu:main?" in l][-1]
    st = [l for l in L if f"C>J {br} " in l and "appStateDidChange" in l]
    return '"active"' in st[-1]
def toggle(): subprocess.run([sys.executable, "tools/send.py", "build/open_uri.elf"], check=True); time.sleep(2)
def want(o):
    for _ in range(3):
        if is_open(trace()) == o: return
        toggle()
    sys.exit("menu state not reached")
want(False)
if sys.argv[1] != "-": subprocess.run([sys.executable, "tools/rules.py", sys.argv[1]], check=True)
try:
    n = len(trace()); want(True)
    subprocess.run([sys.executable, "tools/shot.py", sys.argv[2]], check=True)
    L = trace(); print("open while pictured:", is_open(L)); print("rewrites:", sum("* " in l[:40] for l in L[n:]))
    want(False)
finally:
    if sys.argv[1] != "-": subprocess.run([sys.executable, "tools/rules.py", "-"])
