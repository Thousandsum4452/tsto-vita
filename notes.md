**Make a backup of your towns before you install this.** Copy the folder `ux0:data/tsto-vita/towns` somewhere safe. How to install: [the guide](https://thousandsum4452.github.io/tsto-vita/#install).

Download `tsto-vita.vpk` below. Nothing of the game is in the app: you bring your own files.

Tried on a real Vita with a test build, in the biggest test town (8,700 buildings): 24 to 29 frames a second most of the time, and 18 to 20 in the fullest places. The steps for the sticks and the fix for slow starts came after that, and were checked on the PC test setup. It has everything since 0.4.8.

Fixed:

- The game starts faster in Italian, Spanish and other languages. It checked all files again at every start.
- A language without its files can no longer be chosen. Before, the game couldn't connect any more. If it is set already, the game goes back to English.
- Laying roads no longer makes the game almost stop.
- The game's own camera works. Your photos are saved in `ux0:data/tsto-vita/photos/`.
- “Do you want to leave the game?” and “Yes” now saves and closes.
- The Vita can go to sleep when you leave the START menu open.

New:

- The speed of the sticks goes in steps of 5%: 100, 95, 90 and so on. Before it was 20%. Hold left or right to go on faster. Your old choice stays.
- The game's options are in START > Game: music, sound effects, the question before you spend donuts, and the language.
- Your own loading pictures: START > Video > Customization. Put PNG or JPG files in `ux0:data/tsto-vita/customization/loading-pictures/`. 960 x 544 fills the screen exactly.
- Triangle takes a photo of the town while you move buildings.
- The logs of the last ten starts are kept: `log.txt`, and `log-2.txt` to `log-10.txt`.

Better:

- 22 MB more memory is free in the town.
- The game's small icons look sharper.
- The START menu opens and closes more smoothly.
- The speed test goes to the five busiest places of your town.

The first start after the update takes longer. It gets faster from the second or third start on.

Found a bug? [Tell us](https://github.com/Thousandsum4452/tsto-vita/issues/new/choose), with the log if you can.

All changes are in the [changelog](https://github.com/Thousandsum4452/tsto-vita/blob/main/CHANGELOG.md).
