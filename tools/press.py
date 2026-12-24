"""Press a Create-menu button without a pad (needs the trace agent) and show what follows.
usage: press.py <testID part> [event, default topClick]"""
import ftplib, io, json, re, subprocess, sys, time
HOST = "192.168.0.12"
def ftp():
    f = ftplib.FTP(); f.connect(HOST, 2121, 10); f.login(); return f
def trace():
    b = io.BytesIO(); f = ftp()
    try: f.retrbinary("RETR /user/temp/rec_trace.log", b.write)
    except ftplib.error_perm: pass      # no event yet
    f.close()
    return b.getvalue().decode("utf-8", "replace").splitlines()
def toggle(): subprocess.run([sys.executable, "tools/send.py", "build/open_uri.elf"], check=True); time.sleep(2)
def tag(L, want):
    for l in reversed(L):
        m = re.search(r'UIManager\S* \[ (\d+), "RCT\w+", \d+, \{.*"testID": "([^"]*)"', l)
        if m and want in m.group(2): return int(m.group(1)), m.group(2)
want, ev = sys.argv[1], (sys.argv[2:] or ["topClick"])[0]
def opened(L):
    st = [l for l in L if ("pscapturemenu:main?" in l or "appStateDidChange" in l) and "C>J" in l]
    br = [l.split()[3] for l in st if "pscapturemenu:main?" in l]
    return bool(br) and '"active"' in [l for l in st if l.split()[3] == br[-1] and "appStateDidChange" in l][-1]
for _ in range(3):
    L = trace()
    if opened(L) and tag(L, want): break
    toggle()
else: sys.exit("menu or button not found")
t = tag(L, want); print("button", t)
extra = json.loads(sys.argv[3]) if len(sys.argv) > 3 else {}
call = f'RCTEventEmitter\treceiveEvent\t[{t[0]},"{ev}",{json.dumps({"target": t[0], **extra})}]\n'
f = ftp(); f.cwd("/user/temp"); print(f.storbinary("STOR rec_call", io.BytesIO(call.encode()))); f.close()
time.sleep(2.5)
for l in trace()[len(L):]: print(l[11:420])
