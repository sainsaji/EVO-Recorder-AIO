# Findings

Console: firmware 13.60, ShellUI pid 59 throughout (no crash, no restart).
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

- With nothing at all running, and after a ShellUI restart: not tested.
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

Open: a real press on Stop Recording; the same inside a game.
