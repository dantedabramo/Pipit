<div align="center">

<img src="images/icon/Pipit_icon_default.png" width="120" alt="Pipit icon">

# Pipit

**A small GPS tracker you can build yourself, for a bike or a suitcase.**

![Status: in progress](https://img.shields.io/badge/status-in_progress-BF4316)
![Firmware 4.4](https://img.shields.io/badge/firmware-4.4-123F7C)
![Board: Walter ESP32-S3](https://img.shields.io/badge/board-Walter_ESP32--S3-123F7C)
[![Licence: CC BY-NC-SA 4.0](https://img.shields.io/badge/licence-CC_BY--NC--SA_4.0-555)](LICENSE)

[Parts](docs/PARTS.md) · [Build](docs/BUILD.md) · [Wiring](docs/WIRING.md) · [App](docs/APP.md) · [Build guide PDF](docs/Pipit_build_guide.pdf) · [Printable blueprint](docs/Pipit_blueprint_white_paper.pdf) · [Case tests](docs/Pipit_case_test_report.pdf)

</div>

Pipit has real GPS and its own SIM card, so it can report from far away. When you are close, it talks to your iPhone over Bluetooth. You pair it with one button.

![Hand-drawn blueprint of Pipit: the device, the circuit, how it thinks and how it talks](images/pipit-drawing.jpg)

<div align="center"><sub>Drawn by hand. © 2026 dantedabramo, <a href="images/COPYRIGHT.md">all rights reserved</a>. To wire a real one, use <a href="docs/WIRING.md">the wiring page</a>.</sub></div>

## What it does

| | |
|---|---|
| **Finds itself** | A new position every 2 minutes while it moves. It sleeps when it is still |
| **Warns you** | When it moves, leaves a safe zone, comes back, or runs low on battery |
| **Makes noise** | Beeps or vibrates when you ask |
| **Works near and far** | Bluetooth when you are close, the SIM when you are not |
| **Flight mode** | All its radios off for the hours you choose |
| **Keeps it private** | Messages are encrypted with a key only your tracker and your phone have |

## Where the project is

**Pipit is a work in progress, and nobody has built one yet.**

- [x] Circuit, case and parts list designed
- [x] Tracker code compiles, and passed 149 checks in a simulator
- [ ] iPhone app (in progress, not in this repository yet)
- [ ] Test the code on a real board, including the new Bluetooth and Lock Screen alerts
- [ ] Print the case and check the fit
- [ ] Measure the battery life

> [!WARNING]
> **Unplug the battery before you plug a cable into the Walter board's own USB.** That socket puts 5 V on the battery wires, and a lithium battery can catch fire.

## The device

<table>
<tr>
<td width="43%"><img src="images/blueprint/device.png" alt="The device, 74 by 62 by 27.3 mm, with its button, light, sound holes and USB-C"></td>
<td width="57%"><img src="images/blueprint/case.png" alt="The 3D-printed case pulled apart, showing where each part goes"></td>
</tr>
</table>

It is 74 × 62 × 27.3 mm. The case prints in two parts and closes with two screws. The [case test report](docs/Pipit_case_test_report.pdf) shows where it is strong and where it breaks. Those tests are computer simulations, not tests of a printed case.

## Build one

1. **[Get the parts.](docs/PARTS.md)** Order the board, SIM and antennas first.
2. **[Test the board](docs/BUILD.md)** before you solder anything.
3. **[Wire it](docs/WIRING.md)**, one part at a time.
4. **[Print the case](case)** in PETG.
5. **[Connect an app.](docs/APP.md)** The Pipit app is still in progress, so for now this page is for people writing their own.

## What is in each folder

| Folder | What is there |
|---|---|
| [`code/PartsTest`](code/PartsTest) | Tests one part at a time. Load this first |
| [`code/Pipit`](code/Pipit) | The tracker's code |
| [`case`](case) | The 3D-printed case. Open `Case_print.3mf`, or use the two STL files |
| [`docs`](docs) | Parts, build steps, wiring, app messages, the build guide PDF, the case test report and the blueprint to print |
| [`images`](images) | The drawing, the blueprint pictures and the app icon |

## Good to know

- It is not waterproof, and a metal suitcase blocks its signals.
- The SIM uses LTE-M, which is not available in every country.
- There is no server to run and no account. Far-away messages go through a free public relay. They are encrypted, but the relay can be slow or down.
- Nearby, alerts arrive over Bluetooth, even with the app in the background. Far away, they show when you open the app.
- With a paid Apple Developer account, far-away alerts can also reach a locked iPhone. [How to set that up](docs/APP.md#lock-screen-alerts-far-away).

## Disclaimer

Pipit is for finding your own things. **Do not use it to track a person, or anything that belongs to someone else, without their consent.** That is illegal in many places.

You are responsible for what you build and how you use it. The creator of Pipit has no part in, and accepts no responsibility for, any illegal use or misuse of it. Pipit comes as is, with no warranty, and you build it at your own risk.

## Licence

Copyright © 2026 [dantedabramo](https://github.com/dantedabramo).

- **The hand-drawn blueprint** (`images/pipit-drawing.jpg`): [all rights reserved](images/COPYRIGHT.md), in this and every earlier version. Please ask before you use it.
- **Everything else:** [CC BY-NC-SA 4.0](LICENSE). You can build Pipit, change it and share it, as long as you give credit, do not use it commercially, and share your version under the same licence.

The libraries it uses have their own licences.
