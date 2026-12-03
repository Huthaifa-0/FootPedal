# Hardware

## Board

Seeed Studio XIAO nRF52840, the standard board (not the Sense model).

## Switch wiring

Each pedal is a normally-open momentary switch between an input pin and GND.
The firmware uses the internal pull-ups (`INPUT_PULLUP`), so an open switch
reads HIGH and a pressed switch reads LOW. No external resistors are needed.

| Pedal | XIAO pin | Other terminal |
|---|---|---|
| Pedal 1 | D0 | GND |
| Pedal 2 | D1 | GND |
| Pedal 3 | D2 | GND |

```text
XIAO D0 ----[ normally-open switch ]---- GND
XIAO D1 ----[ normally-open switch ]---- GND
XIAO D2 ----[ normally-open switch ]---- GND
```

Before the switches are wired, you can test by briefly connecting D0, D1 or D2
to GND with a jumper wire. Never connect an input pin to 3.3 V or 5 V.

## Battery

Not connected yet. Don't add a battery until USB and BLE HID are stable
(Milestone 9). Before connecting one, check the battery pads, polarity, and
charge current against Seeed's documentation for your exact board revision.
