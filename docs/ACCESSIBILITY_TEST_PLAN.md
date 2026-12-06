# Accessibility test plan (configurator)

Automated checks help, but they're not enough. Every workflow below must be
done by a person, with each screen reader and with the keyboard only, on each
operating system. Don't claim full accessibility until they've all passed.

For each run, record: the operating system and version, the screen reader and
version, the web view version (WebKit on macOS, WebView2 on Windows,
WebKitGTK on Linux), the workflow, and the result, with steps to reproduce any
defect.

## Workflows

The configurator is a single screen, designed by Lea in Figma: a header, three pedal rows, the pedal illustration, Recent input, and Reset/Undo/Save. It uses three dialogs: Assign, Settings and Confirm.

| # | Workflow | Pass when |
|---|---|---|
| A1 | Start the app with no FootPedal connected | The header status says "Offline" (text plus grey light) and is announced. The message under Recent input explains what to do |
| A2 | Connect the FootPedal | The status in the header changes to "Connected by USB" once and is announced once |
| A3 | Tab through the screen: Settings, the three pedal rows, Clear, Reset, Undo, Save | A logical order. Each pedal row is read as "Pedal 01: Ctrl. Change". Undo and Save say they are unavailable when nothing has changed |
| A4 | Open pedal 2 (Enter), set it to Ctrl + C using the lists only, Apply | Focus starts on "What it does". Every control is announced by its label. After Apply, focus returns to the Pedal 02 row, which now says "changed, not saved" |
| A5 | Save | "Saved…" is announced and Save becomes unavailable again |
| A6 | Try to save a key action with no key or modifier | The error is announced. Focus moves to the field with the problem, which is marked invalid and described by the error |
| A7 | Record a shortcut, then cancel a second recording with Escape | Both outcomes are announced. The recorded keys show in the fields |
| A8 | Undo changes | Announced. The fields go back to what's saved |
| A9 | Press and release each pedal | "Pedal N pressed: …" and "released" are announced once each. The row shows the text "Held", the caption says which pedals are held, and Recent input gains a row with "↓ Pressed" / "↑ Released" as text, not colour alone |
| A10 | Reset: open, cancel with Escape, open again, confirm | Focus starts on Cancel. Escape cancels. Focus returns to Reset. The result is announced |
| A11 | Settings → Forget all Bluetooth computers (same as A10), and Pair a new computer | Same. Pairing reports how long it is open |
| A12 | Text size Large and Extra large; system zoom 200% | No text is cut off, nothing overlaps, no scrolling sideways. Targets stay at least 44 × 44 CSS px |
| A13 | High contrast (app setting), and the system's increased contrast and dark mode | All text is readable, with contrast of at least 7:1 for body text. Focus is always visible |
| A14 | Keyboard only, from start to finish | No traps, with a logical order. Enter and Space activate buttons. Arrow keys work in lists and radio groups |
| A15 | Reduced motion on | Nothing animates |

## Results

| Date | OS | Screen reader | Web view | Workflows | Result |
|---|---|---|---|---|---|
| 2026-12-03 | macOS 26 (browser preview, fake backend) | none (keyboard and accessibility-tree checks only) | Chromium | A3, A4–A9 (partly), A14 (partly) | Passed. **Not a substitute for real runs** |
