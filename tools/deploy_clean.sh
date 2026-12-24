#!/bin/bash
# Like deploy.sh, but into a restarted ShellUI: only one agent in the process.
cd "$(dirname "$0")/.."; H=ftp://192.168.0.12:2121
st=$(python tools/rec.py STATUS); [[ "$st" == IDLE* ]] || { echo "recorder: $st - not replaced"; exit 1; }
v=$(sed -n 's/^#define AGENT_VERSION \([0-9]*\).*/\1/p' src/shellui_agent.c)
n=$(curl -s $H/user/temp/evo_agent.log | grep -c "agent v$v ready")
python tools/rec.py QUIT; sleep 1
python tools/send.py build/restart_shellui.elf; sleep 3
python tools/send.py build/rec_helper.elf
for i in $(seq 24); do sleep 1.5; m=$(curl -s -m 4 $H/user/temp/evo_agent.log | grep -c "agent v$v ready"); [ "$m" -gt "$n" ] && break; done
curl -s $H/user/temp/evo_agent.log | grep -E 'NOT|GetData|section:|ready|failed' | tail -5
