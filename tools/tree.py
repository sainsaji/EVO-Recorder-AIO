"""UIManager calls after the last topPress in a trace. usage: tree.py <log> [width]"""
import re, sys
L = open(sys.argv[1], encoding="utf-8", errors="replace").read().splitlines()
i = max(k for k, l in enumerate(L) if '"topPress"' in l)
for l in L[i:]:
    if " UI  " in l:
        x = l.split("UIManager.", 1)[1]
        print(re.sub(r'"(sceneFontScalingStatus|focusCustomSettings)": \{[^}]*\},? ?', "", x)[:int((sys.argv[2:] or [330])[0])])
