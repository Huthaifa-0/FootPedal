# Accessibility test plan (configurator)

Automated checks help, but they're not enough. Every workflow below must be
done by a person, with each screen reader and with the keyboard only, on each
operating system. Don't claim full accessibility until they've all passed.

For each run, record: the operating system and version, the screen reader and
version, the web view version (WebKit on macOS, WebView2 on Windows,
WebKitGTK on Linux), the workflow, and the result, with steps to reproduce any
defect.

## Workflows

| # | Workflow | Pass when |
|---|---|---|
| A1 | Start the app with no FootPedal connected | The status line says it isn't connected and is announced. The Device screen explains what to do |
| A2 | Connect the FootPedal, choose **Check again** | Connection details are read out. The status line changes once and is announced once |
| A3 | Move between Device, Pedals, Test pedals and Settings | Each section button says which section is current. Focus lands on the new screen's heading. The window title changes |
| A4 | Change pedal 2 to Ctrl + C, using the lists only | Every control is announced by its label. Modifier checkboxes give their state. The "unsaved changes" notice appears |
| A5 | Save | "Saved…" is announced. Each pedal's "Saved on the FootPedal" line updates |
| A6 | Try to save a key action with no key or modifier | The error is announced. Focus moves to the field with the problem, which is marked invalid and described by the error |
| A7 | Record a shortcut, then cancel a second recording with Escape | Both outcomes are announced. The recorded keys show in the fields |
| A8 | Undo changes | Announced. The fields go back to what's saved |
| A9 | Test pedals: press and release each pedal | "Pedal N pressed" and "released" are announced once each. The state is shown as text, not colour alone |
| A10 | Restore defaults: open, cancel with Escape, open again, confirm | Focus starts on Cancel. Escape cancels. Focus returns to the button that opened the dialog. The result is announced |
| A11 | Forget Bluetooth computers (same as A10) | Same |
| A12 | Text size Large and Extra large; system zoom 200% | No text is cut off, nothing overlaps, no scrolling sideways. Targets stay at least 44 × 44 CSS px |
| A13 | High contrast (app setting), and the system's increased contrast and dark mode | All text is readable, with contrast of at least 7:1 for body text. Focus is always visible |
| A14 | Keyboard only, from start to finish | No traps, with a logical order. Enter and Space activate buttons. Arrow keys work in lists and radio groups |
| A15 | Reduced motion on | Nothing animates |

## Results

| Date | OS | Screen reader | Web view | Workflows | Result |
|---|---|---|---|---|---|
| 2026-12-03 | macOS 26 (browser preview, fake backend) | none (keyboard and accessibility-tree checks only) | Chromium | A3, A4–A9 (partly), A14 (partly) | Passed. **Not a substitute for real runs** |
