# Parts

Order the SIM, the Walter board and the two antennas first. Test those before you buy the rest.

| # | Part | Qty | What it does |
|---|---|---|---|
| 1 | [QuickSpot Walter board, P000000100](https://www.digikey.com/short/0p9qb2df) | 1 | The brain, GPS, cell and Bluetooth |
| 2 | Hologram Hyper eUICC IoT SIM Card, nano size | 1 | Mobile data |
| 3 | [LTE antenna, Taoglas FXUB63.07.0150C](https://www.digikey.ca/en/products/detail/taoglas-limited/FXUB63-07-0150C/4965532) | 1 | Cell signal |
| 4 | [GPS antenna, Taoglas FXP611.07.0092C](https://www.digikey.com/en/products/detail/taoglas-limited/FXP611-07-0092C/3945623) | 1 | GPS signal |
| 5 | LiPo battery with protection, 3.7 V 500 mAh, 29 × 36 × 4.75 mm (Adafruit 1578) | 1 | Power |
| 6 | USB-C charger (Adafruit 4410) | 1 | Charges the battery |
| 7 | SparkFun LIS3DH motion sensor, without header pins | 1 | Movement alerts and sleep |
| 8 | Vibration motor, 10 mm coin (Adafruit 1201) | 1 | Silent alert |
| 9 | RGB LED, 5 mm, common cathode | 1 | Status light |
| 10 | Buzzer, 2 pins, 3 V, 12 mm wide, up to 9.5 mm tall | 1 | Sound |
| 11 | Push button, 6 × 6 mm, 4 legs, 5 mm tall | 1 | Pairing and alerts |
| 12 | 2N3904 transistor | 2 | Switch the buzzer and the motor |
| 13 | 1N4148 diode | 2 | Absorb their voltage kick |
| 14 | 1 kΩ resistor | 2 | Protect the board's pins |
| 15 | 220 Ω resistor | 3 | Protect the light |
| 16 | 10 µF ceramic capacitor, 10 V or more | 2 | Steady power when the radio starts |
| 17 | Small perfboard, 20 × 15 mm | 1 | Holds parts 12 to 14 |
| 18 | M3 × 10 mm screws and M3 nuts | 2 each | Close the case |
| 19 | [3D-printed case](../case), about 47 g of PETG | 1 | Protection |

You also need thin silicone wire (28 AWG), solder, heat-shrink tube, foam tape, hot glue, a soldering iron, flush cutters, a screwdriver or hex key for your screws, and a USB-C data cable.

## Check before you pay

- **SIM:** make sure the plan has LTE-M where you live. Hologram also sells a "Global Hyper" version, and its store page says that one excludes Canada. For another SIM company, change `DEFAULT_APN` near the top of `Pipit.ino`, and `APN` in `PartsTest.ino`.
- **Battery wires:** some brands swap + and −. Check them against the charger before you plug in.
- **Flying:** [IATA allows](https://www.iata.org/contentassets/6fea26dd84d24b26a7a1fd5788561d6e/passengers_travelling_with_lithium_batteries.pdf) built-in batteries up to 2.7 Wh in checked bags. This one is 1.9 Wh. Do not use one over 700 mAh, and check your airline's rules.
- **Case:** measure your buzzer, button and battery before you print.
