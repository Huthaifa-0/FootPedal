# FootPedal configuration protocol, version 1

The protocol the optional configurator uses to read and change the mappings
stored on the device. The device works fully without it.

Status: implemented over **USB serial** and **BLE GATT** (Milestone 7).

## 1. Transports

### 1.1 USB: the CDC serial port (decision)

The guide planned a vendor-defined HID interface. The Seeed core allows only
**one** HID interface (`CFG_TUD_HID = 1`), so a vendor collection would have to
share the device with the keyboard. On macOS, opening any HID device that
contains a keyboard requires the **Input Monitoring** permission. That would
mean a system prompt and a trip to System Settings for every configurator user.
The USB CDC serial port needs no permission on macOS, and no driver on Windows
10 or 11. On Linux the user needs to be in the `dialout` group or have a udev
rule. So the protocol runs over the serial port that is already present.

**Serial modes:**

| Build | At connect | Protocol mode |
|---|---|---|
| Production (`FOOTPEDAL_DIAGNOSTICS=0`) | protocol mode | always |
| Diagnostics (`FOOTPEDAL_DIAGNOSTICS=1`) | text mode: banner, logs, one-byte self-test commands | entered when the host sends a `0x00` byte; left when the serial connection closes (DTR drops) |

In protocol mode the device sends nothing except response frames.

**Host connection sequence:**
1. Open the port. Assert DTR. The baud rate is ignored over USB.
2. Send a single `0x00` byte.
3. Wait about 100 ms, then discard any input received so far, such as a
   diagnostics banner.
4. Send requests.

### 1.2 BLE GATT

| Item | Value |
|---|---|
| Service | `29500001-f640-4b49-a5af-94a62380ec9d`, listed in the scan response |
| Request characteristic | `29500002-…`: write with response, **encrypted link required** |
| Response characteristic | `29500003-…`: notify, **encrypted link required** |
| Framing | one frame per write or notification, no COBS |
| Max payload | 56 bytes (`GET_DEVICE_INFO` reports it), so a frame is at most 64 bytes |
| ATT MTU | the device offers 247 and needs at least 67; macOS negotiated a 512-byte write length |

**Security:** both characteristics need an encrypted link, and the firmware
also requires the computer to be **trusted**: either it was bonded earlier, or
it paired while the pairing window was open (see `pairing_policy.h`). Requests
from any other link are dropped without an answer. "Just Works" pairing
doesn't prove who is pairing, so being encrypted isn't enough on its own.

**Mailbox:** the device handles one request at a time. A request that arrives
before the previous response has gone out is dropped, and the host's resend
after its timeout recovers it. The retry cache makes the resend safe.

**One update at a time:** if a response wouldn't fit the link's MTU, the
device sends a short `ERR_UNSUPPORTED` frame instead. USB and BLE each have
their own engine, but only one of them can hold a staging session: a
`BEGIN_CONFIG` on the other gets `ERR_BUSY`. If the BLE link drops, any update
staged over it is discarded.

**Hosts cache the GATT table.** Since firmware m8, the firmware handles this
itself. Each bonded computer that last saw an older layout
(`kGattLayoutVersion`) gets a GATT Service Changed indication once, when it
reconnects. The rest of this paragraph is the history, and the fallback.
 macOS caches a bonded device's services. After
a firmware update that adds or moves services, macOS kept the old table: it
listed the new service, but refused access to its characteristics with
`CBErrorUUIDNotAllowed` ("The specified UUID is not allowed for this
operation"). Forgetting the device in Bluetooth settings and pairing again
fixes this. Until the firmware sends a GATT *Service Changed* indication, which
is still to do, release notes must tell users to re-pair after a firmware
update that changes services. The attribute order should also stay stable.

**macOS test client:** macOS kills a program that uses Bluetooth unless the
process responsible for it declares `NSBluetoothAlwaysUsageDescription`. A
tool started from a terminal is attributed to that terminal, or to the tool
that launched it. `tools/ble_config_client.swift` therefore embeds its own
Info.plist, and `tools/ble_config_selftest.py` starts it as a separate
`launchctl submit` job. In this environment `open` never launched an app
bundle at all. The configurator app will declare the usage in its own bundle.

## 2. Framing (serial)

Each frame is **COBS**-encoded (Consistent Overhead Byte Stuffing) and ends
with a single `0x00` byte. A receiver collects bytes up to `0x00`, decodes
them, and then checks the frame. If an encoded frame grows past 300 bytes,
the receiver discards bytes until the next `0x00`.

## 3. Frame layout (after COBS decoding)

All multi-byte fields are little-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | `version`: protocol version, currently 1 |
| 1 | 1 | `request_id`: chosen by the host, echoed in the response |
| 2 | 1 | `command` (see §4), echoed in the response |
| 3 | 1 | `status`: 0 in requests, a status code (§5) in responses |
| 4 | 2 | `length`: payload length, 0 to 256 |
| 6 | `length` | payload |
| 6+`length` | 2 | CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over bytes `0 … 5+length` |

A frame is rejected unless its size equals `8 + length`, `length` ≤ 256, and
the CRC matches. A rejected frame gets the reply `ERR_BAD_FRAME`, with
`request_id` 0 and `command` 0.

**Request IDs and retries:** the device remembers the last request it
processed. If the next request has the same `request_id` and `command`, the
device replays the stored response without running the command again. That
makes a retry after a lost response safe, even for `COMMIT_CONFIG`. A host
should use a new `request_id` for each new request, counting up and wrapping.

**Timeouts:** a host should wait 1 s for a response, then resend the same
frame. After 3 attempts it should report the device as not responding.
`COMMIT_CONFIG` and `RESET_CONFIG` write to flash and may take up to about
100 ms.

## 4. Commands

| Code | Command | Request payload | Response payload (on `OK`) |
|---|---|---|---|
| 0x01 | `GET_DEVICE_INFO` | none | see §4.1 |
| 0x02 | `GET_STATUS` | none | see §4.2 |
| 0x03 | `GET_CONFIG` | `offset` u16 | `total` u16, `offset` u16, record bytes |
| 0x10 | `BEGIN_CONFIG` | `total` u16 (must be 40) | none |
| 0x11 | `WRITE_CONFIG` | `offset` u16, data bytes | `received` u16 |
| 0x12 | `VALIDATE_CONFIG` | none | none (errors: §4.3) |
| 0x13 | `COMMIT_CONFIG` | none | `save_status` u8, `slot` u8, `sequence` u32 |
| 0x14 | `ABORT_CONFIG` | none | none |
| 0x20 | `RESET_CONFIG` | ASCII `RESET` (confirmation) | same as `COMMIT_CONFIG` |
| 0x21 | `CLEAR_BONDS` | ASCII `CLEAR` (confirmation) | none |
| 0x22 | `OPEN_PAIRING_WINDOW` | none | `seconds` u16: how long a new Bluetooth computer may pair (since firmware m8) |
| 0x23 | `SET_TEST_MODE` | `on` u8 (0 or 1) | `on` u8, `lease_seconds` u8 (30). While on, the pedals send nothing to the computer. It is a lease: the host must send `on=1` again within 30 s, or it switches itself off. It also switches off when this channel closes. Entering it releases anything held; leaving it never presses again a pedal that happens to be held (since firmware m8) |

The configuration bytes use the **storage record format 1** (40 bytes) from
`docs/ARCHITECTURE.md` (magic, versions, length, sequence, CRC-32, and three
8-byte pedal entries). The host builds the whole record, including its CRC-32.
The device ignores the record's sequence field on write and assigns its own.
`GET_CONFIG` returns the active record. Its sequence is 0 when the defaults
are in use and nothing is stored.

### 4.1 `GET_DEVICE_INFO` response (26 bytes)

| Size | Field |
|---|---|
| 1 | protocol version (1) |
| 16 | firmware revision, ASCII, padded with zeros |
| 1 | pedal count (3) |
| 1 | config record format (1) |
| 1 | config schema version (1) |
| 2 | maximum payload per frame on this transport |
| 2 | capability bits: 0 = USB HID, 1 = BLE HID, 2 = BLE configuration, 3 = battery reporting |
| 2 | reserved (0) |

### 4.2 `GET_STATUS` response (24 bytes; 23 before firmware m9, 20 before m8)

| Size | Field |
|---|---|
| 1 | active output transport: 0 = none, 1 = USB, 2 = BLE |
| 1 | USB host mounted (0 or 1) |
| 1 | BLE connected |
| 1 | BLE encrypted ("secured") |
| 1 | BLE bonded |
| 1 | config loaded from flash (0 means the defaults are in use) |
| 1 | active storage slot (0xFF = none) |
| 4 | active sequence number |
| 1 | slot 0 status at boot (storage `RecordStatus`) |
| 1 | slot 1 status at boot |
| 1 | staging state: 0 = idle, 1 = receiving, 2 = validated |
| 1 | pedals pressed right now (bit 0 = pedal 1) |
| 1 | battery percent (0xFF = unknown) |
| 4 | uptime in ms |
| 2 | seconds left in the Bluetooth pairing window (0 = closed). Added in m8; hosts must accept 20-byte responses from older firmware |
| 1 | test mode on (1) or off (0). Added in m8 |
| 1 | Bluetooth switched off by the power switch on D3 (1) or on (0). Added in m9; hosts must accept 20- and 23-byte responses |

### 4.3 Update flow

```text
BEGIN_CONFIG(total=40)
WRITE_CONFIG(offset=0, …)   repeated; offsets must be consecutive
VALIDATE_CONFIG             -> OK, or ERR_INVALID_CONFIG with detail
COMMIT_CONFIG               -> saved to flash and applied straight away
```

- `WRITE_CONFIG` must continue exactly where the previous write ended, and
  must not go past `total`. Otherwise the device returns `ERR_BAD_OFFSET`. The
  staged bytes are kept, so the host can resend the right chunk.
- Writing after a successful `VALIDATE_CONFIG` returns the session to
  "receiving", so the data must be validated again.
- `VALIDATE_CONFIG` before all bytes have arrived returns `ERR_BAD_STATE`. If
  validation fails, it returns `ERR_INVALID_CONFIG` with a 3-byte payload:
  `record_status` u8 (storage `RecordStatus`, e.g. 5 = BAD_CRC),
  `config_error` u8 (`ConfigError`), and `pedal_index` u8.
- `COMMIT_CONFIG` works only after a successful `VALIDATE_CONFIG` with no
  writes since. Otherwise it returns `ERR_BAD_STATE`. It saves through the
  verified two-slot store and then applies the mapping. A storage failure
  returns `ERR_STORAGE` with `save_status`, and the previous configuration
  stays active and stored. Saving a configuration identical to the active one
  reports `save_status` = 1 (UNCHANGED) and writes nothing.
- `ABORT_CONFIG` discards the staged data at any point. It always returns OK.
- A staging session left idle for **30 s** is discarded automatically. So is
  one left open when the serial connection closes.
- At no point can a validation failure, abort, timeout or disconnect change
  the active configuration.

`RESET_CONFIG` and `CLEAR_BONDS` need their confirmation word as the exact
payload. Anything else returns `ERR_NOT_CONFIRMED`. The configurator must ask
the user to confirm before sending either one. `RESET_CONFIG` also discards
any staging session. `CLEAR_BONDS` removes the stored BLE bonds; a host that
is connected stays connected until it disconnects. Neither command ever
touches the other's data.

## 5. Status codes

| Code | Name | Meaning |
|---|---|---|
| 0 | `OK` | Success |
| 1 | `ERR_UNKNOWN_COMMAND` | Command code not recognised |
| 2 | `ERR_BAD_LENGTH` | Payload length wrong for this command |
| 3 | `ERR_BAD_VERSION` | Unsupported protocol version |
| 4 | `ERR_INVALID_CONFIG` | Staged configuration failed validation |
| 5 | `ERR_STORAGE` | Flash write or verify failed (the old configuration is kept) |
| 6 | `ERR_BUSY` | The other channel (USB or BLE) holds the staging session |
| 7 | `ERR_NOT_CONNECTED` | Reserved |
| 8 | `ERR_UNSUPPORTED` | Recognised but unsupported here (for example, an unknown `total`) |
| 9 | `ERR_BAD_STATE` | Command not allowed in the current staging state |
| 10 | `ERR_BAD_OFFSET` | Write offset not consecutive, or past `total` |
| 11 | `ERR_NOT_CONFIRMED` | Confirmation word missing or wrong |
| 12 | `ERR_BAD_FRAME` | COBS, length or CRC error in the request frame |

A configurator should explain these to users in plain language, not show the
numbers.

## 6. Example

The host reads the device info using `request_id` 7. Before COBS encoding:

```text
request : 01 07 01 00 00 00 <crc16 lo> <crc16 hi>
response: 01 07 01 00 1A 00 <26 payload bytes> <crc16 lo> <crc16 hi>
```

The reference implementations are `firmware/FootPedal/src/protocol/` (device)
and `tools/footpedal-cli/` (host).
