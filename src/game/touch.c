// From what the touch screen saw to what the game is told.
//
// Up to 0.2.5 the screen was looked at once a frame. A quick tap that came and went between two frames was never
// seen, the more easily the slower the frames. Now every moment the screen recorded (60 a second) comes in here, in order.
// The game only looks at its fingers once a frame, so one that comes and goes within a frame goes up in the next.
#include "touch.h"
#include "game.h"
#include <stdbool.h>
#include <string.h>

enum { FINGERS = 10, QUEUE = 128, DOWN = 0, MOVE = 1, UP = 2, OF_THE_BUTTONS = -1 };
typedef struct { uint8_t what, finger; int16_t x, y; } Event;
typedef struct { bool used; int id, x, y; } Finger;
static Finger g_fingers[FINGERS];                // as the last sample left them; the game's own number is the place
static Event g_queue[QUEUE];
static int g_n;

static bool add(int what, int finger, int x, int y) {
    // A finger's moves within a frame become one. A full queue only takes fingers going up: for those there is always room
    if (what == MOVE && g_n && g_queue[g_n - 1].what == MOVE && g_queue[g_n - 1].finger == finger) g_n--;
    if (g_n >= (what == UP ? QUEUE : QUEUE - FINGERS * 2)) return false;
    g_queue[g_n++] = (Event){ (uint8_t)what, (uint8_t)finger, (int16_t)x, (int16_t)y };
    return true;
}

void touch_sample(uint64_t at, const TouchPoint *p, int n) {
    static uint64_t last;
    if (at <= last) return;                      // seen before
    last = at;
    bool there[FINGERS] = { false };
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (k < FINGERS && !(g_fingers[k].used && g_fingers[k].id == p[i].id)) k++;
        bool fresh = k == FINGERS;
        if (fresh) for (k = 0; k < FINGERS && (g_fingers[k].used || there[k]); k++) {}
        if (k == FINGERS) continue;
        bool moved = g_fingers[k].x != p[i].x || g_fingers[k].y != p[i].y;
        if (fresh && !add(DOWN, k, p[i].x, p[i].y)) continue;                // (it is a new one again in the next sample)
        g_fingers[k] = (Finger){ true, p[i].id, p[i].x, p[i].y };
        there[k] = true;
        if (!fresh && moved) add(MOVE, k, p[i].x, p[i].y);
    }
    for (int k = 0; k < FINGERS; k++) {
        if (!g_fingers[k].used || there[k] || g_fingers[k].id == OF_THE_BUTTONS) continue;
        g_fingers[k].used = false;
        add(UP, k, g_fingers[k].x, g_fingers[k].y);
    }
}

void touch_finger(bool down, int x, int y) {
    int k = 0, free = FINGERS;
    while (k < FINGERS && !(g_fingers[k].used && g_fingers[k].id == OF_THE_BUTTONS)) { if (!g_fingers[k].used && free == FINGERS) free = k; k++; }
    if (k == FINGERS) {
        if (!down || free == FINGERS || !add(DOWN, free, x, y)) return;
        k = free;
    } else if (!down) add(UP, k, g_fingers[k].x, g_fingers[k].y);
    else if (g_fingers[k].x != x || g_fingers[k].y != y) add(MOVE, k, x, y);
    g_fingers[k] = (Finger){ down, OF_THE_BUTTONS, x, y };
}

void touch_deliver(void) {
    bool changed[FINGERS] = { false };           // went down or up in this frame: what follows waits for the next
    int kept = 0;
    for (int i = 0; i < g_n; i++) {
        Event e = g_queue[i];
        if (changed[e.finger]) { g_queue[kept++] = e; continue; }
        if (e.what != MOVE) changed[e.finger] = true;
        game_touch(e.what, e.finger, e.x, e.y);
    }
    g_n = kept;
}

void touch_lift_all(void) {
    for (int k = 0; k < FINGERS; k++) if (g_fingers[k].used) { g_fingers[k].used = false; add(UP, k, g_fingers[k].x, g_fingers[k].y); }
    while (g_n) touch_deliver();
}

// The game knows a finger by its place: "the one that was at x, y is at ... now", "the one at x, y went up". When there is none at exactly that place, it forgets
// all fingers and all they did since the last frame (libscorpio 0x12d11d4). So what it is told has to follow from what it was told before.
//
// And a tap has to stay a tap. Android leaves out moves of 20 pixels or less until a finger has been down a moment; here they are left out until the
// finger has gone further than that once, however long it takes, or a slow tap would be a small drag. A finger that never went that far
// goes up where it came down, as far as the game knows. (Up to 0.4.2 it was told the real place: of all taps with a finger that rolled by 2 pixels none worked.)
static struct { bool down, moves; int x, y; } told[FINGERS];
// The same finger can't come down twice: one that the app itself put on the title screen and one of the player are both number 0. The first has to go up before the second comes
// down, or the game sees a finger that never leaves: it holds something for ever, in the edit mode for one, where no button was left then (up to 0.4.5)
bool touch_was_down(int finger, int *x, int *y) {
    if (finger < 0 || finger >= FINGERS || !told[finger].down) return false;
    *x = told[finger].x;
    *y = told[finger].y;
    told[finger].down = false;
    return true;
}
bool touch_as_told(int what, int finger, int *x, int *y, int *was_x, int *was_y) {
    enum { SMALL = 20 };
    if (finger < 0 || finger >= FINGERS) return false;
    const int dx = *x - told[finger].x, dy = *y - told[finger].y;
    *was_x = told[finger].x;
    *was_y = told[finger].y;
    if (what == DOWN) { told[finger].down = true; told[finger].moves = false; }
    else if (!told[finger].down) return false;
    else if (what == UP) { told[finger].down = false; *x = *was_x; *y = *was_y; }
    else {
        if (dx > SMALL || dx < -SMALL || dy > SMALL || dy < -SMALL) told[finger].moves = true;
        if (!told[finger].moves) return false;
    }
    told[finger].x = *x;
    told[finger].y = *y;
    return true;
}
