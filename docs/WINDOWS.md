# FootPedal app on Windows

The app is only needed to change what each pedal does. The pedal works as a
keyboard on its own, with or without the app.

## Install

1. Run `FootPedal_<version>_x64-setup.exe`.
2. Windows may say "Windows protected your PC" because the app isn't signed
   yet. Click **More info**, then **Run anyway**.
3. It installs for your Windows account only, so it doesn't ask for an
   administrator password. Open it from the Start menu.

## Uninstall

1. Close the FootPedal app.
2. Open **Settings > Apps > Installed apps** (on Windows 10: **Settings >
   Apps > Apps & features**), find **FootPedal**, click **…** (or the entry
   itself) and choose **Uninstall**.
3. In the uninstaller, leave **Delete the application data** unticked to keep
   the app's own preferences, or tick it to remove everything.

What uninstalling does and doesn't do:

- It removes the app, its Start menu shortcut and its entry in Settings.
  Every build checks this automatically (GitHub Actions, "Check install and
  uninstall").
- The pedal keeps working as before: its settings are stored on the pedal
  itself, not on the computer.
- A Bluetooth pairing with the pedal stays in **Settings > Bluetooth &
  devices**; remove it there if you want to.
- Installing a newer version over an old one replaces it; there's no need to
  uninstall first.
