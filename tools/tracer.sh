#!/bin/bash
# Fresh ShellUI (it restarts by itself), then the trace agent. Ends when both are ready.
cd "$(dirname "$0")/.."; H=ftp://192.168.0.12:2121/user/temp
n=$(curl -s $H/evo_agent.log | grep -c 'repeater: ready')
python tools/send.py build/restart_shellui.elf
for i in $(seq 20); do sleep 1.5; m=$(curl -s $H/evo_agent.log | grep -c 'repeater: ready'); [ "$m" != "$n" ] && [ "$m" != 0 ] && break; done
curl -s $H/evo_agent.log | tail -2
python tools/send.py build/inject_trace.elf; sleep 2.5; curl -s $H/rec_trace_agent.log | tail -1
