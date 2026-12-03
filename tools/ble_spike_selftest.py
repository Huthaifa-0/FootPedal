#!/usr/bin/env python3
"""Milestone 4 BLE spike self-test (macOS, standard library only).

Needs firmware/spikes/ble_hid_spike flashed, the board paired with this Mac
over Bluetooth, USB connected for the serial control channel, no serial monitor
open, and nobody typing for ~40 seconds. Only Shift is exercised; the mouse
commands are left to manual testing because they act under the pointer.

Usage: python3 tools/ble_spike_selftest.py [/dev/cu.usbmodemXXXX]
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import usb_selftest as u  # noqa: E402  (SerialPort, shift_down, wait_for)

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem1101"
results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f"  ({detail})" if detail else ""))


def status(port):
    port.buf = b""
    port.send(b"s")
    port.pump(0.3)
    for line in port.lines():
        if line.startswith("STATUS"):
            return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', line)), line
    return {}, ""


def cycles(port, down, up, n, label):
    port.buf = b""
    press, release = [], []
    for _ in range(n):
        port.send(down)
        press.append(u.wait_for(u.shift_down, 1.0))
        port.pump(0.03)
        port.send(up)
        release.append(u.wait_for(lambda: not u.shift_down(), 1.0))
        port.pump(0.03)
    port.pump(0.2)
    p = sorted(m for m in press if m is not None)
    r = sorted(m for m in release if m is not None)
    check(f"{label}: macOS saw Shift down {n}x", len(p) == n, f"{len(p)}/{n}")
    check(f"{label}: macOS saw Shift up {n}x", len(r) == n, f"{len(r)}/{n}")
    if p and r:
        print(f"  {label} latency: press median {p[len(p)//2]:.1f} ms max {p[-1]:.1f} ms; "
              f"release median {r[len(r)//2]:.1f} ms max {r[-1]:.1f} ms")
    not_sent = sum("NOT sent" in l for l in port.lines())
    check(f"{label}: every report accepted by the stack", not_sent == 0, f"{not_sent} not sent")


def wait_port(timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if os.path.exists(PORT):
            return True
        time.sleep(0.1)
    return False


def main():
    if u.shift_down():
        print("Shift is already held on this Mac. Release it and retry.")
        return 2
    port = u.SerialPort(PORT)
    try:
        port.pump(1.0)
        st, line = status(port)
        print("  board:", line)
        check("BLE connected, bonded and encrypted",
              st.get("ble_connected") == "1" and st.get("bonded") == "1" and st.get("secured") == "1")
        check("USB mounted at the same time", st.get("usb_mounted") == "1")
        if st.get("secured") != "1":
            return 1

        cycles(port, b"k", b"K", 20, "BLE")

        # Long hold over BLE.
        port.buf = b""
        port.send(b"k")
        u.wait_for(u.shift_down, 1.0)
        samples = []
        end = time.monotonic() + 2.0
        while time.monotonic() < end:
            samples.append(u.shift_down())
            port.pump(0.01)
        port.send(b"K")
        u.wait_for(lambda: not u.shift_down(), 1.0)
        check("BLE 2 s hold: Shift stays down", all(samples), f"{sum(samples)}/{len(samples)} samples")

        # Coexistence: USB HID keyboard while BLE is connected.
        cycles(port, b"u", b"U", 10, "USB while BLE connected")
        st, _ = status(port)
        check("BLE still connected after USB traffic", st.get("ble_connected") == "1" and st.get("secured") == "1")

        # Serial drop while BLE Shift held -> released.
        port.send(b"k")
        held = u.wait_for(u.shift_down, 1.0) is not None
        port.pump(0.05)
    finally:
        port.close()
    rel = u.wait_for(lambda: not u.shift_down(), 2.0)
    check("serial disconnect while BLE Shift held releases it", held and rel is not None,
          f"released after {rel:.0f} ms" if rel is not None else "still held!")

    # Reboot: bonded Mac should reconnect on its own.
    port = u.SerialPort(PORT)
    port.pump(0.5)
    port.send(b"r")
    try:
        port.pump(0.3)  # the port vanishes when the board resets
    except OSError:
        pass
    try:
        port.close()
    except OSError:
        pass
    t_reboot = time.monotonic()
    time.sleep(1.0)  # port disappears during reset
    if not wait_port(15):
        check("board came back after reboot", False)
        return 1
    time.sleep(0.5)
    port = u.SerialPort(PORT)
    try:
        port.pump(0.5)
        secured = None
        end = time.monotonic() + 30
        while time.monotonic() < end:
            st, line = status(port)
            if st.get("secured") == "1":
                secured = st
                break
            time.sleep(0.2)
        if secured:
            print(f"  after reboot: {line}")
            print(f"  BLE reconnect+encrypt within ~{time.monotonic() - t_reboot:.1f} s of the reboot command "
                  f"(board uptime {int(secured['uptime_ms']) / 1000:.1f} s)")
        check("bonded Mac reconnects automatically after board reboot", secured is not None)
        if secured:
            cycles(port, b"k", b"K", 5, "BLE after reconnect")
    finally:
        port.close()

    if u.shift_down():
        print("WARNING: Shift still appears held on this Mac.")
        results.append(False)
    print(f"\n{sum(results)}/{len(results)} checks passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
