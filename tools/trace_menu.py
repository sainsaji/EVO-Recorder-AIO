"""Show only the capture menu's traffic from rec_trace.log. usage: trace_menu.py <log> [width]"""
import re, sys
w = int(sys.argv[2]) if len(sys.argv) > 2 else 400
L = [l.rstrip("\n").split(" ", 5) for l in open(sys.argv[1], encoding="utf-8", errors="replace")]
rows = []
for l in open(sys.argv[1], encoding="utf-8", errors="replace"):
    m = re.match(r"(\S+) t(\w+) (J>C|J=C|C>J|CB ) (\w+) (\S+) ?(.*)", l)
    if m: rows.append(m.groups())
menu = {r[3] for r in rows if r[4].startswith("VshNMCaptureMenu") and r[2] in ("J>C", "J=C")}
ids, jt = {}, {}
for t, th, k, s, what, a in rows:
    if s in menu and k == "J>C":
        for x in re.findall(r"\b(\d+)\b", a)[-2:]: ids[x] = what
for t, th, k, s, what, a in rows:
    if k == "CB " and what[1:] in ids: jt[s] = jt.get(s, 0) + 1
best = {max(jt, key=jt.get)} if jt else set()
print("menu registry", menu, "bridge", best)
for t, th, k, s, what, a in rows:
    if s in menu or s in best:
        n = f"{what} ({ids.get(what[1:], '?')})" if k == "CB " else what
        print(t[-7:], k, n, a[:w])
