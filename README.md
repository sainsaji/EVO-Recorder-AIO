# EVO Recorder AIO

Part of the EVO Player family. Records anything on a jailbroken PS5 (home screen and games) without a capture
card. Firmware 13.60. GPL-3.0-or-later (contains parts of elfldr).

- `src/rec_helper.c` recorder payload (commands on 127.0.0.1:9787)
- `src/shellui_agent.c` runs in SceShellUI, hooks the Create menu
- `src/recrelay.c` LAN port 9788 to 9787
- `src/trace_agent.c`, `src/inject.c` research tools
- `tools/build.sh` builds everything into `build/`
- `docs/findings.md` every test and its result

## Settings

Create menu > sliders button > **EVO Recorder AIO**: recording quality (High, Standard, Low),
where to save (console or USB drive) and an automatic stop. The PS5's own settings above it are
unchanged.

## Testing without a controller

`tools/pad.py right right cross` presses buttons in the PS5's menus (not in games);
`tools/shot.py out.png quiet` takes a picture of the screen.
