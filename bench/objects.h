// How many kernel objects the app would have on the Vita (objects.c)
#pragma once
enum {
    OBJECTS_LIMIT = 2048,                        // of the Vita, for one app
    OBJECTS_OTHERS = 250,                        // a guess at what isn't counted: locks made without an init call (the 32 places in
};                                               // libc_pthread.c among them), vitaGL, the sound, the system's own modules
int bench_objects(void);
int bench_objects_most(void);
