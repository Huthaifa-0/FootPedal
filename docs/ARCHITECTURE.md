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
| Pedal input | `src/inputs/pedal_input.{h,cpp}` | No (reads pins) |
