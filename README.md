# KidsUI

[![Latest release](https://img.shields.io/github/v/release/rubble-za/KidsUI?label=latest%20release)](https://github.com/rubble-za/KidsUI/releases/latest)

A simple and safe game menu for handing a retro handheld to a kid. Built on [NextUI](https://github.com/LoveRetro/NextUI), for the Anbernic RG40XX V.

![Welcome page, game list, save reminder, adult menu, file transfer and keyboard](docs/screens.png)

## Status

KidsUI is used and tested on a real RG40XX V. What changed in each version is on the [releases page](https://github.com/rubble-za/KidsUI/releases).

- **RG40XX H:** uses the same files, but nobody has reported trying it yet.
- **Other Anbernic models:** not supported yet.
- **Known problem:** the stick's driver makes it snap to straight directions. Smooth stick, on by itself, is meant to stop that and hasn't been confirmed on a real handheld yet.

## For kids

- The home screen shows systems and games. No Tools, no settings, no info screen.
- MENU in a game offers Continue and Quit. Quit asks "Did you save your game?" with "Keep playing" selected first.
- There are no save states, and reset and shortcut buttons are off, so an old state can't undo a newer in-game save.
- The first start explains the buttons in three pictures.
- MENU on the game list opens a colour picker for the menus.
- Volume, brightness, sleep and resume after power-off still work.
- Wi-Fi is off.

## For adults

On the game list, hold **L1 + R2 + SELECT + X** for one second and enter the code, **1337** until you change it. That opens one menu with everything: all settings, Wi-Fi, updates, file transfer, tools, a button test and stick calibration. MENU on the game list opens it again. Sleep, switching off and "Lock now" go back to kids mode.

It is a software lock. Someone who takes the cards out can get around it.

### Add games over Wi-Fi

1. Choose **File transfer** in the adult menu.
2. Scan the code with a phone, or type the address into a browser and enter the PIN.
3. Press **Upload** in Games. Every game goes to the folder of its console.

It only runs while that screen is open, with a new PIN every time. The connection isn't encrypted, so use it at home.

### Disc games

A PlayStation or other disc game shows once in the list, as its `.cue` file, or as its `.m3u` file for several discs. Its other files have to stay on the card, the game needs them.

### Typing

A short press of A types the key. Holding A for half a second types the small character in its corner, or a capital letter. Shift is for one character, SELECT switches between small letters, capitals and more signs, and B deletes.

### Smooth stick

The driver that reads the stick ignores small movements for each direction on its own, which makes the stick snap to straight up, down, left and right. Smooth stick takes that away at every start and KidsUI uses a round rest zone instead. It changes a few numbers in memory only, so switching off undoes it, and it leaves a driver it does not recognise alone. **Controls**, then **Smooth stick** in the adult menu switches it off or on. Calibrate the stick afterwards. The handheld measures the stick's middle while it starts, so leave it alone then. If it drifts, restart without touching it, and calibrate if that doesn't help.

### Stick check

For a stick that still snaps to straight directions. Choose **Controls**, then **Stick check** in the adult menu, keep your hands off the stick for three seconds, then roll it slowly round its edge for 20 seconds. It says whether the stick snaps and saves a report in Saves on the games card, which File transfer can fetch. The check only reads. It shows what the stick and its driver do.

### Charging light

The stick lights are dark, pulse green while charging and are steady green when full. Plugged in while asleep, the screen stays off and only the light shows.

### Updates

Choose **Updates** in the adult menu. It only looks when you ask it to, and only installs updates signed by this project. Games and in-game saves stay.

Everything else, such as what to check before you hand it over and what to do when something goes wrong, is in the guide: [READ ME FIRST](package/READ%20ME%20FIRST.txt).

## Install

You need Anbernic's own system, which you download from Anbernic, and preferably two SD cards.

- **On Windows:** download `KidsUI-Wizard.exe` from the [latest release](https://github.com/rubble-za/KidsUI/releases/latest) and double-click it. It prepares the cards and installs nothing on the PC. It can erase a card, so check which one you choose.
- **By hand:** follow [READ ME FIRST](package/READ%20ME%20FIRST.txt), which starts from muOS or Anbernic's system.

With one card, only about 2 GB is left for games, so two cards are recommended for now.

## Build

`tools/setup-ubuntu.sh`, then `./build.sh` on Ubuntu 24.04, or use the `Dockerfile`.

## Licence

KidsUI is a modified NextUI, under its [PolyForm Noncommercial 1.0.0](licences/NextUI%20LICENSE.txt) terms, see also the [NOTICE](licences/NextUI%20NOTICE.txt). Free to share, not to sell. NextUI is based on MinUI by Shaun Inman. The other parts are listed in [LICENCES](package/LICENCES.txt).

No games or BIOS files are included. Not affiliated with Anbernic, NextUI or MinUI.
