#pragma once
// Counters kept by the bench's fake graphics and sound, printed by the bench run.
typedef struct {
    unsigned long draws, clears, shaders, programs, textures, tex_uploads, tex_pixels, buffer_bytes, shader_bytes;
    float clear_color[4];
} FakeGlStats;
typedef struct { unsigned long bytes, plays; } FakeAlStats;
extern FakeGlStats g_fake_gl;
extern FakeAlStats g_fake_al;
