#!/bin/bash
# Build all payloads into build/. Run from anywhere; uses Docker (vimod-ps5sdk:0.42).
set -euo pipefail
cd "$(dirname "$0")/.."
if [ ! -d /opt/ps5-payload-sdk ]; then
    root="$(pwd -W 2>/dev/null || pwd)"
    MSYS_NO_PATHCONV=1 exec docker run --rm -v "${root}:/w" -w /w vimod-ps5sdk:0.42 bash tools/build.sh
fi
CC=/opt/ps5-payload-sdk/bin/prospero-clang
F="-O2 -Wall -Werror -Wno-unused-function -Isrc"
mkdir -p build/gen_t build/gen_s
to_h() { # <elf> <header> <symbol>
    { echo "#include <stddef.h>"; echo "static const unsigned char $3[] = {"
      od -An -v -tu1 "$1" | sed -E 's/ +([0-9]+)/\1,/g'
      echo "};"; echo "static const size_t $3_len = sizeof $3;"; } > "$2"
}
LDR="src/elfldr/elfldr.c src/elfldr/pt.c"
( $CC $F -o build/shellui_agent.elf src/shellui_agent.c src/hde64/hde64.c -lpthread
  to_h build/shellui_agent.elf build/gen_s/shellui_agent_elf.h shellui_agent_elf
  $CC $F -Ibuild/gen_s -o build/rec_helper.elf src/rec_helper.c $LDR -lpthread ) & p1=$!
( $CC $F -o build/trace_agent.elf src/trace_agent.c src/hde64/hde64.c -lpthread
  to_h build/trace_agent.elf build/gen_t/agent_elf.h agent_elf
  $CC $F -Ibuild/gen_t -o build/inject_trace.elf src/inject.c $LDR -lpthread ) & p2=$!
( $CC $F -o build/recrelay.elf src/recrelay.c
  $CC $F -o build/restart_shellui.elf src/restart_shellui.c
  $CC $F -o build/disk_test.elf src/disk_test.c
  $CC $F -o build/open_uri.elf src/open_uri.c -lSceSystemService -lSceUserService ) & p3=$!
wait $p1; wait $p2; wait $p3
ls -l build/*.elf
