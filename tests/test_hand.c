// The second hand (src/core/hand.c): everything is done, once, in the order it was given, and hand_wait() really waits.
#include "../src/core/hand.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <string.h>

static int g_passed, g_failed;
#define CHECK(x) do { if (x) g_passed++; else { g_failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static int g_next, g_wrong;
typedef struct { int number; char text[40]; } Args;
static void in_order(const void *args) {
    const Args *a = args;
    char want[40];
    snprintf(want, sizeof want, "number %d", a->number);
    if (a->number != g_next || strcmp(a->text, want)) g_wrong++;
    g_next++;
}
static void takes_long(const void *args) { plat_sleep_ms((unsigned)*(const int *)args); g_next++; }

int main(void) {
    hand_wait();                                 // (nothing was ever given)
    for (int i = 0; i < 5000; i++) {             // more than there is room for at a time
        Args a = { .number = i };
        snprintf(a.text, sizeof a.text, "number %d", i);
        hand_do(in_order, &a, sizeof a, 0);
        memset(&a, 0xee, sizeof a);              // (it was copied)
    }
    hand_wait();
    CHECK(g_next == 5000 && !g_wrong);
    CHECK(hand_count().done == 5000);
    g_next = 0;
    for (int i = 0; i < 40; i++) { const int ms = 5; hand_do(takes_long, &ms, sizeof ms, 1000); if (i % 4 == 3) hand_wait(); }
    CHECK(g_next == 40 && hand_left_us() == 0);
    const int ms = 20;
    const uint64_t begun = plat_ms();
    for (int i = 0; i < 4; i++) hand_do(takes_long, &ms, sizeof ms, 4000);
    CHECK(plat_ms() - begun < 15);               // (whoever gives it doesn't wait)
    CHECK(hand_left_us() > 30000);               // (it has learned how long such a thing takes)
    hand_wait();
    CHECK(g_next == 44 && plat_ms() - begun >= 80 && hand_left_us() == 0);
    printf("the second hand: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed != 0;
}
