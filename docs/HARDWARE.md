# Hardware

## Board

Seeed Studio XIAO nRF52840, the standard board (not the Sense model).

## Switch wiring

Each pedal is a normally-open momentary switch between an input pin and GND.
The firmware uses the internal pull-ups (`INPUT_PULLUP`), so an open switch
reads HIGH and a pressed switch reads LOW. No external resistors are needed.

| Pedal | XIAO pin | Other terminal |
|---|---|---|
| Pedal 1 | D2 | GND |
| Pedal 2 | D0 | GND |
| Pedal 3 | D1 | GND |

```text
XIAO D2 ----[ pedal 1 switch, normally open ]---- GND
XIAO D0 ----[ pedal 2 switch, normally open ]---- GND
XIAO D1 ----[ pedal 3 switch, normally open ]---- GND
```

### Pad locations

Hold the board with the USB-C port at the top and the components facing you:

```text
            [USB-C]
   D0  o               o  5V    <- never touch an input pin to this
   D1  o               o  GND   <- second from the top, right side
   D2  o               o  3V3   <- never touch an input pin to this
   D3  o               o  D10
   D4  o               o  D9
   D5  o               o  D8
   D6  o               o  D7
```

Before the switches are wired, you can test by briefly connecting D0, D1 or D2
to GND with a jumper wire. Never connect an input pin to 3.3 V or 5 V. The 5V
pad sits right next to GND, so a slipping wire can easily touch it.

Holding wires against the bare pads by hand gives unreliable contact. Solder
header pins or short wires to D0, D1, D2 and GND before testing seriously.

## Pairing gesture

To let a new computer pair over Bluetooth, hold **pedals 1 and 3** while
powering the FootPedal up. That opens the pairing window for 2 minutes.
Pedals held at power-up are ignored until released, so the gesture sends no
keys.

## Battery

Not connected yet. Don't add a battery until USB and BLE HID are stable
(Milestone 9). Before connecting one, check the battery pads, polarity, and
charge current against Seeed's documentation for your exact board revision.
