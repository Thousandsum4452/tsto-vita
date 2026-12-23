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
