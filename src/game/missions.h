#pragma once
// The game's missions, for finding out why one can't be finished: Cheats > Missions of the START menu (missions.c).
//
// A person gives missions, a mission has parts ("Pt. 1", "Pt. 2"), and a part has things it needs and tasks. Everything is read out of the
// running game when the page is opened, and only good until the game goes on.
#include "../loader/so_loader.h"
#include <stdbool.h>
#include <stddef.h>

// The people: first some that are none. ALL: from A to Z; RUNNING: what the town is at now; NOBODY: nobody gives them; HIDDEN: helpers of the game that nobody sees
typedef enum { MISSIONS_ALL, MISSIONS_RUNNING, MISSIONS_NOBODY, MISSIONS_HIDDEN, MISSIONS_PEOPLE } MissionGroup;
bool missions_open(void);                        // false: no town, or not the library this was written for
void missions_close(void);                       // the lists aren't needed any more
int missions_people(void);
const char *missions_person(int person);
const char *missions_face(int person);           // the file of his head among the game's pictures (gameicons_face); NULL: none
int missions_of(int person);                     // how many he has
const char *missions_name(int person, int mission, int part);                // in the game's scripts; NULL: there is no such part
void missions_title(int person, int mission, char *out, size_t n);
int missions_parts(int person, int mission);
char missions_letter(int person, int i);         // that mission's first letter; person -1: of the person i

typedef enum { PART_NOT_YET, PART_CAN_BEGIN, PART_RUNS, PART_DONE } PartState;
PartState missions_part(int person, int mission, int part, char *title, size_t n);           // title: "Pt. 2 ..."

// One part
enum { PART_LINES = 24 };
typedef enum { LINE_NEED, LINE_TASK } LineKind;
typedef enum { LINE_MISSING, LINE_OK, LINE_ANY } LineState;                  // ANY: a task to do for which any job of that person counts, since the one it names isn't in the game
typedef struct {
    PartState state;
    int times, missing, tasks_left, n;           // so often done; needs that aren't met; tasks that aren't done
    bool speaks;                                 // somebody is still talking, before or after the tasks, or is about to:
    char tap[40];                                // he waits with a "!" until he is tapped; "": nobody
    struct { LineKind kind; LineState state; int task; char text[64]; } line[PART_LINES];           // task: which one
} PartLook;
void missions_look(int person, int mission, int part, PartLook *out);

// START_FAIR: only when all it needs is there, as in the game. START_ANYWAY: without, and at once. The part begins from its start, also when it was done or runs
typedef enum { START_FAIR, START_ANYWAY } StartHow;
bool missions_start(int person, int mission, int part, StartHow how);
bool missions_finish(int person, int mission, int part, int task);           // that one, as if it were done; -1: all of them

bool missions_where(const char *name, int *person, int *mission, int *part);           // by its name in the scripts

// Missions that can never be finished (which and why: missions.c). Nothing is changed before the player has said so
typedef enum { FIX_NOT_ASKED = -1, FIX_OFF, FIX_ON } FixChoice;
FixChoice missions_fix_choice(void);
void missions_fix_choose(FixChoice c);           // ON: from then on they are looked for by themselves as well
int missions_stuck(void);                        // how many there are in this town now
bool missions_why(const char *name, char *why, size_t n);          // what stops this one now, as it runs; false: nothing
int missions_waiting(char *out, size_t size);     // those that run and are all right, but wait for somebody or something: how many; out: a line about the first
int missions_fix(void);                          // puts them right; how many it were

void missions_new_frame(void);                   // says in the log how the ones that were started get on
void missions_apply(const SoModule *scorpio);
