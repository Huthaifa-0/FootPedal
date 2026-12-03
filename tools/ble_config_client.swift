// FootPedal BLE configuration self-test client (macOS, CoreBluetooth).
//
// Talks to the bonded FootPedal's configuration GATT service and checks the
// protocol over Bluetooth: info, status, config read, error handling, a full
// update and restoring the original settings. Uses the same frames as USB
// (docs/CONFIGURATION_PROTOCOL.md), one frame per write/notification.
//
// With --pause <dir> it stops twice and waits until the file <dir>/go-<tag>
// exists, so an orchestrator can check things over USB meanwhile:
//   "PAUSE staging"  a BLE staging session is open (USB BEGIN should be BUSY)
//   "PAUSE updated"  pedal 1 was changed to Ctrl over BLE
//
// Build with tools/build_ble_client.sh. macOS kills a program that uses
// Bluetooth unless the process responsible for it declares the usage in its
// Info.plist. A tool started from a terminal is attributed to that terminal (or
// to the tool that started it), so the client embeds its own Info.plist and is
// started as its own launchd job (`launchctl submit`), which makes it its own
// responsible process. tools/ble_config_selftest.py does this.

import CoreBluetooth
import Foundation

let serviceUUID = CBUUID(string: "29500001-F640-4B49-A5AF-94A62380EC9D")
let requestUUID = CBUUID(string: "29500002-F640-4B49-A5AF-94A62380EC9D")
let responseUUID = CBUUID(string: "29500003-F640-4B49-A5AF-94A62380EC9D")
let pauseDir: String? = {
    let a = CommandLine.arguments
    guard let i = a.firstIndex(of: "--pause"), i + 1 < a.count else { return nil }
    return a[i + 1]
}()

// MARK: - Protocol helpers

func crc16(_ d: [UInt8]) -> UInt16 {
    var crc: UInt16 = 0xFFFF
    for b in d {
        crc ^= UInt16(b) << 8
        for _ in 0..<8 { crc = (crc & 0x8000) != 0 ? (crc << 1) ^ 0x1021 : crc << 1 }
    }
    return crc
}

func crc32(_ d: ArraySlice<UInt8>, _ start: UInt32 = 0) -> UInt32 {
    var crc = ~start
    for b in d {
        crc ^= UInt32(b)
        for _ in 0..<8 { crc = (crc >> 1) ^ (0xEDB8_8320 & (0 &- (crc & 1))) }
    }
    return ~crc
}

/// Recompute the record's CRC-32 (bytes 0-11 + payload) after editing it.
func resealRecord(_ r: inout [UInt8]) {
    let c = crc32(r[16..<40], crc32(r[0..<12]))
    for i in 0..<4 { r[12 + i] = UInt8((c >> (8 * UInt32(i))) & 0xFF) }
}

struct Frame {
    var id: UInt8, command: UInt8, status: UInt8, payload: [UInt8]
}

func encode(version: UInt8 = 1, id: UInt8, command: UInt8, payload: [UInt8]) -> [UInt8] {
    let n = payload.count
    var v: [UInt8] = [version, id, command, 0, UInt8(n & 0xFF), UInt8(n >> 8)] + payload
    let c = crc16(v)
    v += [UInt8(c & 0xFF), UInt8(c >> 8)]
    return v
}

func decode(_ d: [UInt8]) -> Frame? {
    guard d.count >= 8 else { return nil }
    let n = Int(d[4]) | Int(d[5]) << 8
    guard d.count == 8 + n else { return nil }
    let c = UInt16(d[6 + n]) | UInt16(d[7 + n]) << 8
    guard c == crc16(Array(d[0..<(6 + n)])) else { return nil }
    return Frame(id: d[1], command: d[2], status: d[3], payload: Array(d[6..<(6 + n)]))
}

func hex(_ b: [UInt8]) -> String { b.map { String(format: "%02x", $0) }.joined() }
func le16(_ v: Int) -> [UInt8] { [UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF)] }

// MARK: - BLE client

final class Client: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    let queue = DispatchQueue(label: "ble")
    var central: CBCentralManager!
    var peripheral: CBPeripheral?
    var requestChr: CBCharacteristic?
    var ready = DispatchSemaphore(value: 0)
    var responses: [[UInt8]] = []
    let responseSignal = DispatchSemaphore(value: 0)
    var failure: String?
    var nextId: UInt8 = 1

    func start() { central = CBCentralManager(delegate: self, queue: queue) }

    func fail(_ msg: String) { failure = msg; ready.signal() }

    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        switch c.state {
        case .poweredOn:
            // The Mac is already connected to the pedal (it is a paired keyboard).
            let known = c.retrieveConnectedPeripherals(withServices: [serviceUUID, CBUUID(string: "180A")])
            if let p = known.first(where: { $0.name == "FootPedal" }) {
                attach(p)
            } else {
                c.scanForPeripherals(withServices: [serviceUUID])
                queue.asyncAfter(deadline: .now() + 15) { [weak self] in
                    if self?.peripheral == nil { self?.fail("FootPedal not found over Bluetooth (is it paired and on?)") }
                }
            }
        case .unauthorized: fail("Bluetooth permission was denied for this program (System Settings > Privacy & Security > Bluetooth)")
        case .poweredOff: fail("Bluetooth is turned off")
        case .unsupported: fail("Bluetooth LE is not supported here")
        default: break
        }
    }

    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData: [String: Any], rssi: NSNumber) {
        c.stopScan()
        attach(p)
    }

    func attach(_ p: CBPeripheral) {
        peripheral = p
        p.delegate = self
        central.connect(p)
    }

    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) { p.discoverServices([serviceUUID]) }
    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        fail("connect failed: \(error?.localizedDescription ?? "?")")
    }

    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let s = p.services?.first(where: { $0.uuid == serviceUUID }) else {
            return fail("the configuration service is missing (older firmware, or macOS cached the old GATT table: remove and re-pair FootPedal)")
        }
        p.discoverCharacteristics(nil, for: s)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        requestChr = s.characteristics?.first(where: { $0.uuid == requestUUID })
        guard let resp = s.characteristics?.first(where: { $0.uuid == responseUUID }), requestChr != nil else {
            let found = s.characteristics?.map { $0.uuid.uuidString }.joined(separator: ", ") ?? "none"
            return fail("configuration characteristics missing (found: \(found); error: \(error?.localizedDescription ?? "none"))")
        }
        p.setNotifyValue(true, for: resp)
    }

    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor ch: CBCharacteristic, error: Error?) {
        if let e = error { return fail("subscribing failed: \(e.localizedDescription)") }
        ready.signal()
    }

    func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
        guard let v = ch.value else { return }
        responses.append([UInt8](v))
        responseSignal.signal()
    }

    /// Send one request (resend on timeout) and wait for the matching response.
    func call(_ command: UInt8, _ payload: [UInt8] = [], version: UInt8 = 1) -> Frame? {
        let id = nextId
        nextId = nextId == 255 ? 1 : nextId + 1
        let data = Data(encode(version: version, id: id, command: command, payload: payload))
        for _ in 0..<3 {
            queue.sync { peripheral?.writeValue(data, for: requestChr!, type: .withResponse) }
            let deadline = DispatchTime.now() + 2
            while responseSignal.wait(timeout: deadline) == .success {
                let raw = queue.sync { responses.removeFirst() }
                if let f = decode(raw), f.id == id, f.command == command { return f }
            }
        }
        return nil
    }
}

// MARK: - Checks

var passed = 0, failed = 0
func check(_ name: String, _ ok: Bool, _ detail: String = "") {
    if ok { passed += 1 } else { failed += 1 }
    print("[\(ok ? "PASS" : "FAIL")] \(name)\(detail.isEmpty ? "" : "  (\(detail))")")
}
func pause(_ tag: String) {
    guard let dir = pauseDir else { return }
    print("PAUSE \(tag)")
    fflush(stdout)
    let go = "\(dir)/go-\(tag)"
    let end = Date().addingTimeInterval(60)
    while !FileManager.default.fileExists(atPath: go) && Date() < end { usleep(50_000) }
}

setvbuf(stdout, nil, _IOLBF, 0)  // line-buffered: output survives if the job is stopped
let client = Client()
client.start()
if client.ready.wait(timeout: .now() + 30) == .timedOut { print("ERROR timed out connecting"); exit(2) }
if let f = client.failure { print("ERROR \(f)"); exit(2) }
let mtu = client.queue.sync { client.peripheral!.maximumWriteValueLength(for: .withResponse) }
print("  connected; max write \(mtu) bytes")

func getRecord() -> [UInt8]? {
    var rec: [UInt8] = []
    while true {
        guard let f = client.call(0x03, le16(rec.count)), f.status == 0, f.payload.count >= 4 else { return nil }
        let total = Int(f.payload[0]) | Int(f.payload[1]) << 8
        rec += f.payload[4...]
        if rec.count >= total || f.payload.count == 4 { return rec }
    }
}

func upload(_ rec: [UInt8], chunk: Int) -> UInt8? {
    guard let b = client.call(0x10, le16(rec.count)) else { return nil }
    if b.status != 0 { return b.status }
    var off = 0
    while off < rec.count {
        let part = Array(rec[off..<min(off + chunk, rec.count)])
        guard let w = client.call(0x11, le16(off) + part) else { return nil }
        if w.status != 0 { return w.status }
        off += part.count
    }
    return 0
}

if let f = client.call(0x01), f.status == 0, f.payload.count >= 24 {
    let fw = String(decoding: f.payload[1..<17].prefix { $0 != 0 }, as: UTF8.self)
    let maxPayload = Int(f.payload[20]) | Int(f.payload[21]) << 8
    let caps = Int(f.payload[22]) | Int(f.payload[23]) << 8
    check("GET_DEVICE_INFO over BLE", f.payload[0] == 1 && maxPayload == 56 && caps & 0x4 != 0,
          "firmware \(fw), max payload \(maxPayload), capabilities 0x\(String(caps, radix: 16))")
} else { check("GET_DEVICE_INFO over BLE", false) }

if let s = client.call(0x02), s.status == 0, s.payload.count == 20 {
    check("GET_STATUS over BLE (BLE encrypted and bonded, no staging)", s.payload[3] == 1 && s.payload[4] == 1 && s.payload[13] == 0)
} else { check("GET_STATUS over BLE", false) }

guard let original = getRecord(), original.count == 40 else {
    check("GET_CONFIG over BLE", false)
    print("\n\(passed)/\(passed + failed) checks passed"); exit(1)
}
check("GET_CONFIG over BLE", true, "record \(hex(original))")
print("RECORD \(hex(original))")
fflush(stdout)

check("unknown command -> ERR_UNKNOWN_COMMAND", client.call(0x7E)?.status == 1)
check("RESET without confirmation -> ERR_NOT_CONFIRMED", client.call(0x20, Array("no".utf8))?.status == 11)

// Invalid settings over BLE are rejected with detail and change nothing.
var bad = original
bad[24 + 3] = 0x99  // pedal 2 key -> unsupported
resealRecord(&bad)
let up = upload(bad, chunk: 54)
let v = client.call(0x12)
check("invalid key over BLE -> ERR_INVALID_CONFIG naming UNSUPPORTED_KEY on pedal 2",
      up == 0 && v?.status == 4 && v?.payload == [0, 4, 1], "\(v.map { "\($0.status) \($0.payload)" } ?? "no response")")

// Staging session left open for the cross-channel BUSY check.
check("BLE opens a staging session", client.call(0x10, le16(40))?.status == 0)
pause("staging")
_ = client.call(0x14)  // abort

// A real update over BLE, in 13-byte chunks: pedal 1 -> Ctrl (harmless modifier).
var updated = original
updated[16 + 1] = 1; updated[16 + 2] = 0; updated[16 + 3] = 0xE0; updated[16 + 4] = 0; updated[16 + 5] = 0; updated[16 + 6] = 0
resealRecord(&updated)
let u = upload(updated, chunk: 13)
let val = client.call(0x12)
let commit = client.call(0x13)
let back = getRecord()
check("update over BLE commits and reads back", u == 0 && val?.status == 0 && commit?.status == 0 &&
      back.map { Array($0[16...]) } == Array(updated[16...]),
      "commit \(commit.map { "status \($0.status) save \($0.payload.first ?? 255)" } ?? "none")")
pause("updated")

// Restore the original settings.
let r = upload(original, chunk: 54)
let rv = client.call(0x12)
let rc = client.call(0x13)
let restored = getRecord()
check("original settings restored over BLE", r == 0 && rv?.status == 0 && rc?.status == 0 &&
      restored.map { Array($0[16...]) } == Array(original[16...]))

print("\n\(passed)/\(passed + failed) checks passed")
exit(failed == 0 ? 0 : 1)
