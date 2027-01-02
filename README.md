# KidsUI

[![Latest release](https://img.shields.io/github/v/release/rubble-za/KidsUI?label=latest%20release)](https://github.com/rubble-za/KidsUI/releases/latest)

A simple and safe game menu for handing a retro handheld to a kid. Built on [NextUI](https://github.com/LoveRetro/NextUI), for the Anbernic RG40XX V.

![Welcome page, game list, save reminder, adult menu, file transfer and keyboard](docs/screens.png)

## Status

KidsUI is used and tested on a real RG40XX V. What changed in each version is on the [releases page](https://github.com/rubble-za/KidsUI/releases).

- **RG40XX H:** uses the same files, but nobody has reported trying it yet.
- **Other Anbernic models:** not supported yet.

## For kids

- The home screen shows systems and games. No Tools, no settings, no info screen.
- MENU in a game offers Continue and Quit. Quit asks "Did you save your game?" with "Keep playing" selected first.
- There are no save states, and reset and shortcut buttons are off, so an old state can't undo a newer in-game save.
- Three pictures explain the buttons before the first game.
- MENU on the game list opens a colour picker for the menus.
- Volume, brightness, sleep and resume after power-off still work.
- Wi-Fi is off.

## For adults

### First start

A new install begins with a short setup for the adult. Each step can be skipped:

1. Put saves back, if the system card holds a backup.
2. Wi-Fi.
3. Colours for the menus.
4. Stick calibration.

The last question, **Who is this for?**, needs an answer:

- **A kid:** choose a code (1337 is filled in) and see the buttons that bring you back in. Kids mode switches on and the kid's welcome pages follow.
- **Me:** kids mode stays off and everything is open. MENU on the game list opens the adult menu, where you can switch kids mode on later.

Until that is answered, the setup comes back at every start. KidsUI keeps the answer on both cards. If it is ever lost or damaged and no copy is left, the handheld locks. Updating a card that is already set up changes nothing.

### Adult mode

On the game list, hold **L1 + R2 + SELECT + X** for one second and enter the code, **1337** until you change it. That opens one menu with everything: all settings, Wi-Fi, updates, file transfer, save backup, tools, a button test and stick calibration. MENU on the game list opens it again. Sleep, switching off and "Lock now" go back to kids mode.

It is a software lock. Someone who takes the cards out can get around it.

### Add games over Wi-Fi

1. Choose **File transfer** in the adult menu.
2. Scan the code with a phone, or type the address into a browser and enter the PIN.
3. Press **Upload** in Games. Every game goes to the folder of its console.

The card can start out empty. Until there is a game on it, the list says "No games yet" and everything else works. Leave the adult menu after uploading and the games are there, without a restart.

File transfer only runs while its screen is open, with a new PIN every time. The connection isn't encrypted, so use it at home. Chrome therefore blocks the download of single games and saves: open its list of downloads and choose "Download insecure file".

### Save backup

With two cards, saved games are copied by themselves from the games card to the system card: after a game, when the handheld goes to sleep and before it switches off. Only when a save really changed, and every copy is checked before an older one goes. The last five are kept, and a few older ones. A save that a power cut left empty never replaces a good copy.

- **Put saves back:** choose **Save backup** in the adult menu, then RESTORE. It shows the date, the number of saves and which saves on the handheld are newer, and asks. What was there before is kept as a backup first.
- **New games card:** the first start finds the backup and offers to put the saves back. If the handheld is set up for a kid, the new card starts in kids mode straight away, with code 1337, and asks to be handed to an adult. The code opens the first setup. After "Not now" the kid can play, and the setup is offered once more when an adult enters the code.
- **On a phone or computer, also with one card:** in File transfer, **More** downloads all saves as one text file and puts them back from it. The file is bigger than the saves but nothing in them changes, and all of it is checked before anything is put back.

Only saves are copied: no games, settings, colours or Wi-Fi passwords. The copies are ordinary zip files in the folder `KidsUI backup` on the system card, so copy that folder to a PC before you erase that card.

### Power cuts and full cards

A save is written next to the old one and only then takes its place. If the power goes at that moment, the old or the new save is there, never half of one. Save inside the game first, as always. A save that didn't change isn't written again.

KidsUI sets 64 MB aside on the games card, so there is room to save even when the card is full. It does that by itself after a start. If the card is already full, free some space and start the handheld again.

### Disc games

A PlayStation or other disc game shows once in the list, as its `.cue` file, or as its `.m3u` file for several discs. Its other files have to stay on the card, the game needs them.

### Typing

A short press of A types the key. Holding A for half a second types the small character in its corner, or a capital letter. Shift is for one character, SELECT switches between small letters, capitals and more signs, and B deletes.

### Smooth stick

The driver that reads the stick ignores small movements for each direction on its own, which makes the stick snap to straight up, down, left and right. Smooth stick takes that away at every start and KidsUI uses a round rest zone instead. It changes a few numbers in memory only, so switching off undoes it, and it leaves a driver it does not recognise alone. Confirmed on a real RG40XX V. **Controls**, then **Smooth stick** in the adult menu switches it off or on. Calibrate the stick afterwards. The handheld measures the stick's middle while it starts, so leave it alone then. If it drifts, restart without touching it, and calibrate if that doesn't help.

### Stick check

For a stick that still snaps to straight directions. Choose **Controls**, then **Stick check** in the adult menu, keep your hands off the stick for three seconds, then roll it slowly round its edge for 20 seconds. It says whether the stick snaps and saves a report in Saves on the games card, which File transfer can fetch. The check only reads. It shows what the stick and its driver do.

### Charging light

The stick lights are dark, pulse green while charging and are steady green when full. Plugged in while asleep, the screen stays off and only the light shows.

### Updates

Choose **Updates** in the adult menu. It only looks when you ask it to, and only installs updates signed by this project. Games and in-game saves stay.

### If the menu cannot start

If the menu crashes five times in a row right after starting, the handheld switches itself off instead of staying black. The guide says what to do then.

Everything else, such as what to check before you hand it over and what to do when something goes wrong, is in the guide: [READ ME FIRST](package/READ%20ME%20FIRST.txt).

## Install

You need Anbernic's own system, which you download from Anbernic, and preferably two SD cards.

- **On Windows:** download `KidsUI-Wizard.exe` from the [latest release](https://github.com/rubble-za/KidsUI/releases/latest) and double-click it. It prepares the cards and installs nothing on the PC. It can erase a card, so check which one you choose.
- **By hand:** follow [READ ME FIRST](package/READ%20ME%20FIRST.txt), which starts from muOS or Anbernic's system.

Two cards are recommended: each then holds a copy of the saved games, so one broken card loses nothing you saved. With one card there is no automatic backup, and for now only about 2 GB is left for games.

## Build

`tools/setup-ubuntu.sh`, then `./build.sh` on Ubuntu 24.04, or use the `Dockerfile`.

## Licence

KidsUI is a modified NextUI, under its [PolyForm Noncommercial 1.0.0](licences/NextUI%20LICENSE.txt) terms, see also the [NOTICE](licences/NextUI%20NOTICE.txt). Free to share, not to sell. NextUI is based on MinUI by Shaun Inman. The other parts are listed in [LICENCES](package/LICENCES.txt).

No games or BIOS files are included. Not affiliated with Anbernic, NextUI or MinUI.
