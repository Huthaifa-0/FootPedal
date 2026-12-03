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
