# EVO Recorder AIO

**A screen recorder for jailbroken PS5, built into the console's own Create menu.** It records what the PS5 sends to the TV, without a capture card. Part of the [EVO Player](https://github.com/sainsaji/EVO-PLAYER-PS5) family.

Firmware **13.00** and **13.60**. **[Download](https://github.com/sainsaji/EVO-Recorder-AIO/releases)** (beta)

![The Create menu with Start New Recording selected, labelled EVO Recorder AIO](docs/images/start.png)

![The Create menu while recording: Stop Recording, EVO Recorder AIO, 1440p 60 fps](docs/images/stop.png)

<sub>All pictures were captured on a PS5 with the recorder itself.</sub>

## Features

- **Start and stop from the Create menu**, also on the home screen, where the PS5 normally greys the button out.
- **Records at your HDMI output resolution**, up to 2160p, at 60 fps: H.264 video with AAC stereo sound in a `.ts` file.
- **Settings in the PS5's own menu**, below Sony's, which stay as they are.
- **Saves to the console or a USB drive.** If the drive is missing, it saves to the console.

## Settings

Open the Create menu, select the sliders button and go down to **EVO Recorder AIO**.

<table>
  <tr>
    <td valign="top"><img src="docs/images/settings.png" width="380" alt="The settings popup with the EVO Recorder AIO section below the PS5's own settings"></td>
    <td valign="top"><img src="docs/images/quality.png" width="400" alt="The Recording Quality choices with their sizes per hour: Maximum, High, Standard and Low"></td>
  </tr>
</table>

| Setting | Choices |
|---|---|
| Recording Quality | Maximum, High, Standard, Low (see below) |
| Save Recordings To | Console (`/data/evo/recordings`) or USB drive (`evo_recordings`) |
| Stop Automatically | Off, or after 5, 15, 30 or 60 minutes |

Bitrate and the most an hour can take, sound included. Real recordings take less: GTA VI at 1440p took about 25 GB an hour at Maximum and 8 GB at High.

| Output | Maximum | High (default) | Standard | Low |
|---|---|---|---|---|
| 2160p | 80 Mbps, 38 GB | 50 Mbps, 24 GB | 25 Mbps, 12 GB | 12.5 Mbps, 6 GB |
| 1440p | 100 Mbps, 47 GB | 30 Mbps, 14 GB | 15 Mbps, 7 GB | 7.5 Mbps, 4 GB |
| 1080p | 60 Mbps, 28 GB | 20 Mbps, 10 GB | 10 Mbps, 5 GB | 5 Mbps, 3 GB |

The menu shows these sizes next to each choice, and the notification at the end of a recording tells its real size.

## Install

You need a PS5 on firmware **13.00** or **13.60**, jailbroken, with an ELF loader running (port 9021). EVO Player is not required.

1. Download `EVO-Recorder-AIO-<version>.elf` from the [releases page](https://github.com/sainsaji/EVO-Recorder-AIO/releases).
2. Send it to the console with any payload sender, or from a computer on the same network: `nc -q0 <console IP> 9021 < EVO-Recorder-AIO-<version>.elf`
3. Wait about 30 seconds, then open the Create menu. The Start button shows "EVO Recorder AIO" when you select it.

Recordings are in `/data/evo/recordings`; copy them off with FTP, or watch them in EVO Player. They play in VLC.

Send it again after every restart of the console. Opening EVO Player after a restart can load the older recorder built into it; send this one again afterwards.

**Updating:** restart the console and jailbreak it again before you send a newer version.

## Known limits

- Games can block recording in some scenes; the button stays grey there.
- Tested at 1440p output: starting and stopping from the menu, on the home screen and inside a game. Maximum and High recorded gameplay there without missing frames. 2160p and 1080p output are untested.
- The recorder hooks the PS5's menu process. If that process crashes it normally restarts by itself, but it can show a system error screen that needs a button press.

## Build from source

Needs Docker with a local image called `vimod-ps5sdk:0.42` that has the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) 0.42 in `/opt/ps5-payload-sdk`. The image is not published.

```bash
bash tools/build.sh
```

| Path | What it is |
|---|---|
| `src/rec_helper.c` | The recorder (commands on 127.0.0.1:9787) |
| `src/shellui_agent.c`, `src/menu_settings.c`, `src/menu_pad.c` | The part that runs in the PS5's menu process |
| `src/recrelay.c` | Optional, for testing: opens the recorder to your network on port 9788, without a password |
| `src/trace_agent.c`, `src/inject.c` | Research tools |
| `docs/findings.md` | Every test and its result |

To test without a controller, `python tools/pad.py right right cross` presses buttons in the PS5's menus (not in games), and `python tools/shot.py out.png quiet` takes a picture of the screen. Both need FTP on the console, and `shot.py` also needs `recrelay`; the console's IP is written in the scripts.

To check recordings (needs FFmpeg on the computer): `python tools/check_clip.py recording.ts` looks for missing frames and freezes in a file you copied off. `python tools/clip_test.py max /data/evo/recordings 15` records a 15 second test clip, checks it and deletes it from the console; it needs FTP and `recrelay` too.

## Support

EVO Recorder AIO is free and open source. If it is useful to you, you can support its development:

<a href="https://ko-fi.com/sainsaji"><img src="https://img.shields.io/badge/Ko--fi-Support-FF5E5B?style=for-the-badge&logo=kofi&logoColor=white" alt="Support on Ko-fi"></a>
<a href="https://paypal.me/sainsaji99"><img src="https://img.shields.io/badge/PayPal-Donate-00457C?style=for-the-badge&logo=paypal&logoColor=white" alt="Donate with PayPal"></a>

## Credits & License

Licensed under **GPL-3.0-or-later** (see [LICENSE](LICENSE)).

- [ps5-payload-dev](https://github.com/ps5-payload-dev) (John Törnblom): SDK and elfldr
- [BVRE-PS5](https://github.com/Diner0l/BVRE-PS5) by Diner0l: the capture call sequence and options were learned from it
- [PlayBridge](https://github.com/ramalhoboss/PlayBridge) by ramalhoboss: the project BVRE-PS5's capture payload is based on
- etaHEN: the approach for hooking the menu process
- HDE64 by Vyacheslav Patkov: instruction length decoder

*EVO Recorder AIO is independent homebrew software and is not affiliated with, endorsed by, or associated with Sony Interactive Entertainment. All PlayStation trademarks belong to their respective owners.*
