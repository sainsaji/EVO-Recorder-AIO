# EVO Recorder AIO: findings

Console: firmware 13.60. ShellUI never crashed; it was restarted once on purpose.
Screens below were checked in frames recorded from the HDMI output.

## 2026-12-24: what greys Create > Start New Recording

**Status: found and fixed in agent v8. Pressed on the home screen by the user:
started, second press stopped, 639 frames / 10.7 s saved.**

The menu's JS enables Start New Recording only when both are true:

1. its deeplink parameter says `"request":"game"` (home screen: `"system"`);
2. ShellUI's `GetRunningAppList` holds an app with `"isFocused": true`
   (home screen: `[]`, or the background app with `false`).

`title_id` does not matter. The prohibition and exclusion events must also say
enabled, which they already do on the home screen.

### Facts

- `CaptureMenuModule.OnUpdateProhibitionState` (AOT code, disassembled) sends
  `screenshotEnabled = !Screenshot`, `videoRecordingEnabled = !VideoClip`.
  `OnUpdateExclusionState` sends `videoRecordingEnabled = !VideoRecording`.
- On the home screen all three are 0, and the trace shows the JS receiving
  `videoRecordingEnabled: true` in both events. The button is still dim. So
  hooking these two to say "allowed" cannot help: they already do.
- The deeplink `pscapturemenu:main` (`src/open_uri.c`,
  `sceShellCoreUtilLaunchByUri`) opens the menu, and closes it when open. No
  pad needed for tests.
- `src/trace_agent.c` hooks the React Native bridge in `ReactNative.PUI.dll`
  (`NativeModuleRegistry.Invoke`, `ReactBridge.CallFunction`,
  `ReactBridge.InvokeCallback`): every call, reply and event is visible, and
  can be rewritten for the capture menu only.
- On opening, the menu asks both `GetRunningAppList` modules (reply `[]` on
  the home screen), `IsManualVideoRecording` (false), `captureStatus`,
  `shareStatus`, and gets a deeplink with `title_id: NPXS40087` (ShellUI) and
  `onUpdateRecordingState {activeFiles: 0, elapsedTime: 0, progress: idle}`.

### Tests (home screen; menu reopened for each)

| # | Rewritten for the menu | Record icon |
|---|---|---|
| 0 | nothing | dim |
| 1 | ShellUI `GetRunningAppList`: one focused BigApp (guessed fields) | dim |
| 2 | deeplink `title_id`: a game's | dim |
| 3 | 1 + 2 + the other `GetRunningAppList` (guessed fields) | dim |
| 4 | `activeFiles`: 1 | dim |
| 5 | 3 + 4 + the other recording-state fields | dim |
| 6 | `progress`: recording | dim |
| 7 | 5 + 6 | dim |

Limits of these tests: the app-list replies are guesses built from the string
table, never compared with a real one, so 1, 3, 5 and 7 do not rule the app
list out. The menu was open while our recorder was recording in tests 1 to 7
(needed for the picture); test 0 looked the same in that state.
Inputs not tested: app-launched events, and anything the menu read when it was
preloaded, before the trace started.

### Tests with real values (menu state checked in the trace each time)

The reference trace is EVO Player in the foreground, where the button is lit.

| # | Where | Rewritten | Record icon |
|---|---|---|---|
| 8 | EVO | nothing | lit |
| 9 | EVO | `request`: system | dim |
| 10 | home, EVO in background | nothing | dim |
| 11 | home, EVO in background | `request`: game | dim (2 runs) |
| 12 | same | 11 + `title_id`: EVO's | dim |
| 13 | same | 11 + EVO listed as focused | lit |
| 14 | same | 12 + 13 | lit |
| 15 | same | 11 + made-up `NPXS40087` entry, focused; other list empty | lit |
| 16 | same | nothing by rule; agent v8 | lit |

Tests 1 to 7 failed because `request` was never changed.
In the first run of 11 the last 1.5 s or so of the clip were black. It did not
happen again (second run, tests 12 to 16). Cause unknown.

### The fix (agent v8, `src/shellui_agent.c`)

Hooks `ReactBridge.CallFunction` and `ReactBridge.InvokeCallback`. When the
menu opens with `"request":"system"`, the PS5 mode flag is off and rec_helper
answers PING, it changes that to `game` and replaces the first app list sent to
the same bridge within 5 s with one focused home-screen entry. In apps, or
without the recorder, nothing is changed.

### Open

- "Save recent gameplay" lights up too. It is still Sony's and has nothing to
  save on the home screen; what it does there is untested.
- Scenes a game blocks (`VideoClip = 1`) are still left greyed.

## 2026-12-24: the menu says "Start New Recording" while recording

The second press arrived as `StartVideoRecording`: the menu did not know. It
goes by `progress` in `onUpdateRecordingState`, which is Sony's recorder's.

| # | Rewritten (on top of the home screen fix) | Menu |
|---|---|---|
| 17 | `IsManualVideoRecording`: true | Stop Recording, greyed |
| 18 | `progress`: recording | Stop Recording, enabled |
| 19 | both | Stop Recording, enabled |

Agent v9 changes `progress` from idle to recording while rec_helper records. A
menu that is already open switches too. A Stop press when nothing is recording
no longer sends TOGGLE, which would have started a recording.

| # | Agent v9, no rules | Menu |
|---|---|---|
| 20 | opened while recording | Stop Recording, enabled |
| 21 | opened while idle, recording then started | changes to Stop Recording |

A real press on Stop Recording worked (user, home screen): 589 frames, 9.8 s.

## 2026-12-24: resolution and EVO name in the menu

Labels reach C# as `{"id": "msgid_...", "prefix": ...}` through
`ReactTextShadowNode.SetTextObjectToTranslate`, and templates
(`"textValue": "%0%%1%"`, `"values"`) work there. The agent wraps the PS5's
label, so it stays in the system language. Labels are one line: text after a
line break is cut off. New elements or a logo would need the encrypted JS.

**v9 only worked with an app in the background.** With none, the PS5 sends
`onUpdateRecordingState` once per opening and the menu resets itself about
0.3 s later, back to Start. The agent now sends the state itself every second
(`CaptureMenuModule.EventDispatch`) while the menu is open and we record.

| # | Case, nothing running unless noted | Menu |
|---|---|---|
| 22 | `progress`: recording, sent once | back to the normal menu |
| 23 | 22 + `IsManualVideoRecording`: true | Stop, but not selected |
| 24 | repeated, `elapsedTime`: 0 | Stop, greyed |
| 25 | repeated, real `elapsedTime` | Stop, enabled |
| 26 | 25 after a ShellUI restart, opened while recording | Stop, enabled, with resolution |
| 27 | 25 after a ShellUI restart, opened before recording | switches to Stop, enabled |

- Replaced agents kept their repeater running and sent old values, which made
  the button flicker. A repeater now ends once a newer agent is in.
- `kernel_mprotect` failed once right after an injection; it is now retried.
- The detour can now move `mov reg,[rip+x]` and a `call` in last place.
- After killing SceShellUI it came back by itself and the recorder hooked it.

Open: the same inside a game; the Start label (needs the pad to select it);
other output modes than 1440p.

Project renamed to EVO Recorder AIO (agent v18); entries above use the earlier name.

## Settings popup (24 Dec 2026)

28. **Button presses without a pad**: `RCTEventEmitter.receiveEvent [tag,"topPress",{"target":tag}]`
    through `ReactInstance.InvokeFunction` (queues to the JS thread). `topClick` and `topSelect` do
    nothing. `tools/press.py <testID> topPress` (needs the trace agent).
29. **The sliders button opens a popup inside the menu**, not the Settings app: Screenshots (file
    type, 8K) and Video Clips (file type, mic audio, party audio). It is a native list
    (`RCTListViewPS` in `RCTPopupMenu`) of `RCTMenuListDropdown` / `RCTMenuListSwitch` rows, all JSON
    through `UIManager`. The list asks JS for rows by index (`topListItemUpdate`); JS creates each and
    attaches it with `manageChildren [list,[],[],[item],[index],[]]`.
30. **Bug**: a hook could silently go missing: the trampoline page's `kernel_mprotect` can fail once
    right after the injection, and was neither retried nor logged. Now both (seen with `Invoke`).
31. **Recorder settings** (`SETTINGS`, `SET quality|save|stop`): change, are kept in the config file,
    and wrong values are refused: pass. `SETTINGS` sees the USB drive and free space. Not tested yet:
    a recording at Low, to USB, with the drive missing, or ended by the time limit.
32. **Agent v19, our own section in the popup** (`src/menu_settings.c`): all hooks install in a fresh
    ShellUI. NOT seen on screen yet, and the dropdown's change event is still a guess (`SET_EVENTS`).
33. **System Software Error CE-108262-9** (NPXS40087) at 21:44:38. v19 was injected into a ShellUI
    that already held v18 and the tracer; it stopped after its first log line and never got ready.
    The error was logged about when that ShellUI was ended with `restart_shellui`, the seventh forced
    restart in half an hour. Likely the stacked injections, not proven. The error screen
    needs a pad press; `navigateToHome` does not close it.
    From now on: fewer forced restarts, and check for "ready" after each injection.
34. One more ShellUI restart (pid 335 to 342), no tracer: the error screen was gone, home screen
    back, v19 ready about 20 s later. While the error screen was up, Chiaki could not connect, though
    discovery said 200 and port 9295 was open. Chiaki after the restart: not checked yet.

## Pressing buttons without a controller, and the settings on screen

35. PUI (the menus' UI library) reads the pad with `Sce.PlayStation.Core.Input.GamePad.GetData(index)`, index 0. Agent v20 hooks it
    and adds our buttons to the real pad's (`src/menu_pad.c`, `tools/pad.py right right cross`).
    Two Rights moved the home screen cursor two places: pass. Menus only, not games.
36. `START ... quiet`: STATUS says QUIET, so a test picture no longer turns the menu to Stop: pass.
37. The section shows below Sony's rows, focus walks from Sony's rows into ours and back: pass.
38. The dropdown's event is `topOnChange {"value": index}` (guess in v19 was wrong, fixed in v21).
    Quality, Save To and Stop Automatically changed in the menu, shown, and saved by rec_helper: pass.
39. The Start button's label when selected: "Start New Recording · EVO Recorder AIO": pass.
40. Started with the menu's button at Low, to USB, 1 minute limit: ended by itself at 60.0 s, 3596
    frames, 1440p59.94 + AAC, decodes without errors: pass.
    Not tested: the drive missing (falls back to the console), the time-limit notification on screen,
    the settings section while in a game, `pad.py` together with a real pad or Chiaki.

41. User's recording rec_20261224_222329 (v21, High, 1440p output): started from the menu on the home
    screen, a game launched while recording, stopped from the menu inside the game. 27.7 s, 1660
    frames, no gaps, audio present, decodes without errors: pass. The menu showed Stop with the
    resolution inside the game. Black for part of the game's start; not known if the game or us.
    Still open: STARTING from the menu inside a game, and actual gameplay.

## Maximum quality, disk buffer, sizes (rec helper v10, agent v22)

42. Unbuffered `fwrite` (`setvbuf _IONBF`) writes single bytes on this libc: a 655 KB clip took over
    6 minutes to save after Stop. The writer thread now uses `write()`; Stop takes 0.1 s: pass.
43. Agent sent 3 s after a ShellUI started (rec_helper started right after `restart_shellui`): that
    ShellUI crashed and left error CE-108262-9 on the screen. rec_helper now always waits
    SHELLUI_SETTLE_US, also at its own start. Built and running; the case itself not repeated.
    The error screen can be closed with `pad.py cross`.
44. Maximum, 1440p (100 Mbit/s, peak 200, QP 6-16, largest frame 2031616), `tools/clip_test.py`: accepted by the encoder.
    Console 15.0 s and 20.0 s, USB 14.3 s: no gaps, no overruns, buffer at most 1 MB full, decodes: pass.
    Calm pictures only: 3 Mbit/s average on the error screen, 9 on GTA VI's start screens.
    **Not tested: busy gameplay (the game wants a real controller), 2160p, 1080p.**
45. `src/disk_test.c`, 400 MB in 1 MB pieces: console 155 MB/s, longest write 16 ms; USB 247 MB/s, 7 ms.
    Maximum needs 12.5 MB/s, and the buffer holds about 5 s of it.
46. Menu shows "Maximum (up to 47 GB/hour)" and so on, fits the row; Maximum chosen in the menu and saved: pass.
    Sizes are the bitrate plus about 3% for sound and TS headers: a ceiling, not an average.
47. **Starting from the menu inside a game** (GTA VI, "controller disconnected" screen), at Maximum, and
    stopping there: 13.0 s, 777 frames, decodes: pass. The settings section works in a game too.
    Notifications: "started, 1440p, up to 47 GB an hour", "saved 0:13, 14 MB" and the folder: pass.

48. User's recording rec_20261224_224748: Maximum, driving in GTA VI, started and stopped in the game,
    57.7 s, sound without gaps, decodes, buffer at most 3 MB full, no overruns. **Fail: 25 single frames
    missing** (3435 of 3460). Every keyframe over 1984 KB (= our largest-frame setting, 2031616 bytes)
    lost the frame after it, 25 of 25; none of the 33 smaller ones did. Average 129 Mbit/s for the video,
    peak second 263, 952 MB = 59 GB/hour, over the "up to 47" in the menu.
    Cause: max QP 16 does not let the encoder shrink frames to fit.
49. rec helper v11: max QP 51 at every resolution for Maximum. Calm screen, 15.1 s: no gaps: pass.
    **Not proven in gameplay yet.**

50. User's recording rec_20261224_225353: Maximum, rec helper v11, driving in GTA VI, 94.3 s, 722 MB = 27.5 GB/hour,
    sound fine. **Fail, 49's fix was wrong:** 30 single frames missing, each after a keyframe over 1984 KB, and
    **two freezes, 3.8 s and 0.8 s**: each began exactly when a keyframe was due, then nearly empty
    frames repeating the old picture until a keyframe came. The largest-frame setting is where
    the encoder drops, not a size it aims for. The rate itself is held now that max QP is 51.
51. Real keyframes re-encoded with x264: QP 6 at most 2110 KB, QP 18 at most 972 KB (from decoded
    pictures, so the encoder's own are somewhat bigger).
    rec helper v12: Maximum's min QP 18 (4K: 24, a guess). Same calm screen: keyframes 424 -> 172 KB,
    no gaps, no empty frames: the setting is obeyed. **Gameplay not proven yet.**
52. `tools/check_clip.py <file>` finds missing frames and freezes. High (min QP not set, largest frame
    1 MB) could have the same trouble in busy scenes; no gameplay recording at High to check yet.

53. User's recordings with rec helper v12, GTA VI at 1440p, both started and stopped in the game:
    - Maximum, driving (rec_20261224_231130): 60.6 s, 3631 of 3631 frames, no freezes, sound fine, decodes,
      keyframes at most 1156 KB of 1984, 55.5 Mbit/s = 25.0 GB/hour: **pass**, 51's fix works.
    - High, running on foot (rec_20261224_231349): 23.9 s, 1436 of 1436 frames, no freezes, sound fine,
      decodes, keyframes at most 237 KB of 1024, 18.5 Mbit/s = 8.3 GB/hour: **pass**. Not driving.

## Firmware 13.00

Read from 13.00's own libraries and tried on a console that reports `13000040`.

- The five entries called by offset (four in `libSceResourceArbitrator.sprx`, `GetVideoHeader` in
  `libSceAvcap2.sprx`) are at the same places as on 13.60 and take the same arguments.
- The video header (0x1a8 bytes) and the audio options (0x38 bytes) have the same size.
- The video options are 0x2e0 bytes, not 0x2e8. The rate control record at 0x0b8 is 0xe0 long instead of 0xe8:
  it lacks the last 8 bytes, so every record after it lies 8 bytes lower. The system's own capture service writes
  the same values there on 13.00 as the recorder does on 13.60.
- All of the agent's hooks went in: start, stop, the button's state, the label, the settings section, the pad.
