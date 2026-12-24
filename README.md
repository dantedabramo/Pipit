<p align="center"><img src="images/icon/Pipit_icon_default.png" width="110" alt="Pipit icon"></p>

# Pipit

A small GPS tracker you can build yourself, for a bike or a suitcase. It has real GPS and its own SIM card, so it can report from far away, and it talks to an iPhone app over Bluetooth when you are close.

![Hand-drawn blueprint of Pipit: the device, the circuit, how it thinks and how it talks](images/pipit-drawing.jpg)

*Drawn by hand. To wire a real one, follow [the wiring table](docs/WIRING.md), because some pin numbers are hard to read in the photo.*

> [!WARNING]
> **Unplug the battery before you plug a cable into the Walter board's own USB.** That socket puts 5 V on the battery wires, and a lithium battery can catch fire.

## Where the project is

Pipit is a work in progress. **It has not been built yet.**

- The code compiles, and it passed 27 checks in a simulator. The newest part, instant Bluetooth alerts in version 4.1, has only been compiled.
- Nothing has run on a real board, and the case has not been printed.
- The iPhone app is not finished and is not in this repository. [docs/APP.md](docs/APP.md) explains how an app talks to the tracker.

## What it does

- Sends its position every 2 minutes while it moves, and sleeps when it is still
- Beeps or vibrates when you ask, to help you find it
- Alerts you when it moves, or leaves a safe zone
- Sends alerts over Bluetooth and over the SIM
- Has a flight mode that turns all its radios off
- Pairs with one button, and encrypts its messages

## Build one

1. [Get the parts](docs/PARTS.md)
2. [Set up your computer and test the board](docs/BUILD.md)
3. [Wire it](docs/WIRING.md)
4. Print the case from the [`case`](case) folder
5. [Connect an app](docs/APP.md)

## What is in each folder

| Folder | What is there | Do you need it? |
|---|---|---|
| [`code/PartsTest`](code/PartsTest) | Tests one part at a time. Load this first | Yes |
| [`code/Pipit`](code/Pipit) | The tracker's code | Yes |
| [`case`](case) | The 3D-printed case, 2 parts | Yes |
| [`docs`](docs) | Parts, wiring, build steps, app messages and a blueprint to print | Yes |
| [`images`](images) | The drawing and the app icon | No |
| [`code/optional-server`](code/optional-server) | Your own message server, and the update signer | **Optional** |

## Good to know

- It is not waterproof, and a metal suitcase blocks its signals.
- The SIM uses LTE-M, which is not available in every country.
- Until you run your own server, it uses a free public test server. Messages are encrypted there, but the server makes no promises.
- Track only your own things, never a person without their consent.

## Licence

Copyright © 2026 [dantedabramo](https://github.com/dantedabramo). Everything here is shared under [CC BY-NC-SA 4.0](LICENSE).

You can build Pipit, change it and share it, as long as you give credit, do not use it commercially, and share your version under the same licence. The libraries it uses have their own licences.
