**Make a backup of your towns before you install this.** Copy the folder `ux0:data/tsto-vita/towns` somewhere safe. How to install: [the guide](https://thousandsum4452.github.io/tsto-vita/#install).

Download `tsto-vita.vpk` below. Nothing of the game is in the app: you bring your own files.

**Tried on a real Vita, and it works well. The numbers below are from the PC test setup, with the biggest test town (8,700 buildings).** The build before it, 0.4.5, ran on a real Vita for 34 minutes and then crashed after free donuts.

Fixed:
- Taking free donuts in a very big town could crash the game, because the town was saved twice at once. The second save now waits for the first. This was the crash after 34 minutes in 0.4.5.
- Far shorter stops while a very big town is saved. Moving the map during six saves gave 11 long stops before (3.7 seconds together), and 2 now (half a second together).
- The picture no longer stands still after donuts.
- A very big town no longer gets slower the longer you play.
- People no longer disappear for a moment.
- Collecting money in many places at once no longer costs half of the frames.
- The scratch ticket is right at every size of the game's buttons.
- The edit mode no longer opens by itself without its buttons.

New:
- You see a slightly blurred building until the real picture is there, instead of bare grass. These small pictures take about 5 MB on the card.
- The scratch ticket works with buttons: hold cross and it scratches by itself, or choose where with a stick or the D-pad.
- The button hints are as big as the game's buttons, and stand beside the pictures instead of on them.

All changes are in the [changelog](https://github.com/Thousandsum4452/tsto-vita/blob/main/CHANGELOG.md).
