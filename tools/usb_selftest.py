#!/usr/bin/env python3
"""FootPedal USB keyboard self-test (macOS, standard library only).

Drives the diagnostics firmware's serial self-test commands and checks, through
macOS itself, that the USB HID keyboard really presses and releases Shift.
Needs: diagnostics firmware (FOOTPEDAL_DIAGNOSTICS=1) where pedal 1 = Left Shift
(true for both the default and the hardware-test mapping), no serial monitor
open on the port, and nobody typing for ~15 seconds.

Only pedal 1 (Shift) is exercised. Mouse clicks and scrolling are not, because
they would act on whatever is under the pointer.

Reading the system-wide modifier state (CGEventSourceFlagsState) needs no
Accessibility or Input Monitoring permission.

Usage: python3 tools/usb_selftest.py [/dev/cu.usbmodemXXXX]
"""
import ctypes
import os
import select
import sys
import termios
import time
import tty

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem1101"

_cg = ctypes.cdll.LoadLibrary("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics")
_cg.CGEventSourceFlagsState.restype = ctypes.c_uint64
_cg.CGEventSourceFlagsState.argtypes = [ctypes.c_int32]
HID_SYSTEM_STATE = 1
SHIFT_MASK = 0x20000  # kCGEventFlagMaskShift


def shift_down() -> bool:
    return bool(_cg.CGEventSourceFlagsState(HID_SYSTEM_STATE) & SHIFT_MASK)


def wait_for(cond, timeout_s):
    """Poll cond every 0.5 ms. Return elapsed ms when true, or None on timeout."""
    start = time.perf_counter()
    while time.perf_counter() - start < timeout_s:
        if cond():
            return (time.perf_counter() - start) * 1000.0
        time.sleep(0.0005)
    return None


class SerialPort:
    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd, termios.TCSANOW)  # not TCSAFLUSH: keep the on-connect banner
        attrs = termios.tcgetattr(self.fd)
        attrs[4] = attrs[5] = termios.B115200
        attrs[2] |= termios.HUPCL  # drop DTR on close -> firmware sees disconnect
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        self.buf = b""

    def send(self, data: bytes):
        os.write(self.fd, data)

    def pump(self, seconds):
        end = time.monotonic() + seconds
        while True:
            left = end - time.monotonic()
            if left <= 0:
                break
            r, _, _ = select.select([self.fd], [], [], left)
            if r:
                try:
                    self.buf += os.read(self.fd, 4096)
                except BlockingIOError:
                    pass

    def lines(self):
        return self.buf.decode("ascii", "replace").splitlines()

    def close(self):
        os.close(self.fd)


results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f"  ({detail})" if detail else ""))


def main():
    if shift_down():
        print("Shift is already held on this Mac. Release it and retry.")
        return 2

    port = SerialPort(PORT)
    try:
        port.pump(0.8)  # banner printed on connect
        port.send(b"?")
        port.pump(0.5)
        banner = [l for l in port.lines() if l.startswith(("FootPedal", "Pedal 1:", "Storage", "USB host", "Self-test"))]
        for l in banner:
            print("  board:", l)
        check("board reports USB host mounted", any(l == "USB host: mounted" for l in banner))
        check("pedal 1 is mapped to Shift", any(l.startswith("Pedal 1:") and "key=0xE1" in l for l in banner))
        port.buf = b""

        # 1. Press/release cycles, timed as seen by macOS.
        cycles, press_ms, release_ms = 20, [], []
        for _ in range(cycles):
            port.send(b"a")
            press_ms.append(wait_for(shift_down, 0.5))
            port.pump(0.03)
            port.send(b"A")
            release_ms.append(wait_for(lambda: not shift_down(), 0.5))
            port.pump(0.03)
        port.pump(0.2)
        log = port.lines()
        ok_p = [m for m in press_ms if m is not None]
        ok_r = [m for m in release_ms if m is not None]
        check(f"macOS saw Shift go down {cycles}x", len(ok_p) == cycles, f"{len(ok_p)}/{cycles}")
        check(f"macOS saw Shift come up {cycles}x", len(ok_r) == cycles, f"{len(ok_r)}/{cycles}")
        if ok_p and ok_r:
            print(f"  serial-command-to-macOS latency: press median {sorted(ok_p)[len(ok_p)//2]:.1f} ms, "
                  f"max {max(ok_p):.1f} ms; release median {sorted(ok_r)[len(ok_r)//2]:.1f} ms, max {max(ok_r):.1f} ms")
        downs = sum("-> USB keyboard: mods=0x02" in l for l in log)
        ups = sum("-> USB keyboard: mods=0x00" in l for l in log)
        check("exactly one USB report per press and per release", downs == cycles and ups == cycles,
              f"{downs} down / {ups} up reports")

        # 2. Long hold: stays down, no repeated reports.
        port.buf = b""
        port.send(b"a")
        wait_for(shift_down, 0.5)
        samples = []
        t_end = time.monotonic() + 1.5
        while time.monotonic() < t_end:
            samples.append(shift_down())
            port.pump(0.01)
        port.send(b"A")
        wait_for(lambda: not shift_down(), 0.5)
        port.pump(0.1)
        held_reports = sum("-> USB keyboard: mods=0x02" in l for l in port.lines())
        check("1.5 s hold: Shift stays down the whole time", all(samples), f"{sum(samples)}/{len(samples)} samples")
        check("1.5 s hold: no repeated key-down reports", held_reports == 1, f"{held_reports} down report(s)")

        # 3. Disconnect while held: firmware must release it.
        port.send(b"a")
        held = wait_for(shift_down, 0.5) is not None
        port.pump(0.05)
    finally:
        port.close()  # DTR drops
    released = wait_for(lambda: not shift_down(), 2.0)
    check("serial disconnect while held releases Shift", held and released is not None,
          f"released after {released:.0f} ms" if released is not None else "still held!")

    port = SerialPort(PORT)
    try:
        port.pump(0.8)
        holds = [l for l in port.lines() if l.startswith("Self-test holds")]
        check("after reconnect, no self-test holds remain", holds == ["Self-test holds: 0x00"], holds[0] if holds else "no banner")
    finally:
        port.close()

    if shift_down():
        print("WARNING: Shift still appears held on this Mac.")
        results.append(False)
    passed = sum(results)
    print(f"\n{passed}/{len(results)} checks passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
