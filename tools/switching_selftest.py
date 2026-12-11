#!/usr/bin/env python3
"""Milestone 5 self-test: USB priority, BLE fallback, safe switching (macOS).

Needs the main firmware with diagnostics (pedal 1 = Left Shift), USB connected,
the board bonded with this Mac over Bluetooth, no serial monitor open, and
nobody typing for ~30 seconds.

USB stays physically connected (it powers the board and carries the control
channel), so the self-test command `n` makes the firmware treat the USB host
as absent, which exercises the same switch the firmware makes on unplug.

Usage: python3 tools/switching_selftest.py [/dev/cu.usbmodemXXXX]
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import usb_selftest as u  # noqa: E402

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem1101"
results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f"  ({detail})" if detail else ""))


def banner(port):
    port.buf = b""
    port.send(b"?")
    port.pump(0.4)
    return {l.split(":", 1)[0]: l.split(":", 1)[1].strip() for l in port.lines() if ":" in l}


def wait_line(port, needle, timeout):
    start = time.monotonic()
    while time.monotonic() - start < timeout:
        port.pump(0.01)
        if any(needle in l for l in port.lines()):
            return (time.monotonic() - start) * 1000
    return None


def cycles(port, n, label, expect, forbid):
    port.buf = b""
    ok_p = ok_r = 0
    for _ in range(n):
        port.send(b"a")
        ok_p += u.wait_for(u.shift_down, 1.0) is not None
        port.pump(0.03)
        port.send(b"A")
        ok_r += u.wait_for(lambda: not u.shift_down(), 1.0) is not None
        port.pump(0.03)
    port.pump(0.2)
    log = port.lines()
    via = sum(f"-> {expect} keyboard: mods=0x02" in l for l in log)
    wrong = sum(f"-> {forbid} " in l for l in log)
    check(f"{label}: macOS saw Shift down/up {n}x", ok_p == n and ok_r == n, f"{ok_p}/{ok_r}")
    check(f"{label}: all reports went over {expect}, none over {forbid}", via == n and wrong == 0,
          f"{via} via {expect}, {wrong} via {forbid}")


def held_switch(port, cmd, to, label):
    port.buf = b""
    port.send(b"a")
    held = u.wait_for(u.shift_down, 1.0) is not None
    port.pump(0.05)
    port.send(cmd)
    switch_ms = wait_line(port, f"TRANSPORT -> {to}", 2.0)
    released = u.wait_for(lambda: not u.shift_down(), 1.0)
    samples = []
    end = time.monotonic() + 0.5
    while time.monotonic() < end:
        samples.append(u.shift_down())
        port.pump(0.01)
    before = sum("->" in l and "keyboard" in l for l in port.lines())
    port.send(b"A")
    port.pump(0.3)
    after = sum("->" in l and "keyboard" in l for l in port.lines())
    check(f"{label}: switched to {to}", held and switch_ms is not None,
          f"{switch_ms:.0f} ms after command" if switch_ms is not None else "no switch")
    check(f"{label}: Shift released on the Mac by the switch", released is not None)
    check(f"{label}: Shift not re-pressed on the new transport", not any(samples),
          f"{sum(samples)}/{len(samples)} samples down")
    check(f"{label}: later physical release sends nothing", after == before, f"{after - before} extra reports")


def main():
    if u.shift_down():
        print("Shift is already held on this Mac. Release it and retry.")
        return 2
    port = u.SerialPort(PORT)
    try:
        port.pump(1.0)
        b = {}
        end = time.monotonic() + 20
        while time.monotonic() < end:
            b = banner(port)
            if "trusted=1" in b.get("BLE host", ""):
                break
            time.sleep(0.5)
        for k in ("FootPedal (M5", "Active transport", "USB host", "BLE host"):
            for key, val in b.items():
                if key.startswith(k):
                    print(f"  board: {key}: {val}")
        check("USB is the active transport while a USB host is mounted", b.get("Active transport") == "USB")
        check("BLE host connected, encrypted and trusted at the same time", "trusted=1" in b.get("BLE host", ""))
        if "trusted=1" not in b.get("BLE host", ""):
            return 1

        cycles(port, 10, "USB active", "USB", "BLE")

        port.buf = b""
        port.send(b"n")
        ms = wait_line(port, "TRANSPORT -> BLE", 2.0)
        check("USB host absent -> BLE fallback", ms is not None, f"{ms:.0f} ms" if ms is not None else "")
        cycles(port, 10, "BLE active", "BLE", "USB")

        port.send(b"N")
        wait_line(port, "TRANSPORT -> USB", 2.0)
        held_switch(port, b"n", "BLE", "USB->BLE while held")
        held_switch(port, b"N", "USB", "BLE->USB while held")
        cycles(port, 5, "back on USB", "USB", "BLE")

        # Serial control channel dropped while forced to BLE with Shift held.
        port.send(b"n")
        wait_line(port, "TRANSPORT -> BLE", 2.0)
        port.send(b"a")
        held = u.wait_for(u.shift_down, 1.0) is not None
        port.pump(0.05)
    finally:
        port.close()
    rel = u.wait_for(lambda: not u.shift_down(), 2.0)
    check("serial drop while forced to BLE releases Shift", held and rel is not None)

    port = u.SerialPort(PORT)
    try:
        port.pump(0.8)
        b = banner(port)
        check("after serial drop: back on USB, no self-test state left",
              b.get("Active transport") == "USB" and "treated as absent" not in b.get("USB host", "")
              and b.get("Self-test holds") == "0x00",
              f"active={b.get('Active transport')}, holds={b.get('Self-test holds')}")
    finally:
        port.close()

    if u.shift_down():
        print("WARNING: Shift still appears held on this Mac.")
        results.append(False)
    print(f"\n{sum(results)}/{len(results)} checks passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
