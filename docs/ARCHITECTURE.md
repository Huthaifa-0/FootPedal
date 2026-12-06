# Firmware architecture

```text
Switches -> Pedal input (debounce) -> Mapping engine -> Input state (ownership)
         -> Output manager -> USB HID | BLE HOGP (one active transport)
```

The rule that matters most: the firmware, not the desktop app, owns the
mappings and generates the keyboard and mouse input.

## Source layout

The Arduino build compiles the sketch's root folder plus everything under
`src/`, recursively. Other subfolders next to the `.ino` file are **not**
compiled. So the module folders from the build guide (`inputs/`, `actions/`,
`output/`, `transports/`, `storage/`, `protocol/`, `config/`) live under
`firmware/FootPedal/src/`.

## Host-testable logic

Logic that doesn't need hardware, such as the debouncer and (later) the mapping
engine and config validation, goes in headers or source files that don't
include `Arduino.h`. `tests/firmware/` builds and tests that code with the
host compiler. The Arduino-specific wrappers (pin reads, `millis()`, USB/BLE)
stay thin.

## Modules so far

| Module | Files | Hardware-independent |
|---|---|---|
| Debouncer | `src/inputs/debouncer.h` | Yes |
| Pedal input | `src/inputs/pedal_input.{h,cpp}` | No (reads pins); header is Arduino-free |
| HID usage codes | `src/actions/hid_codes.h` | Yes |
| Action model | `src/actions/action_types.h` | Yes |
| Mapping engine | `src/actions/mapping_engine.{h,cpp}` | Yes |
| Input state (ownership) | `src/output/input_state.{h,cpp}` | Yes |
| Config types, defaults, validation | `src/config/*` | Yes |
| Output manager | `src/output/output_manager.{h,cpp}` | Yes |
| Transport interface | `src/transports/hid_transport.h` | Yes |
| USB HID transport | `src/transports/usb_hid.{h,cpp}` | No (TinyUSB) |
| BLE HID transport | `src/transports/ble_hid.{h,cpp}` | No (Bluefruit) |
| Connection manager | `src/transports/connection_manager.{h,cpp}` | Yes |
| Config record codec | `src/storage/config_codec.{h,cpp}` | Yes |
| Two-slot config store | `src/storage/config_store.{h,cpp}` | Yes |
| Flash slot I/O | `src/storage/flash_slot_io.{h,cpp}` | No (InternalFS) |
| Protocol framing (COBS, CRC-16) | `src/protocol/frame.{h,cpp}` | Yes |
| Configuration protocol engine | `src/protocol/config_protocol.{h,cpp}` | Yes |
| Serial protocol channel | `src/protocol/serial_channel.{h,cpp}` | Yes |
| BLE configuration service | `src/transports/ble_config.{h,cpp}` | No (Bluefruit) |

## Action model (v1)

Each pedal has one `PedalMapping { enabled, Action }`. An `Action` is one of:

| Type | Fields used | Behaviour |
|---|---|---|
| `None` | none | Does nothing |
| `Keyboard` | `modifiers` (bitmask), `key` (HID usage or 0) | Held while the pedal is held |
| `MouseButton` | `mouseButton` (exactly one bit) | Held while the pedal is held |
| `Scroll` | `scrollVertical`, `scrollHorizontal` (±10 max) | One discrete step per press, never repeats |

Keys are HID usage codes (physical positions), not characters. The supported
keys are A (0x04) through F24 (0x73), plus the eight modifier usages
0xE0 to 0xE7. A modifier usage given as `key` is reported through the modifier
byte, so "Shift as a key" and "Shift as a modifier bit" are the same key.

Fields that don't belong to the action type must be zero. Validation also
checks pedals that are disabled, so a stored config is always well-formed.

**Default mappings:** Pedal 1 is Left Shift, Pedal 2 is Left Ctrl, and Pedal 3
is Left Alt (Option on a Mac).

## Ownership

`InputState` records, for every modifier, key slot and mouse button, a bitmask
of the pedals that hold it. When a pedal is released, that pedal's bit is
cleared everywhere. This works whatever the pedal's current mapping is, so
changing the config while a pedal is held can't leave a key stuck. A key or
button is reported as down while any owner remains. `clearAll()` releases
everything; it's used when the transport changes or disconnects.

The keyboard report holds up to 6 keys besides the modifiers. Three pedals with
one key each can never fill it.

Scroll steps add up until a transport takes them (`takeScroll`), and then reset
to zero. The total is clamped to ±127.

## Output manager

`OutputManager` sends the logical state to exactly one `HidTransport`.

- **Based on state, not events.** It compares the current `InputState` with
  what the host was last sent, and sends only what differs. This means it
  never repeats a key-down, and if a send fails it retries on the next
  `update()`.
- **One report per `update()`, keyboard first.** A modifier reaches the host
  before a click. Keyboard and mouse share one USB endpoint, which is busy for
  one poll interval after each send.
- **Scroll** steps add up until they can be sent. Each mouse report carries
  them once.
- **Every session starts with neutral reports**: at boot, after
  `transportLost()`, and after `setTransport()`.
- **`setTransport(new)`** follows the safe-switch order: send neutral reports
  to the old transport if it still accepts them, clear all held state, then
  start the new transport from neutral.
- **`transportLost()`** (for example a USB unmount) clears all held state
  straight away. Pedals that are still held physically are **not** pressed
  again when the host returns; the user presses again. This avoids a key
  going down on its own after a reconnect.

## USB HID

The Seeed core builds TinyUSB with `CFG_TUD_HID = 1`, which allows only one
HID interface. Keyboard and mouse therefore share a single interface and are
told apart by report ID:

| Report ID | Collection | Layout |
|---|---|---|
| 1 | Keyboard | modifiers, reserved byte, 6 keys (TinyUSB `TUD_HID_REPORT_DESC_KEYBOARD`) |
| 2 | Mouse | 5 buttons, X, Y, wheel, AC Pan (`TUD_HID_REPORT_DESC_MOUSE`) |
| 3 | *reserved* | Vendor configuration channel (Milestone 7) |

What follows from this:
- There's no BIOS boot-protocol keyboard. That doesn't matter for v1, which
  only targets desktop operating systems.
- macOS lists the device once, with Keyboard, Mouse and Pointer usages. Windows
  creates one HID device per top-level collection.

Other settings:
- The poll interval is 1 ms.
- The USB product string is `FootPedal`. The VID:PID is still Seeed's default
  0x2886:0x8044, and a dedicated PID is needed before release.
- `begin()` runs first in `setup()`, and forces re-enumeration if the host had
  already enumerated the device.
- `ready()` means mounted, not suspended, and the endpoint is free. While the
  host is asleep, reports wait (there's no remote wakeup yet).
- `hostMounted()` is the signal that a host is present. USB power on its own
  doesn't count.

## Serial self-test (diagnostics builds)

The serial port begins in text mode. A `0x00` byte switches it to binary
configuration-protocol mode until the connection closes. All diagnostics output
goes through `diag()`, which prints nothing in protocol mode, so text never
gets mixed into frames. Production builds are always in protocol mode.

In text mode, these one-byte commands arrive over USB serial and are handled
one per loop pass:

| Command | Effect |
|---|---|
| `a` / `b` / `c` | Press pedal 1 / 2 / 3 |
| `A` / `B` / `C` | Release pedal 1 / 2 / 3 |
| `n` / `N` | Treat the USB host as absent (forces BLE fallback) / back to normal |
| `X` | Clear all BLE bonds and reboot (hosts must pair again) |
| `T` / `K` / `D` | Save and apply: bring-up mapping (Shift / left click / scroll down), self-test mapping (Ctrl / Shift / none), defaults |
| `Z` | Corrupt the active storage slot (recovery test; takes effect at the next boot) |
| `R` | Reboot |
| `?` | Print the status banner |

Simulated presses go through the same mapping, output and USB path as real
ones. When the serial connection drops (DTR falls), every simulated hold is
released and USB detection returns to normal. `tools/usb_selftest.py` uses these commands.

## Connection manager (USB priority, BLE fallback)

`ConnectionManager::update(now, usbHostMounted, bleHostReady)` returns the one
active transport:

| Condition | Active |
|---|---|
| USB host mounted continuously for 250 ms | USB |
| Otherwise, BLE host connected **and** encrypted | BLE |
| Otherwise | none |

- **Leaving a transport is immediate.** USB unmounting or BLE disconnecting
  means that host is gone, so there's no reason to hold on to it.
- **Switching to USB waits 250 ms**, so a noisy insertion can't flap between
  transports. Unit tests confirm USB toggling every 100 ms never selects USB.
- **Switching to BLE is immediate.** "Secured" is already a late, stable
  signal.
- **USB power alone never counts as a host.** Only `mounted()` (enumerated and
  configured) does, so a charger leaves BLE active.

The sketch calls `output.setTransport()` whenever the choice changes. That
gives the safe switch:
1. all-released reports on the old transport (if it still accepts them),
2. clear every held key and button,
3. start the new transport from neutral.

Pedals still held physically aren't pressed again on the new transport.

BLE stays advertising and connected while USB is active. The two coexist
(see BLE_SPIKE.md), and only the active transport ever gets reports, so there's
no duplicate output.

## On-device configuration storage

The board's flash is the source of truth for mappings. At boot,
`ConfigStore::load()` reads both slots and uses the newest valid one. If
neither is valid, it uses `defaultConfig()` and writes nothing, to avoid
needless flash wear. A missing or corrupt store never stops the device from
working as a keyboard and mouse.

### Record format 1 (40 bytes, little-endian)

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Magic `FPCF` |
| 4 | 1 | Record format version (1) |
| 5 | 1 | Config schema version (`kConfigSchemaVersion` = 1) |
| 6 | 2 | Payload length (24) |
| 8 | 4 | Sequence number. Higher is newer; compared wrap-safely as `int32(a-b) > 0` |
| 12 | 4 | CRC-32 (IEEE 802.3, reflected 0xEDB88320) over bytes 0–11 plus the payload |
| 16 | 24 | 3 pedals × 8 bytes: `enabled, type, modifiers, key, mouseButton, scrollV (int8), scrollH (int8), reserved=0` |

A record is used only if it passes every check: length, magic, format
version, payload length, CRC, schema version, then `validateConfig()`. A
record with an intact CRC but invalid contents is rejected too
(`INVALID_CONFIG`).

### Save (`ConfigStore::save`)

1. Validate. An invalid config is rejected and nothing is written.
2. If the config is identical to the active one, return `UNCHANGED` without
   writing.
3. Write the record, with sequence + 1, to the slot that does **not** hold the
   active config. That keeps the last known-good config untouched.
4. Read the slot back and decode it. Only a record that verifies becomes
   active. A failed write or verify leaves the active config unchanged, and the
   next save tries the same slot again.

A save that's interrupted (power lost, torn write) leaves a slot that fails its
length or CRC check. The next boot skips it and loads the other slot.

The mapping engine picks up a new config straight away. That's safe while
pedals are held, because releases are tracked by ownership.

### Flash layout

Slots are files in the core's internal LittleFS (`InternalFS`, 28 KB at
0xED000, which also holds Bluefruit's BLE bonds): `/footpedal/config0.bin` and
`/footpedal/config1.bin`. This library's `FILE_O_WRITE` appends, so a slot is
removed and then rewritten. Only the inactive slot is ever rewritten. LittleFS
handles wear levelling, and a save writes about 40 bytes.

### Reset

`ConfigStore::resetToDefaults()` saves `defaultConfig()` through the same
verified path. BLE bonds are separate and aren't touched. For now the only way
to trigger a reset is the diagnostics command `D`. The configuration protocol
(Milestone 7) adds `RESET_CONFIG`. There's no physical reset sequence, so a
pedal press can never erase the configuration.

## Configuration protocol

The full spec is in docs/CONFIGURATION_PROTOCOL.md.

`ProtocolEngine` does the work, independent of any transport. It handles
device info and status, chunked reads of the active record, staged
BEGIN/WRITE/VALIDATE/COMMIT updates, ABORT, a 30 s staging timeout, RESET and
CLEAR_BONDS (each needing its confirmation word), and a retry cache that
replays the last response for a repeated request ID.

- **Saving and applying.** Commits go through the same verified two-slot
  `ConfigStore` save. The engine reaches the rest of the device through
  `ProtocolHooks`: it applies a new mapping and clears bonds through them, and
  reads live status the same way.
- **The serial channel.** `SerialConfigChannel` turns the byte stream into
  0x00-delimited COBS frames and writes back the responses. The sketch gives it
  at most 128 bytes per loop pass, so pedal handling never waits long.
- **Disconnects.** A closed serial connection (DTR drops) discards any staged
  update.
- **BLE channel.** `BleConfigService` is an encrypted GATT service with
  request and response characteristics. It has its own `ProtocolEngine` (56-byte
  payloads). Both engines share a `StagingLock`, so only one channel can stage
  an update at a time; the other gets `ERR_BUSY`.
- **BLE setup order.** `beginStack()` (Bluefruit with MTU up to 247, and
  Device Information), then the config service, then `beginHid()`, then
  `startAdvertising()`. The config UUID goes in the scan response.
- **Why serial, not vendor HID.** The USB transport is the CDC serial port
  rather than a vendor HID collection. On macOS, opening the shared HID
  interface, which contains the keyboard, would require the Input Monitoring
  permission. The protocol doc gives the full reasoning.

## Firmware m8 additions

### Pedals held at power-up

`PedalInput::begin()` samples the pins after the pull-ups settle. A pedal that
is already down is ignored until it has been released once: it reports no
press, no release, and `pressed()` stays false. So a held foot, or a jammed or
shorted switch, can never hold a key down from power-up. `heldAtStartMask()`
exposes the power-up state for the pairing gesture.

### Bluetooth pairing window and trusted computers

The rules live in `PairingPolicy` (`src/transports/pairing_policy.*`), which is
tested on the host.

- **Opening the window (2 minutes):** hold pedals 1 and 3 at power-up, send
  `OPEN_PAIRING_WINDOW` over the protocol (`footpedal pair`), or power up for
  the first time with no bonds stored. A successful pairing closes it.
- **Trust:** a link is trusted once it's encrypted, and either it re-encrypted
  with stored keys (no new pairing on this connection) or it paired while the
  window was open.
- **Rejection:** a pairing completed outside the window is rejected.
  `removeBondKey()` deletes it, and the link is disconnected.
- **Event source:** `BleHidTransport` feeds the policy from Bluefruit's raw
  event hook (`SEC_PARAMS_REQUEST`, `AUTH_STATUS`, `CONN_SEC_UPDATE`),
  in the order the stack processes them. So a fresh pairing is never trusted,
  even briefly.
- **What trust gates:** `hostReady()` (keystrokes) and the configuration
  service both require trust.
- **Advertising:** it is discoverable only while the window is open, and
  connectable for bonded computers the rest of the time.

### GATT Service Changed

`GattPeerTable` (`src/transports/gatt_peers.*`) is stored in
`/footpedal/gatt_peers.bin`. It remembers which layout version each bonded
computer last saw, keyed by identity address, for up to 8 computers. When a
trusted computer reconnects with an older version, the firmware sends
`sd_ble_gatts_service_changed(conn, 0x0001, 0xFFFF)` once. Computers that pair
fresh are recorded without being notified.

### USB remote wakeup

`HidTransport::requestWake()` is called by `OutputManager` when a press or
scroll is waiting and the transport isn't ready. Releases and neutral
start-of-session reports never call it.
`UsbHidTransport` sends `TinyUSBDevice.remoteWakeup()` only while the host is
suspended, at most once a second. The host has to allow wake-up for the device
first.

### Diagnostics off by default

`FOOTPEDAL_DIAGNOSTICS` now defaults to 0. Use `tools/build_firmware.sh
--diagnostics` for development builds. The production binary contains none of
the self-test code (checked with `nm` and `strings`). A new diagnostics command,
`W`, opens the pairing window.

## Configurator UI (design)

The UI follows Lea's Figma file "FootPedal · UI - Components" (page "FootPedal ·
Editable UI", frames 4:8, 4:72, 4:150 and 4:227).

- **Tokens:** the Figma variables are the CSS custom properties `--fp-*` in
  `app/ui/styles.css`, and the type scale is Title, Heading, Body, Small and
  Mono.
- **Assets:** the pedal outline, the state rings and the status lights are the
  design's own SVG exports, in `app/ui/assets/`.
- **One screen:** the header with connection status, three pedal rows (chip,
  "Held"), the illustration (marker states held, selected and idle), Recent
  input, and Reset / Undo / Save.
- **Dialogs:** Assign (extended with every action type), Settings (not in the
  design) and Confirm.
- **Fonts:** Inter (300/400/600) and Roboto Mono (400), Latin subset, are
  bundled in `app/ui/fonts/` under the SIL Open Font License, with the licence
  files alongside.
- **Connection:** the backend connects over USB first. With no USB FootPedal,
  it searches over Bluetooth (`footpedal-core` feature `ble`, using
  `btleplug`), at most every 10 s. It first asks the system for
  already-connected devices, because a paired pedal no longer advertises.
  Device work runs on a blocking thread, never the window's main thread.
  `Info.plist` declares Bluetooth use for macOS.
- **Test mode:** the "Test without sending keys" switch renews a 30-second
  lease on the FootPedal every 10 s (`SET_TEST_MODE`).
