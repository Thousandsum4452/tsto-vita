# What's new in each build

**Make a backup of your towns before you install any new build.** The [README](README.md#make-a-backup-first) shows how.

## Coming next

- At least 27 frames a second in the fullest places of a very big town.
- No more stutters while you drag a building.
- Coming home from the friends' map faster.
- Choosing your town at the start, without one opening by itself.
- A way to skip time.

## 0.5.6 (31 December 2026): stuck missions say what they wait for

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

## 0.5.5 (30 December 2026): more missions are fixed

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

## 0.5.4 (30 December 2026): the first broken missions are fixed

Some missions could never be finished, in every version until now. This version fixes the first of them, and 0.5.5 goes on with it.

How to fix your missions:

- Open your town. When it is level 5 or higher, the game asks once if it may fix them. Choose “Fix them”.
- It first makes a copy of your town. After that it works by itself, in all your towns.
- Did you say no? You can still do it later, in START > Cheats > Fix missions.

Which missions:

- “Denouement” began before its first parts. It now starts again when it is its turn.
- “Add friends” and “Welcome to EA!” need servers that are gone. They now count as done, and you get the usual reward.
- “Saturday Night Fever”, “Police Tank” and “Who Needs the Kwik-E-Mart?” could get stuck at the Kwik-E-Mart. Now they go on.

Based on test builds that ran on a real Vita, in the biggest test town (8,700 buildings): 30 frames a second when the map stands still, 28 on average while it moves, and 25 zoomed far out.

Also fixed:

- Pads, roads and pavement show at once when you have laid them. Often they stayed invisible until you opened the tool again.
- Much shorter stops in very big towns: when you finish laying, when you put down something from Group Storage, and when you open the inventory.
- No more bad stutter for a second or two after a mission begins or ends, and after a new level.
- Laying roads and pads keeps up when you press fast or hold the D-pad.
- A dirt road no longer turns into the one with wooden edges when you start the game again.

New:

- START > Video > Frame rate: a steady 30, or up to 60 where the Vita can do it.
- START > Video > Smooth map (test): the map moves more smoothly in big towns. People move as often as before. It is off at first.
- START > Video > Compressed pictures (test): the pictures of buildings take half the memory. It is off at first, and needs a restart.
- While you move buildings, square puts the D-pad in the row of roads, pavements and water. Circle goes back.

Better:

- The scratch ticket is twice as big, in the middle of the screen.
- The speed test moves all the time. Only circle and START end it.
- More pictures of buildings stay ready when there is free memory.

## 0.5.3 (27 December 2026)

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

## 0.4.8 (26 December 2026)

Tried on a real Vita. Some bugs were found and are being fixed now, so keep a backup of your towns. The numbers below are from the PC test setup, with very big towns.

Fixed:

- What you did last is no longer lost when you close the app while it is still saving.
- Donuts and settings can't be damaged any more when the battery runs out during a save.
- No more strip of another picture at the edge of a building, and no building that stays blurred.
- A damaged file on the memory card is noticed and made again.
- There is always room left on the memory card for your saves.

Faster:

- Coming home from the friends' map to a very big town: 16 seconds, it was 53. From the second trip on. It takes about 40 MB more on the card for the biggest town.
- Selecting an area for the first time starts without a pause.
- Buildings also appear in time when you play more than one very big town. Their pictures may take up to 320 MB on the card now, it was 160.

## 0.4.7 (26 December 2026)

This version was not online by itself. All of it is in 0.4.8.

Fixed:

- Buildings no longer come late again after you have already seen them.
- More buildings show a slightly blurred picture until the real one is there. In your first session there are only a few: they are made while you play.

Faster:

- The map moves more smoothly in very big towns, because a second core of the Vita helps with drawing. It looks the same.
- A very big town opens faster: 43 seconds, it was 68. This starts at the second start after an update, or the third after a new installation.
- Drawing an area with the selection tool is about three times as fast. When you let the area go, there is still a stop of one to two seconds in the biggest town.

New:

- A speed test: START > Video > Speed test. The camera moves over your town for a minute and shows the frames a second. Any button stops it.

## 0.4.6 (25 December 2026)

Tried on a real Vita, and it works well. The numbers below are from the PC test setup, with the biggest test town (8,700 buildings).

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

## 0.4.5 (25 December 2026)

Tried on a real Vita in the biggest test town (8,700 buildings), for 34 minutes: 27 frames a second on average. Mostly 25 to 30, 15 to 20 in the busiest minutes, with short drops to 5 and a few stops of 1 to 3 seconds. Then it crashed in a save, because the memory was full. The town from the save before it stays on the card.

- The crash in a save of a very big town comes later now (after 34 minutes, it was 10), but it isn't gone yet. See 0.4.6.
- A crash on the way to the friends' map and back is fixed. (Checked on the PC test setup.)
- Buildings appear in time when you move the map. The pictures of your town are put side by side in one file while you play. So the first session is still the slowest. The file takes 60 to 170 MB on the card.
- Smoother: up to now quick and slow pictures came in turns, which looked like a stutter.
- Very big towns run at 30 frames a second at best. Small and empty towns can be faster.

## 0.4.4 (25 December 2026)

Tried on a real Vita in the biggest test town, for 10 minutes: 27 to 31 frames a second, with small stutters. Then it crashed in a save.

- The game no longer freezes after you give jobs at a depot (metal, plastic, glass) in a big town.
- The tool to select an area runs smoothly.
- Five sizes for the game's buttons, without a restart. The town and the picture stay as they are.
- While you move buildings, hold L to press the four buttons at the lower left with the D-pad.
- The buttons of the Vita are shown in more windows.
- The START menu shows small pictures from your own copy of the game.

## 0.4.3 (25 December 2026)

Tried on a real Vita in the biggest test town: 17 minutes without a crash.

- The touch screen takes every tap. Before, a tap was lost when your finger rolled a little.
- Roads, pavements and rivers can be laid with the D-pad.
- A tidier START menu, with pages for cheats and video.

## 0.4.2 (24 December 2026)

Tried on a real Vita in the biggest test town: 27 to 30 frames a second, open after 75 seconds, no crash.

- The buttons for EA's account in the friends' window no longer crash the game.
- The frame around the chosen button fits the button.
- A donut picture for the app's bubble on the home screen, made from your own copy of the game.

## 0.4.1 (24 December 2026)

Started on a real Vita: the biggest test town (8,700 buildings) opens in 79 seconds. The fixes below were checked on the PC test setup.

- The beams of noise that came from the mountains at the edge of a town are gone. They also made the game slow wherever they were.
- Buildings appear sooner when you move the map.
- The game's title on the app's home screen page sits in the middle, above the start button. Making that picture no longer holds up the first start.

Still to do: in a very big town, picking up a building can still stop the picture for a second or two. The biggest towns use almost all memory the Vita has.

## 0.4.0 (24 December 2026)

- The app's page on the home screen shows the game's own title picture. The app makes it on your Vita at the first start, out of your own copy of the game.

## 0.3.9 (24 December 2026)

Tried on a real Vita in the biggest test town: 28 to 30 frames a second when the map stands still, and mostly 24 to 30 while it moves. It opens in 77 to 90 seconds. No crash.

- A steady 30 frames a second where the Vita can hold it. Smaller towns can be faster.
- Turning, moving and putting down buildings no longer stops a very big town for seconds.
- People and animated buildings are read ahead while the map moves, so the picture stops less.
- The buttons in the corners show their sign: triangle for "build", circle for the open row of tasks.
- The frame around the chosen button is as big as the button, and no longer covers the text above it.
- A save no longer stops the game for seconds.

## 0.3.8 (24 December 2026)

Tried on a real Vita in the biggest test town (8,700 buildings), for about 7 minutes of play: 24 frames a second on average, between 14 and 32. Before, it was 7 to 9. It didn't crash, and every save worked.

- The biggest towns run about three times as fast.
- Performance mode: in very big towns the picture goes first, and people and animations take bigger steps. It is on from the start. START > Performance mode.
- Very big towns no longer drop to 1 frame a second after some quests. (Found and fixed on the PC test setup.)
- A very big town is saved when you pause for a moment or close the START menu, and at the latest every 4 minutes. Before, each save stopped the game for up to a second, every 30 seconds. Close with START > Save and close, so that nothing is lost.

Still to do: in a very big town, turning or putting down a building stops the picture for 2 to 3 seconds, and leaving the edit mode for about 10. Opening it takes almost 2 minutes.

## 0.3.7 (23 December 2026)

- Very big towns have all their sounds again, such as those of places and the music of events.

## 0.3.6 (23 December 2026)

- Far less is read from the memory card while you play in a big town.
- What you did last in a very big town is saved when you close it.

## 0.3.5 (23 December 2026)

- You bring your own content files. The app tells you which ones are missing and where to put them.

## 0.3.4 (23 December 2026)

- The biggest towns no longer crash the whole console when memory runs out, and they run faster.
- Buildings in big towns and on the friends' map look right again.
- A menu for the sticks: how fast they are, a guard against drift, and swapping the two. START > Controls > Sticks.

## 0.3.3 (23 December 2026)

- Big towns no longer run out of memory at their first save on the test setup. They can still crash on a real Vita.
- The D-pad collects and opens friends, daily tasks and tasks. Prefer touch? START > Screen buttons.
- When you move buildings, the D-pad goes from building to building.
- Options before you open a town, in the last row of "My towns".

## 0.3.2 (23 December 2026)

- The biggest towns use less memory while they open.
- Four styles for the menus: START > Menu look.

## 0.3.1 (23 December 2026)

- Moving over the whole map of a very big town no longer fills the memory.
- Buttons and sticks can be switched off, for example a stick that drifts.

## 0.3.0 (23 December 2026)

- Play with buttons and sticks, and choose which button does what.
- A sharper picture.
- Free donuts.
- Events, by the calendar or the one you choose.
- Jobs go on while the app is closed or the Vita sleeps.
- Far fewer pauses, and faster loading.

## 0.2.9 (23 December 2026)

- Missing buildings are back.
- The way home from another town no longer crashes.
- Talking, buttons and saving stop the picture less often.

## 0.2.8 (22 December 2026)

- Choose, make, copy and delete towns in a menu while the game loads.
- A bar shows how far the loading is.

## 0.2.7 (22 December 2026)

- Music and sounds.

## 0.2.6 (22 December 2026)

- Faster loading, bigger buttons, and quick taps are no longer missed.
- More than one town, and a menu on START.

## 0.2.5 (22 December 2026)

- The first build that plays: a town, the tutorial and saving.

## 0.1.0 to 0.2.4 (20 to 22 December 2026)

- First tests: starting the game, reading its files, the built-in server and logging in.
