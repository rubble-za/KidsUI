# KidsUI

A simple and safe game menu for handing a retro handheld to a kid. Built on [NextUI](https://github.com/LoveRetro/NextUI). Built for the Anbernic RG40XX V; the H uses the same files.

**Status: 0.3.2, a test release.** 0.3.1 runs on a real RG40XX V, and so does updating over Wi-Fi. 0.3.2 has only been tested in emulation so far.

![Welcome, game list, colours, game menu, adult menu and updates](docs/screens.png)

- The home screen shows systems and games. No Tools, no settings, no info screen.
- A disc game shows once, as its .cue or .m3u file. Its other files stay on the card.
- MENU in a game offers Continue and Quit.
- Quit asks "Did you save your game?" with "Keep playing" selected first.
- There are no save states, and reset and shortcut buttons are off for kids, so an old state can't undo a newer in-game save.
- The first start explains the buttons in three pictures.
- MENU on the game list opens a colour picker for the menus.
- Volume, brightness, sleep and resume after power-off still work.
- Wi-Fi is off for kids and comes on by itself in adult mode.
- The stick lights stay dark. They pulse green while charging and are steady green when full.
- The on-screen keyboard types a capital letter or corner character when A is held. Shift is for one character.
- Adults can add games from a phone or computer on the same Wi-Fi, in the browser. It only runs while its screen is open. The connection isn't encrypted, so use it at home.

Adults get in with a hidden button combination and a code, see the guide. That opens one menu with everything: all settings, Wi-Fi, updates, tools, a button test and stick calibration. MENU on the game list opens it again.

It is a software lock. Someone who takes the cards out can get around it.

**Install:** follow [READ ME FIRST](package/READ%20ME%20FIRST.txt), which starts from muOS or stock.
**Prepare the SD cards:** double-click `KidsUI-Wizard.exe` on Windows. Nothing gets installed.
**Build:** `tools/setup-ubuntu.sh`, then `./build.sh` on Ubuntu 24.04, or use the `Dockerfile`.
**Licence:** KidsUI is a modified NextUI, under its [PolyForm Noncommercial 1.0.0](licences/NextUI%20LICENSE.txt) terms, see also the [NOTICE](licences/NextUI%20NOTICE.txt). Free to share, not to sell. The other parts are listed in [LICENCES](package/LICENCES.txt).

No games or BIOS files are included. Not affiliated with Anbernic, NextUI or MinUI.
