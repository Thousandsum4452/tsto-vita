// See tidy.h.
#include "tidy.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

// Written by older versions; their places are now in logs/ or not needed at all
static const char *const g_old_files[] = {
    "log.old.txt", "dlc-download-log.old.txt",                  // the run before: no longer kept
    "downloaded-from-ea.txt", "no-download",                    // TSTO Vita 0.1.5, dropped
    "test-log.txt",
    // 0.1.7 kept the logs in logs/, where nobody found them
    "logs/game-log.txt", "logs/content-log.txt", "logs/content-report.txt", "logs/fix-folders-report.txt",
};

static const char g_guide[] =
    "What is in this folder (ux0:data/tsto-vita)\n"
    "Written by TSTO Vita each time it starts.\n"
    "\n"
    "NEEDED - do not delete:\n"
    "  game.apk            your copy of the game (Android APK); TSTO Vita sets the game up from it\n"
    "  lib/                the game's program files, taken from game.apk by the setup\n"
    "  setup.txt           says the setup is done (delete it to redo the setup from game.apk)\n"
    "  init-meta.txt       the game's start settings, taken from game.apk by the setup\n"
    "  app/                the game's own files (what it saves, the content unpacked)\n"
    "    packages.bin        what is unpacked, so a start need not check it all (made again if deleted)\n"
    "    livearea/           the picture for the app's page on the home screen (made again if deleted)\n"
    "    ready.bin           what the game reads while it loads, so the next start is faster (made again if deleted)\n"
    "    in-order.bin        more of that, for a very big town (made again if deleted)\n"
    "    way-home.bin        the same for the way home from the friends' map (made again if deleted)\n"
    "    album.bin, .idx     the pictures of your town side by side, so they are there in time: 60 to 320 MB (made again if deleted)\n"
    "    small.bin           a small picture of every building, shown until the real one is there: about 5 MB (made again if deleted)\n"
    "    shaders.bin         the game's shaders, made for the Vita (made again if deleted)\n"
    "    menu-icons.bin      small pictures out of your own game for the START menu (made again if deleted)\n"
    "  sdcard/             the game's \"SD card\" folder\n"
    "  dlc/                the game's content, your own files: DLCIndex.zip, the 4.69 index and the packages\n"
    "  prefs.txt           the game's saved settings\n"
    "  settings.txt        what you chose in the START menu\n"
    "  player.txt          the player's number (made at the first start)\n"
    "  towns/              YOUR TOWNS, a folder for each; the menu shows them:\n"
    "    town.pb             the town as the game last saved it\n"
    "    town-previous.pb    the save before it (used if town.pb is ever lost)\n"
    "    donuts.txt          your donuts\n"
    "    Copy a town's folder to keep a backup; a folder may have any short name. (Up to 0.2.5 the\n"
    "    one town was in server/. It is \"Town 1\" now.)\n"
    "\n"
    "  photos/             pictures of your town that you saved with the game's camera\n"
    "  customization/      your own things; put them in, then pick them in START > Video > Customization\n"
    "    loading-pictures/   PNG or JPG pictures for the loading screen (960 x 544 fills the screen exactly)\n"
    "\n"
    "USED BY THE APP - leave them, they are small:\n"
    "  missing-content.txt         content the game asked for and did not find: copy these files\n"
    "                              into dlc/ (the list is gone when nothing is missing)\n"
    "  bubble.png                  a picture for the app's bubble with the donut from your own game;\n"
    "                              the bubble itself only changes if you put it in (README)\n"
    "  debug-log                   only if you made it: more detail in the game's log\n"
    "  what-is-what.txt            this file\n"
    "\n"
    "LOGS - send these when something goes wrong; safe to delete:\n"
    "  log.txt                     TSTO Vita's log of the last start\n"
    "  log-2.txt ... log-10.txt    of the nine starts before it (2 is the newest of them)\n"
    "\n"
    "SAFE TO DELETE:\n"
    "  anything not named here\n";

void tidy_data_folder(const char *data) {
    char p[512];
    mkdir(data, 0777);
    for (size_t i = 0; i < sizeof g_old_files / sizeof g_old_files[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", data, g_old_files[i]);
        remove(p);
    }
    snprintf(p, sizeof p, "%s/logs", data);
    rmdir(p);                                                   // gone if empty
    snprintf(p, sizeof p, "%s/what-is-what.txt", data);
    FILE *f = fopen(p, "w");
    if (f) { fputs(g_guide, f); fclose(f); }
}
