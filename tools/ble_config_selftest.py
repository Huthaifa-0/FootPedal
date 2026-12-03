#!/usr/bin/env python3
"""BLE configuration channel self-test with USB cross-checks (macOS).

Runs the BLE client (built by tools/build_ble_client.sh) with --pause and, at
its pause points, checks over the USB serial configuration channel that:
  - USB reads the same configuration record as BLE,
  - a USB BEGIN_CONFIG is refused with ERR_BUSY while BLE is staging,
  - a change made over BLE is visible over USB (pedal 1 -> Ctrl).
The BLE client restores the original settings at the end.

The client is started as its own launchd job (`launchctl submit`) so that
macOS attributes its Bluetooth use to the client itself; its output goes to a
file that this script follows, and pauses are released with marker files.
Run this from a normal terminal (launchctl may be blocked in sandboxes).

Needs: firmware with BLE configuration, the board paired over Bluetooth and on
USB, no serial monitor open.

Usage: python3 tools/ble_config_selftest.py <ble-client-binary> [/dev/cu.usbmodemXXXX]
"""
import os
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import usb_selftest as u  # noqa: E402  (SerialPort)

CLIENT = sys.argv[1]
PORT = sys.argv[2] if len(sys.argv) > 2 else "/dev/cu.usbmodem1101"
results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f"  ({detail})" if detail else ""))


def crc16(d):
    crc = 0xFFFF
    for b in d:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def cobs_encode(data):
    out, idx, code = bytearray([0]), 0, 1
    for b in data:
        if b == 0:
            out[idx] = code; idx = len(out); out.append(0); code = 1
        else:
            out.append(b); code += 1
            if code == 0xFF:
                out[idx] = code; idx = len(out); out.append(0); code = 1
    out[idx] = code
    return bytes(out)


def cobs_decode(data):
    out, i = bytearray(), 0
    while i < len(data):
        code = data[i]; i += 1
        out += data[i:i + code - 1]; i += code - 1
        if code != 0xFF and i < len(data):
            out.append(0)
    return bytes(out)


class UsbProtocol:
    def __init__(self):
        self.port = u.SerialPort(PORT)
        self.port.send(b"\x00")  # enter protocol mode
        self.port.pump(0.2)
        self.port.buf = b""
        self.id = 100

    def call(self, command, payload=b""):
        self.id += 1
        f = bytes([1, self.id, command, 0, len(payload) & 0xFF, len(payload) >> 8]) + payload
        c = crc16(f)
        self.port.send(cobs_encode(f + bytes([c & 0xFF, c >> 8])) + b"\x00")
        end = time.monotonic() + 2
        while time.monotonic() < end:
            self.port.pump(0.02)
            if b"\x00" in self.port.buf:
                raw, _, self.port.buf = self.port.buf.partition(b"\x00")
                d = cobs_decode(raw)
                n = d[4] | d[5] << 8
                return d[3], d[6:6 + n]
        return None, b""

    def close(self):
        self.port.close()


def main():
    tmp = tempfile.mkdtemp()
    outpath = os.path.join(tmp, "client.out")
    label = "org.footpedal.ble-config-test"
    subprocess.run(["launchctl", "remove", label], stderr=subprocess.DEVNULL)
    subprocess.run(["launchctl", "submit", "-l", label, "-o", outpath, "-e", outpath, "--",
                    os.path.abspath(CLIENT), "--pause", tmp], check=True)
    ble_record = None
    seen = []

    def lines():
        """Follow the client's output until it reports a result (or 120 s)."""
        while not os.path.exists(outpath):
            time.sleep(0.05)
        end = time.monotonic() + 120
        with open(outpath) as f:
            while time.monotonic() < end:
                line = f.readline()
                if not line:
                    time.sleep(0.05)
                    continue
                yield line
                if line.rstrip().endswith("checks passed") or line.startswith("ERROR"):
                    return

    def release(tag):
        open(os.path.join(tmp, f"go-{tag}"), "w").close()

    for line in lines():
        line = line.rstrip("\n")
        if line.startswith("RECORD "):
            ble_record = bytes.fromhex(line.split()[1])
            usb = UsbProtocol()
            st, p = usb.call(0x03, b"\x00\x00")
            usb.close()
            check("USB reads the same configuration record as BLE", st == 0 and p[4:] == ble_record,
                  f"usb {p[4:].hex()}" if p[4:] != ble_record else "")
            continue
        if line == "PAUSE staging":
            usb = UsbProtocol()
            st, _ = usb.call(0x10, bytes([40, 0]))
            usb.close()
            check("USB BEGIN_CONFIG while BLE is staging -> ERR_BUSY", st == 6, f"status {st}")
            release("staging")
            continue
        if line == "PAUSE updated":
            usb = UsbProtocol()
            st, p = usb.call(0x03, b"\x00\x00")
            usb.close()
            pedal1 = p[4 + 16:4 + 24] if st == 0 else b""
            check("change made over BLE is visible over USB (pedal 1 = Ctrl)",
                  len(pedal1) == 8 and pedal1[1] == 1 and pedal1[3] == 0xE0, pedal1.hex())
            release("updated")
            continue
        print(line)
        seen.append(line)
    subprocess.run(["launchctl", "remove", label], stderr=subprocess.DEVNULL)  # submit jobs restart otherwise
    passed_line = [l for l in seen if l.endswith("checks passed")]
    ble_ok = bool(passed_line) and not any(l.startswith(("[FAIL]", "ERROR")) for l in seen)
    check("BLE client checks all passed", ble_ok, passed_line[0] if passed_line else "client gave no result")
    print(f"\n{sum(results)}/{len(results)} cross-channel checks passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
