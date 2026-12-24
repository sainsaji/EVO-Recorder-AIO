# Findings

Console: firmware 13.60, ShellUI pid 59 throughout (no crash, no restart).
Screens below were checked in frames recorded from the HDMI output.

## 2026-12-24: what greys Create > Start New Recording

**Status: not found yet. It is not the C# prohibition or exclusion state.**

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

### Next

Trace the menu in a running game, where the button works, and compare it with
the home screen. That gives the real app-list format and shows the input that
differs. If nothing in the bridge traffic differs, the decision is inside the
encrypted JS bundle.
