#pragma once
// The Vita's buttons, and what each is for in the game: that can be chosen in the START menu (buttons.c). What is done with
// them is in pad.c.
#include <stdbool.h>

typedef enum {
    PAD_UP, PAD_RIGHT, PAD_DOWN, PAD_LEFT, PAD_CROSS, PAD_CIRCLE, PAD_SQUARE, PAD_TRIANGLE, PAD_L, PAD_R, PAD_SELECT, PAD_START, PAD_BUTTONS,
    PAD_NONE = PAD_BUTTONS                       // for something that no button does
} PadButton;

typedef enum { DO_TAP, DO_BACK, DO_BUILD, DO_MOVE, DO_TASKS, DO_ZOOM_OUT, DO_ZOOM_IN, DO_TURN, DO_STORE, PAD_USES } PadUse;
typedef enum { TOWN = 1, EDIT = 2, HOLDING = 4, WINDOW = 8, ANYWHERE = 15 } PadPlace;     // EDIT: the game's mode for moving buildings
const char *pad_use_name(PadUse use);
int pad_use_places(PadUse use);                  // where it can be done: PadPlace, added up
PadButton pad_button(PadUse use);                // or PAD_NONE
void pad_choose(PadUse use, PadButton button);   // cross to SELECT. No two things share a button at the same time: another one makes room
void pad_choose_none(PadUse use);
void pad_choose_usual(void);
// The sticks and the D-pad always do the same, or nothing: a stick that drifts can be switched off
typedef enum { WAY_MAP, WAY_POINTER, WAY_PICK, PAD_WAYS } PadWay;            // left stick, right stick, D-pad
bool pad_way(PadWay way);
void pad_way_set(PadWay way, bool on);
// START > Controls > Sticks. Speed and dead zone belong to the stick (0: left, 1: right), whatever it does; steps of 0 to stick_steps()
typedef enum { STICK_SPEED, STICK_DEAD, STICK_SETTINGS } StickSetting;       // how fast; how far it has to be pushed before it counts (against drifting)
int stick_steps(StickSetting what);
int stick_step(int stick, StickSetting what);
int stick_percent(int stick, StickSetting what);
void stick_set(int stick, StickSetting what, int step);
bool sticks_swapped(void);                       // the right one moves the map, the left one the pointer
void sticks_swap(bool swapped);
void sticks_usual(void);
int stick_of(PadWay way);                        // which one does it: WAY_MAP or WAY_POINTER
// In: the left and the right stick, -1 to 1. Out: what moves the map and what moves the pointer; 0 when it isn't pushed enough, or switched off
void sticks_read(float *left_x, float *left_y, float *right_x, float *right_y);
float stick_push(PadWay way, float v);           // from there on slowly more, times its speed
// How the game's buttons are on the screen (START > Screen buttons): some of them in a cross for the D-pad (hud.c), or all as the game has them, for touch
bool pad_cross_wanted(void);
void pad_cross_want(bool cross);
