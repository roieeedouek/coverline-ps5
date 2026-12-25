// Multithreaded AVX2 software renderer: textured, fogged, shadow-mapped triangles,
// soft sprites and an anti-aliased 2D overlay. Output is 1920x1080 RGBA.
#pragma once
#include "base.h"

constexpr int OUT_W = 1920, OUT_H = 1080;
constexpr int MAX_THREADS = 16;

struct Tex {
    int w, h, levels; // power-of-two sizes
    u32 *mip[11];
};
struct Vert {
    v3 p, n;
    float u, v;
    v3 amb; // baked ambient light (static meshes only)
};
struct Mesh {
    Vert *v;
    u16 *idx;
    int nv, nt;
    v3 centre;
    float radius;
};
struct Look {
    v3 colour = {1, 1, 1};
    const Tex *tex = nullptr;
    float glow = 0; // 1 = ignores lighting
};
enum SpriteKind : u8 { SPR_FIRE, SPR_SMOKE, SPR_GLOW };
struct Sprite {
    v3 p;
    float size, alpha;
    v3 colour;
    SpriteKind kind;
};

struct Camera {
    v3 pos = {0, 0, 0};
    float yaw = 0, pitch = 0, roll = 0;
    float fov = 44 * RAD; // vertical
    xf basis() const; // columns: right, up, back
    /** Direction through a point in screen fractions (0..1). */
    v3 ray(float sx, float sy) const;
    /** World to screen fractions; false when behind the camera. */
    bool project(v3 p, float &sx, float &sy) const;
};

// ---- jobs ----
void jobs_start(int threads);
/** Detached thread with a roomy stack: console defaults can be small. */
bool thread_start(void *(*fn)(void *), void *arg);
int jobs_threads();
/** Runs fn(arg, index, thread) for index 0..count-1 across all threads and waits. */
void jobs_run(void (*fn)(void *, int, int), void *arg, int count);

// ---- resources ----
Tex *tex_make(int w, int h, const u32 *pixels);
/** Quads/tris are appended to a growing scratch builder, then frozen into a Mesh. */
struct Builder {
    Vert *v = nullptr;
    u16 *idx = nullptr;
    int nv = 0, ni = 0, cv = 0, ci = 0;
    int vert(v3 p, v3 n, float u = 0, float w = 0);
    void tri(int a, int b, int c);
    void quad(v3 origin, v3 du, v3 dv, v3 n, float u0, float v0, float u1, float v1, int su = 1, int sv = 1);
    Mesh *finish();
};
Mesh *mesh_box();      // unit cube centred on the origin
Mesh *mesh_sphere();   // radius 1
Mesh *mesh_cylinder(); // radius 1, height 1, along Y, capped
Mesh *mesh_dome();     // upper half sphere plus a little, radius 1
Mesh *mesh_capsule(float length_over_radius); // radius 1, along Y
Mesh *mesh_cone();     // radius 1, height 1, along Y

// ---- frame ----
struct Environment {
    v3 sun_dir, sun, sky, ground, fog;
    float fog_near, fog_far;
    int point_count;
    struct { v3 p, c; float range; } point[4];
};
extern Environment g_env;
v3 ambient_at(v3 p, v3 n);

void render_init();
void frame_begin(const Camera &cam);
void draw(const Mesh *m, const xf &t, const Look &look, bool shadow = true);
/** Pre-placed mesh with baked ambient; identity transform. */
void draw_static(const Mesh *m, const Look &look, bool shadow = true);
void sprite(const Sprite &s);

// 2D overlay, in 1920x1080 pixels. Colours are 0xAARRGGBB.
void ui_rect(float x, float y, float w, float h, u32 colour, float skew = 0);
void ui_ring(float x, float y, float radius, float thickness, u32 colour);
void ui_disc(float x, float y, float radius, u32 colour);
void ui_vignette(u32 colour);
/** Fades from colour at the left edge to transparent at `reach` pixels. */
void ui_shade(u32 colour, float reach);
enum Font : u8 { FONT_S, FONT_M, FONT_L, FONT_XL, FONT_COUNT };
enum Align : u8 { LEFT, CENTRE, RIGHT };
float ui_text(Font f, float x, float baseline, const char *s, u32 colour, Align a = LEFT, bool shadow = true);
float ui_width(Font f, const char *s);
/** Font pixels, for painting labels into textures. */
void font_blit(Font f, u32 *dst, int w, int h, int x, int baseline, const char *s, u32 colour);

/** Renders everything queued since frame_begin. `present_band` receives finished rows. */
void frame_end(void (*present_band)(const u32 *pixels, int y0, int y1));
/** 3D resolution divisor steps: 0 = 1920x1080, 1 = 1600x900, 2 = 1280x720. */
void render_quality(int level);
int render_quality();
struct RenderStats { int tris, draws; float geometry_ms, shadow_ms, colour_ms, post_ms; };
extern RenderStats g_stats;
double clock_ms();
