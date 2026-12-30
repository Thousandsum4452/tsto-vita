<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/pictures/banner-night.png">
  <img alt="TSTO Vita: Simpsons Tapped Out offline for Vita" src="docs/pictures/banner.png">
</picture>

# TSTO Vita

TSTO Vita runs your own Android copy of *The Simpsons: Tapped Out* on a hacked PS Vita. It works fully offline: no account, no internet and no cloud. The app is free and contains nothing of the game. You bring your own files.

**[Visit the website](https://thousandsum4452.github.io/tsto-vita/)** for the same guide with bigger letters.

**[Download the newest TSTO Vita (alpha)](https://github.com/Thousandsum4452/tsto-vita/releases/latest/download/tsto-vita.vpk)**. You get one `.vpk` file. All builds are on the [download page](https://github.com/Thousandsum4452/tsto-vita/releases): click "Assets" there to see the files.

> [!WARNING]
> **This is a very early version.** Very big towns are slower, and can still crash the game.
> **Make a backup of your towns before you install any new build.** [Here is how.](#make-a-backup-first)
> More updates are coming soon. Something wrong? Feedback works much better with [the log and a screenshot](#feedback-and-bugs).

## What you need

1. A PS Vita that can run homebrew (PS TV: not tested yet). If yours can't yet, follow [vita.hacks.guide](https://vita.hacks.guide/).
2. [VitaShell](https://github.com/TheOfficialFloW/VitaShell/releases), to install the app and copy files.
3. [kubridge](https://github.com/bythos14/kubridge/releases) 0.3 or newer. Put `kubridge.skprx` in `ur0:tai/`, add the line `ur0:tai/kubridge.skprx` under `*KERNEL` in `ur0:tai/config.txt`, then restart the Vita. New to this? [Step by step](#installing-kubridge-step-by-step).
4. `libshacccg.suprx` in `ur0:data/`. The app [ShaRKBR33D](https://github.com/Rinnegatamante/ShaRKBR33D) puts it there for you.
5. **Your own APK of the game: version 4.69.5, about 81 MB, with the folder `lib/armeabi-v7a` in it.** No other version works. [Check yours first](#is-my-apk-the-right-one), it takes a minute.
6. **The content files of the game**: two index files and 1048 packages, about 773 MB. There are [two ways to get them](#get-the-content-files): on the Vita, or on a PC.
7. A PC and a USB cable, to copy the files to your Vita. It also works [over Wi-Fi](#without-a-cable).
8. About 1.3 GB of free space on the memory card, next to your content files.

This project doesn't contain the APK or the content files and can't send them to you. The game files used to test TSTO Vita are personal files and can't be shared. Please don't ask for them.

### Is my APK the right one?

| | The right APK |
| --- | --- |
| Version | **4.69.5** (Android calls it 695) |
| Size | **80,918,993 bytes**: Windows shows about 77 MB or 79,000 KB, other programs 81 MB |
| Inside | a folder `lib/armeabi-v7a` with five files. That is the 32-bit code, the only kind a Vita can run |
| Edition | worldwide (`com.ea.game.simpsons4_row`) or American (`com.ea.game.simpsons4_na`). Both work: everything TSTO Vita uses is the same in them |

**How to check:** make a copy of the APK, change `.apk` at the end of the copy's name to `.zip` and open it. Go to `lib`. There has to be a folder `armeabi-v7a`. A folder `arm64-v8a` beside it is fine.

**These don't work:**

- An APK with only `arm64-v8a` in `lib`. That one is for newer phones, and is about 55 to 60 MB.
- Any other version of the game, also 4.70 and later.
- A bundle (`.xapk`, `.apkm` or `.apks`), or an APK that was changed by somebody.

Does TSTO Vita say **"The APK has no lib/armeabi-v7a/libc++_shared.so"**? Then it is the wrong APK. Your Vita and your content files are fine: only replace `game.apk`.

<details><summary>Exact checksums</summary>

`certutil -hashfile game.apk SHA256` in a Command Prompt shows the one of yours.

| Edition | SHA-256 |
| --- | --- |
| Worldwide | `ece4f783161370cb3b9c5a56b4ce9da77bc71a03b1cf3e63a91acf3860f4f579` |
| American | `28bc70256afa56c440ae15c0367d9222cdd444151b5f4d0ca0b78b34b2d58cc2` |

</details>

## Install

You use a PC to copy your files to the Vita. After that, the game runs on the Vita by itself: no internet and no cloud.

### Get the files ready on your PC

1. **Download the app.** Download [tsto-vita.vpk](https://github.com/Thousandsum4452/tsto-vita/releases/latest/download/tsto-vita.vpk).
2. **Rename your APK.** Rename your APK of version **4.69.5** to `game.apk`. If Windows hides the end of file names, first switch on View, Show, File name extensions in File Explorer.
3. **Choose how you get the content files.** [Way 1](#way-1-on-the-vita-with-tsto-content) is the easiest: an app on the Vita downloads them. [Way 2](#way-2-on-a-pc-with-the-python-script) uses a Python script on your PC. Not sure what they are? [Read this first](#questions-and-fixes).

### Copy them to the Vita

4. **Set VitaShell to USB.** Open VitaShell and press START. Set "SELECT button" to USB. "USB device" stays on Memory Card, or choose sd2vita if you play from a microSD card in the game slot. Press circle to go back.
5. **Connect the Vita.** Connect the Vita to your PC with the USB cable and press SELECT. The Vita now shows up on your PC as a drive. This drive is `ux0:`.
6. **Copy the app.** Copy the `.vpk` to the drive itself, not into a folder.
7. **Copy your game files.** Open the folder `data` on the drive and make a folder called `tsto-vita` in it. Copy `game.apk` into that folder. With way 1, also copy `downloadDlcs.py` into it. With way 2, also copy the whole `dlc` folder into it. Did you start TSTO Vita once before? Then the folder is already there.
8. **Disconnect.** Wait until everything is copied, eject the drive on your PC, then press circle on the Vita.

### Install and start

9. **Install the app.** In VitaShell, open `ux0:`, go to the `.vpk`, press cross and confirm with cross. You can delete the `.vpk` afterwards.
10. **With way 1: download the content files now.** Install `tsto-content.vpk` the same way and follow [way 1](#way-1-on-the-vita-with-tsto-content). With way 2 you already have them.
11. **Start TSTO Vita.** The first start sets everything up and takes a few minutes. After that it is faster. Does it say "Game files needed"? Then `game.apk` is not in the right place yet.

![The loading screen: a blue player with a bar and the time that is left](docs/pictures/now-opening.png)

### Get the content files

You only have to do this once. Choose one of the two ways. Both use the script [`downloadDlcs.py`](https://github.com/TappedOutReborn/DLC-Downloader) by **TappedOutReborn**. Thank you for making it!

#### Way 1: on the Vita, with TSTO Content

TSTO Content is a small app that reads the script and downloads only what the game needs on the Vita, about 800 MB. The script isn't in the app, so you bring it yourself. You don't need Python.

1. **Download the app.** Download [tsto-content.vpk](https://github.com/Thousandsum4452/tsto-content/releases/latest/download/tsto-content.vpk).
2. **Download the script.** Open [DLC-Downloader](https://github.com/TappedOutReborn/DLC-Downloader), click `downloadDlcs.py`, then the download button above the code ("Download raw file"). You don't have to change anything in it.
3. **Copy both to the Vita.** The `.vpk` goes on the drive itself. `downloadDlcs.py` goes in `ux0:data/tsto-vita/`, next to `game.apk`.
4. **Install and open TSTO Content.** Install it with VitaShell, like TSTO Vita. The Vita has to be on Wi-Fi.
5. **Start the download.** Leave "Download" on Lite. "Languages" is on English: want to play in another language? Add it there. Go to "Start the download" and press cross.
6. **Leave the app open.** Keep the Vita on its charger. Don't press the PS button, because the app only downloads while it is open. Triangle turns the screen off. Stopped halfway? Start the download again and it goes on from there.

#### Way 2: on a PC, with the Python script

1. **Install Python 3** from [python.org](https://www.python.org/downloads/).
2. **Download the script.** Open [DLC-Downloader](https://github.com/TappedOutReborn/DLC-Downloader), click `downloadDlcs.py`, then the download button above the code ("Download raw file"). Put it in a new, empty folder.
3. **Change the settings.** Open it with Notepad. At the top, make these four look like this and leave the rest as it is. Then save it.

   ```python
   LANGUAGE = [
       "all",
       "en"
   ]

   TIER = [
       "all",
       "iphone",
       "25",
       "wav",
   ]

   ALL_LANGUAGES = False
   ALL_TIERS = False
   ```

   Without this it downloads every size and language, about 30 GB. "all" has to stay in both lists: most files are the same for every language. "en" has to stay too, because the game needs it to start. Want to play in another language? Add its code below "en", for example "it" for Italian or "es" for Spanish.
4. **Run it.** Open the folder in File Explorer, click the address bar, type `cmd` and press Enter. Type these two lines, with Enter after each:

   ```
   py -m pip install requests colorama
   py downloadDlcs.py
   ```

   It is done when you can type again. It also takes files for older versions of the game, so it can be more than 800 MB. Stopped halfway? Type the second line again.
5. **Move the index files.** You now have a folder called `dlc`, and in it another folder called `dlc`. Move all files out of the inner one into the outer one. If you skip this, TSTO Vita says there is no content list.
6. **Copy it to the Vita.** Copy the whole `dlc` folder into `ux0:data/tsto-vita/`. Don't unpack the `.zip` files.

### Where the files go

This is what the folder looks like:

```
ux0:data/tsto-vita/
    game.apk        (your APK, 4.69.5)
    downloadDlcs.py (only for way 1)
    dlc/            (way 1 makes this folder for you)
        DLCIndex.zip
        DLCIndex-v4_69_....zip
        package folders/
```

The two index files have to be in `dlc` itself. The packages are `.zip` files too, and can be in any folder inside it, because the app finds them by name.

If files are missing, the app says so and writes their names in `ux0:data/tsto-vita/missing-content.txt`.

### Without a cable

No cable, or a PS TV? Then use Wi-Fi. In VitaShell, press START and set "SELECT button" to FTP, then press SELECT. Type the address on the screen into an FTP program on your PC, such as WinSCP or FileZilla. Copy the same files to the same folders. This is slower than the cable.

### Installing kubridge, step by step

1. Copy `kubridge.skprx` to the Vita's drive, just like the `.vpk`, and disconnect.
2. In VitaShell, open `ux0:`, go to `kubridge.skprx`, press triangle and choose Copy. Go to `ur0:tai/`, press triangle and choose Paste.
3. In `ur0:tai/`, open `config.txt` with cross. Go to the line `*KERNEL`, press triangle and choose "Insert empty line". Press cross on the empty line and type `ur0:tai/kubridge.skprx`.
4. Press circle and save with cross. Then restart the Vita.

Is there also a `config.txt` in `ux0:tai/`? Then the Vita uses that one, so add the line there.

## Make a backup first

Do this before every new build:

1. Close the game with **START > Save and close**.
2. In VitaShell, open `ux0:data/tsto-vita/` and copy the folder `towns`.
3. Paste it somewhere else, for example in `ux0:data/tsto-backup/`, or on your PC.

Now install the new `.vpk` over the old one. Your towns and files stay where they are. If a town is damaged later, copy its folder back from the backup.

## Buttons and controls

You can use the touch screen like on a phone, or play with buttons. A line at the bottom of the screen always says what the buttons do.

| Button | In the town | While you move a building |
| --- | --- | --- |
| Left stick | Moves the map | Moves the map |
| L and R | Zoom out and in | Zoom out and in |
| D-pad up | Goes to the next thing to collect, cross takes it. Hold it to collect everything on the screen | Moves it one square |
| D-pad left | Friends | Moves it one square |
| D-pad right | Daily tasks | Moves it one square |
| D-pad down | Tasks | Moves it one square |
| Cross | Tap, OK, next | Puts it down |
| Circle | Back, closes a window | Leaves it where it was |
| Square | Starts moving buildings | Turns it |
| Triangle | Opens the store | Puts it in the inventory |
| SELECT | Picks one of the other buttons on the screen | |
| Right stick | Moves a pointer, for anything else | |
| START | Opens the menu | |
| START + SELECT, one second | Saves and closes | |

After you press square, the D-pad goes from building to building and cross picks one up. Press square again, and the D-pad picks from the row of roads, pavements and water at the left. Circle goes back. Hold L, and the D-pad presses the four buttons at the lower left: up selects an area, left opens the roads, right the inventory, and down puts everything away (the game asks first).

You can change every button in **START > Controls**. The first row there, **Sticks**, sets how fast each stick is and swaps the two. Does your stick drift? Give it more drift guard there, or press square on its row to switch it off.

![The Controls menu](docs/pictures/controls.png)

### The START menu

- **Cheats**: 1000 free donuts each time, and the event. Follow the calendar, choose an event yourself, or none. The game wants a town of level 15 for events. “Fix missions” repairs missions that could never be finished.
- **Controls**: which button does what, the sticks, and whether you play with the D-pad or with touch.
- **Video**: a sharper or lighter picture, five sizes for the game's buttons, a steady 30 frames a second, a frame counter, a speed test, and your own loading pictures (under Customization). “Smooth map” and “Compressed pictures” are tests, and off at first. Performance mode is on from the start: in very big towns the picture goes first, and people and animations take bigger steps.
- **Game**: music, sound effects, the question before you spend donuts, and the language. It says for each language if its files are there.
- **Menu look**: four styles for the menus.

![The four menu styles](docs/pictures/four-looks.png)

## What's new

### 0.5.6 (31 December 2026)

Missions no longer get stuck without telling you why. Tried on a real Vita.

Fixed:

- A mission can stop because you put a house in the inventory: the people who live there go with it. “Fix missions” now says who the mission waits for. Press “Do it” in that mission and it shows you the house. Put it back in your town, and the mission goes on.
- “Fix them” leaves such a mission alone now. Before, it would have started that mission again from the beginning.
- What you choose in the START menu is kept, also when the memory card is busy while a town loads.

New:

- After a crash, the log says so, and which crash report to send with it.

How to fix a mission:

- Open START > Cheats > Fix missions and choose “Fix them”. It makes a copy of your town first.
- Does a mission still not go on? Read what the window says. If that doesn't help, send the log.

### 0.5.5 (30 December 2026)

Some missions still couldn’t be finished in 0.5.4. This version finds more of them and puts them right.

Fixed:

- “Do it” in “Denouement” works. The window could show a part that wasn’t running, so the button did nothing and nobody had the job. Now you see the part that runs.
- “Fix missions” looks at every mission that runs in your town. Before, it only knew ten. A mission that began too early and can’t be done now goes back, and starts again when it is its turn.
- Is a mission fine, but does it have to wait? Then “Fix missions” says why, for example because somebody isn’t in your town yet.

New:

- A new picture for the app’s bubble and its page: a donut with a bite out of it, like a cartoon from the 90s.
- The log lists every mission that runs, and why one can’t be done. So with a mission that is stuck, send the log.
- The website is new. It is a comic book by day, and an old television when your phone or PC is in dark mode.

How to fix a mission:

- Open START > Cheats > Fix missions and choose “Fix them”. It makes a copy of your town first.
- Did you go on with “Denouement” from part 3 or 4? Then you don’t get the prizes of the parts before it.

Do you still see the old bubble after the update? Copy your `towns` folder first, delete the bubble (not the folder `ux0:data/tsto-vita`) and install the `.vpk` again.

Close with START > Save and close, so that nothing is lost.

All changes are in the [changelog](CHANGELOG.md).

## Questions and fixes

The most asked ones. There are more on the [website](https://thousandsum4452.github.io/tsto-vita/#questions).

- **The app doesn't start.** Check that kubridge is in `ur0:tai/config.txt`, restart the Vita and try again. Also check that `libshacccg.suprx` is in `ur0:data/`.
- **It says "The APK has no lib/armeabi-v7a/...".** That is the wrong APK. See [Is my APK the right one?](#is-my-apk-the-right-one)
- **A mission can't be finished.** Open START > Cheats > Fix missions and choose “Fix them”. It makes a copy of your town first. Is it still stuck after that? [Send the log](#feedback-and-bugs): from 0.5.5 on, it says what the mission waits for.
- **It says content is missing.** Open `ux0:data/tsto-vita/missing-content.txt`. Copy the files it names into the `dlc` folder and start again. Or let TSTO Content do it: choose "Get the missing files".
- **It says there is no content list.** `DLCIndex.zip` isn't in `dlc` itself. The Python script puts it in a second `dlc` folder inside it: move all files out of that one into the first.
- **Is it frozen?** While the bottom line counts seconds ("Working... 40 s"), it is still busy. Give it time.
- **My big town is slow or crashes.** Towns with thousands of buildings are the hardest for the Vita, and they are still being worked on. Keep your backup and send the log.
- **Do I lose anything when I close the app?** Not with **START > Save and close**. If you close it from the LiveArea, it goes back to the last save: at most 30 seconds, or 4 minutes in a very big town.
- **What are the content files?** The game's own data: the buildings, characters, sounds and so on that the original game downloaded after you installed it. They are `.zip` files: two index files (one is called `DLCIndex.zip`) and 1048 packages, about 773 MB together. Don't unpack them. How to get them is under [Get the content files](#get-the-content-files). If something is missing, the app writes a list in `ux0:data/tsto-vita/missing-content.txt`.
- **Where do I get the game's files?** The APK: from your own copy of the game. The content files: in [one of these two ways](#get-the-content-files). The game files used to test TSTO Vita are personal files and can't be shared. Please don't ask for them. Please don't post them either.

### Feedback and bugs

**Feedback works much better with logs and screenshots.** They show what went wrong. Without them it is mostly guessing.

[Open an issue](https://github.com/Thousandsum4452/tsto-vita/issues/new/choose) and add:

1. **The log.** That is `log.txt` in `ux0:data/tsto-vita/`. Did you start the app again after it happened? Then it is in `log-2.txt`. The logs of the last ten starts are kept.
2. **A screenshot.** Hold the PS button and press START. You find the picture in the Photos app. A photo or a short video made with your phone is fine too.
3. **What you did just before**, and how big your town is.

Never attach the APK or other files of the game.

## Remove it

Copy your `towns` folder first if you want to keep your towns. Then delete the app's bubble and the folder `ux0:data/tsto-vita`.

## Support the project

Even though this project relies heavily on AI and is totally free, your donations would help me a lot, since I make this while I'm in school and trying to pay rent in a foreign country. Thanks for your support!

**[Support me on Patreon](https://www.patreon.com/thousandsum4452)**

A donation is a thank-you for my time. Everyone gets the same downloads, with or without one.

## Credits

- **Thousandsum4452** makes TSTO Vita, together with **Seppa**, who works on the port.
- **[Untapped](https://github.com/akajimmy/tsto-untapped)** by **akajimmy** is the project this build is based on. It runs the same game on a PC, and its code and notes showed how the game starts and what it needs. It continues [tstorecomp](https://github.com/sp00nznet/tstorecomp) by **sp00nznet**. Thank you both.
- **[DLC-Downloader](https://github.com/TappedOutReborn/DLC-Downloader)** by **TappedOutReborn** is the Python script that downloads the content files. TSTO Content does what that script says, without having any of it inside. Thank you for making it, and for keeping it up to date!
- **[vitaGL](https://github.com/Rinnegatamante/vitaGL)** and vitaShaRK by **Rinnegatamante** draw the picture.
- kubridge and SceShaccCgExt by bythos14, openal-soft with isage's Vita changes, libdeflate by Eric Biggers, taiHEN by yifanlu, math-neon, zlib and [VitaSDK](https://vitasdk.org/).
- The letters are Fredoka and Atkinson Hyperlegible Next.
- Much of the code was written with AI and tested by people on real consoles.

The people behind these projects didn't make or check TSTO Vita. Please don't take problems with it to them.

## Licence

Our own code is under the [MIT licence](LICENSE). The libraries keep their own licences, and the finished app as a whole falls under the GPL 3: see [THIRD-PARTY.md](THIRD-PARTY.md). How to build it is in [dev/BUILDING.md](dev/BUILDING.md).

**This is an unofficial, free fan project.** *The Simpsons: Tapped Out* and The Simpsons belong to Electronic Arts and Disney. They didn't make, approve or support this project. PS Vita is a trademark of Sony Interactive Entertainment. No code, pictures, sounds or other files of the game are in this project.
