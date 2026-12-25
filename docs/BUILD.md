# Build it

Do the steps in order, and do not skip a check. If one fails, fix it before you go on.

## 1. Set up your computer

1. Install the [Arduino IDE](https://www.arduino.cc/en/software).
2. In Settings, paste this into **Additional boards manager URLs**: `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. In Boards Manager, install **esp32 by Espressif Systems**, version 4.0.0.
4. In Library Manager, install **WalterModem** 1.6.1, **PubSubClient** 2.8 and **NimBLE-Arduino** 2.6.1.
5. Under Tools, choose these settings:

| Setting | Choose |
|---|---|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Enabled |
| Flash Size | 16MB (128Mb) |
| Partition Scheme | 16M Flash (2MB APP/12.5MB FATFS) |
| PSRAM | QSPI PSRAM |

**Check:** open `code/PartsTest/PartsTest.ino` and press Verify (the tick). It should pass with nothing plugged in.

## 2. Test the bare board

1. With no power, clip on both antennas and push in the SIM. Activate the SIM with its company.
2. Plug Walter into your computer, with **no battery connected**. Upload `PartsTest.ino`.
3. Open Serial Monitor at **115200** and type `m`, for the SIM and network.
4. Go outside and type `g`, for GPS.

**Check:** you see `Network: OK` and `GPS: OK`.

## 3. Add the small parts

Follow [the wiring](WIRING.md), one part at a time. Test each with a letter: `s` motion sensor, `l` light, `z` buzzer, `v` vibration, `p` button.

If only the buzzer's second sound was a real beep, set `BUZZER_IS_PASSIVE` to `true` near the top of `Pipit.ino`.

**Check:** every part passes.

## 4. Load the tracker

Upload `code/Pipit/Pipit.ino`. There is nothing to fill in if you use a Hologram SIM. The first start takes about a minute longer.

**Check:** Serial Monitor shows `Pairing open for 2 minutes`, and the light glows orange.

## 5. Put it in the case

![The case, pulled apart and from above](../images/blueprint/case.png)

1. Print both parts in PETG: 4 walls, no supports. Use 100% infill for the lid and 30% for the bottom. Use white for the lid, so the light shines through.
2. Put the SIM in before the board. The rings on the lid mark the GPS side, which faces the sky.
3. Close it with two M3 × 10 screws, then test the cell signal again.

**Check:** it closes without force, and still goes online.

## What the button does

| Press | What happens |
|---|---|
| Tap | Sends an alert to the app |
| Hold 3 seconds | Opens pairing, 1 beep |
| Hold 10 seconds | Erases everything, 3 beeps |

## What the light means

| Colour | Meaning |
|---|---|
| Glowing orange | Ready to pair |
| Green | All good |
| Yellow | Online, no position yet |
| Blue | Looking for a network |
| Purple | Find mode |
| Red | Battery under 15% |
| Three red flashes | Already belongs to someone |

## If something goes wrong

| Problem | What to try |
|---|---|
| Your computer does not see the board | Try another USB data cable |
| Pairing never starts | Three red flashes mean it has an owner. Hold 10 seconds to erase it |
| Codes do not match | Stop, and start again away from other people |
| `Looking for network` keeps repeating | Check the LTE antenna, that the SIM is active, and LTE-M coverage |
| `No GPS here` | Go outside with a clear view of the sky |
| `Relay not reachable` | The free public relay may be down. Try again later. Bluetooth still works nearby |
| Too many movement alerts | Lower the sensitivity: a higher `sens` number |

## Safety

- Unplug the battery before you use Walter's own USB.
- Stop if the battery is puffy, dented or hot. Never bend, squeeze or pierce it.
- Have someone who knows lithium batteries look at your first build.
