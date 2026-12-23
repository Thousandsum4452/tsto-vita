#pragma once
// How the console's main memory is shared out, in MB. An app gets some 350 MB in all, and 112 MB of video memory.
//
// The C heap is one block taken at the start: the game's things and ours. With all the content installed a new town needs 175 MB of it, the
// biggest town we know (7,861 buildings) 230 MB. The game's libraries take 31 MB.
// vitaGL gets the rest but for KEEP_FREE_MB, which is for the stacks of the threads and for the system, and all the video memory. In there are the game's
// pictures, 89 MB at most, and what vitaGL needs itself. It wants 32 MB for the vertices of three frames; the game
// never had more than a quarter of a megabyte in one.
// The shapes of the buildings (src/game/faraway.c) are in there as well. The game keeps every one it ever made: 130 MB after a walk over the biggest
// town. From SHAPES_MB on, those of the buildings far away are given back (and those that look the same share their corners: src/game/shapes.c); from SHAPES_LEAST_MB on once memory has run short.
// (Up to 0.2.9: 240 MB for the heap, and those 32 MB. Up to 0.2.5: 40 MB kept free, when threads that had ended kept their stacks.)
// The biggest town needs more than its heap. For that there are FAST_MB of the memory that would be vitaGL's third kind ("phycont", 26 MB); in its own
// kind the processor's cache is left out, so everything the game reads there is slower.
// (0.3.3: 264 MB for the heap and 30 kept free, of which 22 were never used.)
enum { HEAP_MB = 274, KEEP_FREE_MB = 20, FAST_MB = 20, VERTICES_MB = 6, SHAPES_MB = 32, SHAPES_LEAST_MB = 12 };
