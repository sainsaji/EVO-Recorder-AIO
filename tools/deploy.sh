#!/bin/bash
# Replace the running recorder with build/rec_helper.elf (it injects its agent) and show the result.
cd "$(dirname "$0")/.."
st=$(python tools/rec.py STATUS); [[ "$st" == IDLE* ]] || { echo "recorder: $st - not replaced"; exit 1; }
python tools/rec.py QUIT; sleep 1.5; python tools/send.py build/rec_helper.elf; sleep 8
curl -s ftp://192.168.0.12:2121/user/temp/evo_agent.log | tail -7
