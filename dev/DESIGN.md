# How it works

TSTO Vita is a loader. It takes the Android libraries out of the user's own APK, loads them into memory on the Vita and gives them everything Android and the game's servers used to give.

| Folder | What it does |
| --- | --- |
| `src/platform/vita` | the app itself: the start, the menus' buttons and touch, memory, files. `src/platform/bench` is the same for the PC |
| `src/setup` | the first start: takes what is needed out of the APK |
| `src/content` | finds and unpacks the user's content files, and keeps what a loading reads for the next start |
| `src/loader` | loads the game's libraries (32-bit ARM) and links them to our functions |
| `src/android` | Android's C library for the game: memory, files, threads, time |
| `src/jni` | the Java side the game expects |
| `src/game` | starting and drawing the game, buttons and sticks, small repairs, and faster versions of slow functions |
| `src/server` | the built-in server: login, towns, donuts and the content files. It never leaves the app |
| `src/gfx`, `src/audio` | the game's graphics (through vitaGL) and sound (through openal-soft) |
| `src/ui` | the menus: what is in them and how they are drawn |
| `libs` | vitaGL with our changes, and the part of libdeflate that unpacks |
| `bench`, `tests`, `tools` | the PC bench, the tests, and helpers |

## Rules for changes

- Nothing of the game goes into this project or the `.vpk`: no code, pictures, sounds or data. Everything comes from the user's own files, on the user's own Vita.
- The game's checks stay on, also the signature on every content package. `src/game/patches.c` only repairs faults, and first checks the code it replaces.
- Every faster function gives the same answer as the game's own. `CHECK_ORDER=1` on the bench compares them.
- Purchases, Facebook, notifications and telemetry get harmless answers. Nothing is sent anywhere.
- The server is written from what the game asks for. Servers without a licence are not copied.
- Our own code only includes Vita headers in `src/platform/vita` and `src/gfx`, so the rest runs on the bench.

Style: C11, 4 spaces, lines of about 120 characters, and comments that say why.
