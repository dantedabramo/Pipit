# Wiring

> [!WARNING]
> **Never plug a cable into Walter's own USB while the battery is connected.** It feeds 5 V straight to the battery wires, which can start a fire. Unplug the battery first, every time.

Everything connects to one side of the Walter board, the side with VIN. Solder one part, test it with `PartsTest.ino`, then add the next.

![The full circuit](../images/blueprint/circuit.png)

## Power

1. Charger **BAT** to Walter **VIN**. Charger **GND** to Walter **GND**.
2. Solder the two 10 µF capacitors across Walter's VIN and GND, right at the pins.
3. Plug the battery into the charger last. Check that its red wire meets the **+** mark.
4. Leave the charger on its slow setting (100 mA). A full charge takes about 5 to 6 hours.

## Pin table

Hold Walter with its USB at the top and the parts facing you. These pins are the right-hand row in the maker's [pin drawing](https://www.quickspot.io/datasheet/walter_datasheet.pdf).

| Walter pin | Goes to |
|---|---|
| IO4 | Motion sensor VCC |
| IO5 | Motion sensor SDA |
| IO6 | Motion sensor SCL |
| IO7 | Motion sensor INT1 (or I1) |
| IO15 | 220 Ω resistor, then the light's red leg |
| IO16 | 220 Ω resistor, then the light's green leg |
| IO17 | 220 Ω resistor, then the light's blue leg |
| IO18 | 1 kΩ resistor, then the buzzer's transistor |
| IO8 | 1 kΩ resistor, then the motor's transistor |
| IO9 | Button, one leg |
| 3V3 OUT | Buzzer + and motor + |
| VIN | Charger BAT |
| GND | Charger GND, motion sensor GND, the light's longest leg, the button's diagonal leg, both transistors' E |

The motion sensor gets its power from IO4 on purpose. That keeps it awake while the rest sleeps.

## Buzzer and vibration motor

Both need more current than a pin should give, so a transistor switches each one. Build this circuit twice: once for the buzzer on **IO18**, once for the motor on **IO8**.

1. Hold the 2N3904 with its flat face toward you, legs down. The legs are **E, B, C** from left to right.
2. **E** to GND.
3. **B** to one end of the 1 kΩ resistor. Its other end goes to IO18 or IO8.
4. **C** to the **−** leg of the buzzer, or either wire of the motor.
5. The buzzer's **+** leg, or the motor's other wire, to **3V3 OUT**.
6. Put the diode across the buzzer's or motor's two wires, with its **stripe on the 3V3 OUT side**. Backwards, it shorts the power.

Other transistors can have their legs in a different order.

## Antennas

Press each plug straight down until it clicks. Always connect the LTE antenna before you power the tracker.

| Socket on Walter | Antenna |
|---|---|
| GNSS | GPS antenna, FXP611 (nearly square) |
| LTE | Cell antenna, FXUB63 (long) |

To print the circuit, use the [blueprint](Pipit_blueprint_white_paper.pdf).
