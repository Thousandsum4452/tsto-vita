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

int main(void) {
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
    printf("touch tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
