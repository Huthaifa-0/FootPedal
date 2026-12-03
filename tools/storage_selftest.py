#!/usr/bin/env python3
"""Milestone 6 self-test: mappings persist across reboots and recover from
corrupted storage (macOS, standard library only).

Uses the diagnostics commands K (save Ctrl/Shift/none self-test mapping),
D (save defaults: Shift/Ctrl/Alt), Z (corrupt the active slot) and R (reboot).
After each reboot it checks, through macOS, which modifier pedal 1 really
produces, so it verifies the loaded mapping drives the output, not just the
banner. Only modifier keys are pressed. Leaves the defaults stored.

Needs the main firmware with diagnostics, USB connected, no serial monitor open,
and nobody typing for ~60 seconds.

Usage: python3 tools/storage_selftest.py [/dev/cu.usbmodemXXXX]
"""
import ctypes
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import usb_selftest as u  # noqa: E402

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem1101"
SHIFT, CTRL = 0x20000, 0x40000
results = []


def flags():
    return u._cg.CGEventSourceFlagsState(u.HID_SYSTEM_STATE)


def check(name, ok, detail=""):
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f"  ({detail})" if detail else ""))


def info(port):
    port.buf = b""
    port.send(b"?")
    port.pump(0.5)
    out = {}
    for l in port.lines():
        if l.startswith(("Storage:", "Pedal 1:", "Pedal 2:", "Pedal 3:")):
            k, v = l.split(":", 1)
            out[k] = v.strip()
    return out


def command(port, cmd, expect, timeout=2.0):
    port.buf = b""
    port.send(cmd)
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        port.pump(0.02)
        for l in port.lines():
            if l.startswith(expect):
                return l
    return None


def reboot(port):
    port.send(b"R")
    try:
        port.pump(0.3)
    except OSError:
        pass
    try:
        port.close()
    except OSError:
        pass
    time.sleep(1.0)
    end = time.monotonic() + 15
    while time.monotonic() < end and not os.path.exists(PORT):
        time.sleep(0.1)
    time.sleep(1.0)
    p = u.SerialPort(PORT)
    p.pump(0.8)
    return p


def pedal1_produces(port):
    """Press pedal 1 via self-test; return which modifier macOS saw."""
    port.send(b"a")
    seen = None
    t = u.wait_for(lambda: flags() & (SHIFT | CTRL), 1.0)
    if t is not None:
        f = flags()
        seen = "Ctrl" if f & CTRL else "Shift"
    port.pump(0.05)
    port.send(b"A")
    u.wait_for(lambda: not flags() & (SHIFT | CTRL), 1.0)
    port.pump(0.1)
    return seen


def step(port, label, want_storage, want_pedal1_key, want_mac):
    i = info(port)
    print(f"  {label}: Storage: {i.get('Storage')}")
    print(f"  {label}: Pedal 1: {i.get('Pedal 1')}")
    st = i.get("Storage", "")
    check(f"{label}: storage state is '{want_storage}'", want_storage in st)
    check(f"{label}: pedal 1 mapping is key {want_pedal1_key}", f"key=0x{want_pedal1_key}" in i.get("Pedal 1", ""))
    got = pedal1_produces(port)
    check(f"{label}: pressing pedal 1 gives {want_mac} on the Mac", got == want_mac, f"macOS saw {got}")


def main():
    if flags() & (SHIFT | CTRL):
        print("Shift or Ctrl is already held on this Mac. Release it and retry.")
        return 2
    port = u.SerialPort(PORT)
    try:
        port.pump(0.8)
        # Two stored records: older = defaults (Shift), newer = self-test (Ctrl).
        r1 = command(port, b"D", "SAVE defaults")
        r2 = command(port, b"K", "SAVE self-test mapping")
        r3 = command(port, b"D", "SAVE defaults")
        r4 = command(port, b"K", "SAVE self-test mapping")
        for r in (r1, r2, r3, r4):
            print("  board:", r)
        check("saves report SAVED (or UNCHANGED for an identical config)",
              all(r and ("SAVED" in r or "UNCHANGED" in r) for r in (r1, r2, r3, r4)) and "SAVED" in (r4 or ""))
        check("pedal 1 changes at once after saving (no reboot)", pedal1_produces(port) == "Ctrl")

        port = reboot(port)
        step(port, "after reboot", "active slot=", "E0", "Ctrl")

        z = command(port, b"Z", "CORRUPTED")
        print("  board:", z)
        port = reboot(port)
        step(port, "newest slot corrupted", "active slot=", "E1", "Shift")
        i = info(port)
        check("boot report names the damaged slot", "BAD_LENGTH" in i.get("Storage", ""))

        z = command(port, b"Z", "CORRUPTED")
        print("  board:", z)
        port = reboot(port)
        step(port, "both slots corrupted", "nothing stored, using defaults", "E1", "Shift")

        r = command(port, b"K", "SAVE self-test mapping")
        print("  board:", r)
        port = reboot(port)
        step(port, "recovered after new save", "active slot=", "E0", "Ctrl")

        r = command(port, b"D", "SAVE defaults")
        print("  board:", r)
        port = reboot(port)
        step(port, "defaults stored (final state)", "active slot=", "E1", "Shift")
    finally:
        try:
            port.close()
        except OSError:
            pass

    if flags() & (SHIFT | CTRL):
        print("WARNING: a modifier still appears held on this Mac.")
        results.append(False)
    print(f"\n{sum(results)}/{len(results)} checks passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
