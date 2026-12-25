// From the touch screen to the game (src/game/touch.c) on the PC bench: no tap may get lost, and none may reach the game in
// a way it can't see.
#include "../src/game/game.h"
#include "../src/game/touch.h"
#include <stdio.h>
#include <string.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static char g_told[1000];                        // "0d10,20 " = finger 0 down at 10,20
void game_touch(int action, int id, int x, int y) {
    size_t n = strlen(g_told);
    snprintf(g_told + n, sizeof g_told - n, "%d%c%d,%d ", id, "dmu"[action], x, y);
}
static bool frame(const char *want) {
    g_told[0] = 0;
    touch_deliver();
    if (!strcmp(g_told, want)) return true;
    printf("told \"%s\", wanted \"%s\"\n", g_told, want);
    return false;
}
#define SCREEN(at, ...) do { const TouchPoint p_[] = { __VA_ARGS__ }; touch_sample(at, p_, (int)(sizeof p_ / sizeof *p_)); } while (0)

// The game, as it takes what it is told: it finds a finger by the place where it was, and forgets everything when there is none there (libscorpio 0x12d0f10)
static struct { bool down, clicks; int x, y, from_x, from_y; } g_game[10];
static int g_taps, g_drags;
static void game_takes(int what, int id, int x, int y) {
    int was_x, was_y, i = 0;
    if (!touch_as_told(what, id, &x, &y, &was_x, &was_y)) return;
    if (what == 0) { while (g_game[i].down) i++; g_game[i].down = g_game[i].clicks = true; g_game[i].x = g_game[i].from_x = x; g_game[i].y = g_game[i].from_y = y; return; }
    if (what == 2) { was_x = x; was_y = y; }
    while (i < 10 && !(g_game[i].down && g_game[i].x == was_x && g_game[i].y == was_y)) i++;
    if (i == 10) { memset(g_game, 0, sizeof g_game); return; }
    if (what == 1) { g_game[i].x = x; g_game[i].y = y; g_game[i].clicks = false; }
    else { g_game[i].down = false; if (g_game[i].clicks) g_taps++; else g_drags++; }
}
static void rolls(int id, int from_x, int from_y, int dx, int dy, int steps) {
    game_takes(0, id, from_x, from_y);
    for (int i = 1; i <= steps; i++) game_takes(1, id, from_x + dx * i / steps, from_y + dy * i / steps);
    game_takes(2, id, from_x + dx, from_y + dy);
}

int main(void) {
    // A finger that rolls a little is a tap, one that goes far a drag, and none is lost (up to 0.4.2 every tap was that rolled by 2 pixels or more)
    for (int d = -20; d <= 20; d++) { g_taps = g_drags = 0; rolls(0, 300, 200, d, -d / 2, 5); CHECK(g_taps == 1 && !g_drags); }
    for (int d = 21; d < 300; d += 13) { g_taps = g_drags = 0; rolls(1, 300, 200, d, d / 3, 4); CHECK(!g_taps && g_drags == 1); }
    g_taps = g_drags = 0;                                                    // out and back again: a drag; two at once: each its own
    game_takes(0, 0, 50, 50); game_takes(1, 0, 90, 50); game_takes(1, 0, 52, 50); game_takes(2, 0, 51, 50);
    CHECK(!g_taps && g_drags == 1);
    game_takes(0, 0, 10, 10); game_takes(0, 1, 400, 300); game_takes(1, 0, 14, 12); game_takes(1, 1, 300, 300); game_takes(2, 0, 15, 12); game_takes(2, 1, 290, 300);
    CHECK(g_taps == 1 && g_drags == 2);
    game_takes(2, 3, 1, 1);                                                  // one that never came down
    game_takes(1, 3, 100, 100);
    rolls(2, 5, 5, 3, 3, 1);
    CHECK(g_taps == 2);

    // a tap that came and went between two frames: down in this one, up in the next
    SCREEN(10, { 5, 100, 200 });
    touch_sample(11, NULL, 0);
    CHECK(frame("0d100,200 "));
    CHECK(frame("0u100,200 "));
    CHECK(frame(""));
    // the same moments again (the screen gives its last 64 each time): nothing new
    SCREEN(10, { 5, 100, 200 });
    touch_sample(11, NULL, 0);
    CHECK(frame(""));
    // two quick taps within one frame: both arrive, one after the other
    SCREEN(20, { 6, 1, 1 });
    touch_sample(21, NULL, 0);
    SCREEN(22, { 7, 2, 2 });
    touch_sample(23, NULL, 0);
    CHECK(frame("0d1,1 "));
    CHECK(frame("0u1,1 "));
    CHECK(frame("0d2,2 "));
    CHECK(frame("0u2,2 "));
    // two fingers; one moves through several places in a frame: the game hears the last
    SCREEN(30, { 1, 10, 10 }, { 2, 50, 50 });
    CHECK(frame("0d10,10 1d50,50 "));
    SCREEN(31, { 1, 12, 10 }, { 2, 50, 50 });
    SCREEN(32, { 1, 15, 11 }, { 2, 50, 50 });
    CHECK(frame("0m15,11 "));
    SCREEN(33, { 2, 51, 50 });
    CHECK(frame("0u15,11 1m51,50 ") || !strcmp(g_told, "1m51,50 0u15,11 "));
    // a new finger while the other one stays gets the free place
    SCREEN(34, { 2, 51, 50 }, { 9, 80, 80 });
    CHECK(frame("0d80,80 "));
    // before the menu opens every finger goes up; what stays on the glass counts as new afterwards
    g_told[0] = 0;
    touch_lift_all();
    CHECK(!strcmp(g_told, "0u80,80 1u51,50 "));
    // a very long frame: moves may be left out, but every finger that went down goes up
    for (int i = 0; i < 200; i++) {
        SCREEN((uint64_t)(100 + i * 2), { 20 + i, i, i });
        touch_sample((uint64_t)(101 + i * 2), NULL, 0);
    }
    int down = 0, up = 0;
    for (int i = 0; i < 500; i++) {
        g_told[0] = 0;
        touch_deliver();
        down += strchr(g_told, 'd') != NULL;
        up += strchr(g_told, 'u') != NULL;
    }
    CHECK(down == up && down > 40);

    // the finger of the buttons: no sample of the screen lifts it, and it is told once a frame where it is
    touch_finger(true, 300, 200);
    CHECK(frame("0d300,200 "));
    touch_finger(true, 300, 200);
    touch_sample(1000, NULL, 0);
    CHECK(frame(""));
    SCREEN(1001, { 3, 40, 40 });
    CHECK(frame("1d40,40 "));                                                // a real one beside it
    touch_finger(true, 310, 200);
    touch_finger(true, 320, 205);
    CHECK(frame("0m320,205 "));
    touch_finger(false, 0, 0);
    CHECK(frame("0u320,205 "));                                              // it goes up where it was
    touch_finger(false, 0, 0);
    CHECK(frame(""));
    touch_finger(true, 5, 6);                                                // a tap within one frame
    touch_finger(false, 5, 6);
    CHECK(frame("0d5,6 "));
    CHECK(frame("0u5,6 "));
    touch_finger(true, 7, 8);
    g_told[0] = 0;
    touch_lift_all();
    CHECK(strstr(g_told, "u7,8 ") && strstr(g_told, "u40,40 "));
    touch_sample(1002, NULL, 0);
    CHECK(frame(""));
    // One finger that comes down a second time was never seen going up: the game has to be told where that was
    int x = 100, y = 100, was_x = 0, was_y = 0;
    CHECK(!touch_was_down(3, &was_x, &was_y) && touch_as_told(0, 3, &x, &y, &was_x, &was_y));
    x = 180;
    CHECK(touch_as_told(1, 3, &x, &y, &was_x, &was_y));
    CHECK(touch_was_down(3, &was_x, &was_y) && was_x == 180 && was_y == 100);
    CHECK(!touch_was_down(3, &was_x, &was_y) && !touch_was_down(-1, &was_x, &was_y));
    x = 300;
    CHECK(touch_as_told(0, 3, &x, &y, &was_x, &was_y) && touch_as_told(2, 3, &x, &y, &was_x, &was_y) && !touch_was_down(3, &was_x, &was_y));
    printf("touch tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
