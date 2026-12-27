// Vulkan renderer: PBR models from coverline.pak, a head-tracked window camera, sprites and a 2D overlay.
#pragma once
#include "base.h"

constexpr int OUT_W = 1920, OUT_H = 1080; // the overlay's layout size, whatever the screen's
constexpr int BONES = 52;

struct Look {
    v3 colour = {1, 1, 1}; // tints the paintable parts
    float glow = 0;        // light added in `colour`
    float tile = 0;        // > 0: textures repeat every `tile` metres of world space
    int mat = -1;          // replaces every material of the mesh
    bool shadow = true;
};
struct Bounds { v3 lo, hi; };
enum SpriteKind : u32 { SPR_FIRE, SPR_SMOKE, SPR_GLOW, SPR_STREAK, SPR_FLASH, SPR_WAVE };
struct Sprite {
    v3 p;
    float size;
    v3 colour;
    float alpha;
    v3 v = {0, 0, 0}; // streaks: their whole length
    float age = 0;    // 0..1
    SpriteKind kind;
    float seed = 0, spin = 0, pad = 0;
};

/**
 * The screen is a window `window` metres in front of `pos`; `eye` is where the
 * player's head is relative to pos (right, up, back). Moving the head shifts the
 * view the way it would through a real window.
 */
struct Camera {
    v3 pos = {0, 0, 0};
    float yaw = 0, pitch = 0, roll = 0;
    float fov = 44 * RAD; // vertical, from pos
    v3 eye = {0, 0, 0};
    float window = 3;
    xf basis() const; // columns: right, up, back
    v3 origin() const { return pos + basis().dir(eye); }
    /** Direction from origin() through a point in screen fractions (0..1). */
    v3 ray(float sx, float sy) const;
    /** World to screen fractions; false when behind the camera. */
    bool project(v3 p, float &sx, float &sy) const;
};

// ---- resources
int mesh(const char *name);
int material(const char *name);
const Bounds &mesh_bounds(int mesh);
struct Bone { char name[24]; int parent; v3 t; float q[4]; float inv[12]; } __attribute__((packed));
const Bone *skeleton(int index);
struct Clip { int frames; const float *row; }; // per frame: pelvis position, then a quaternion per bone; 30 fps
Clip clip(const char *name);
struct Sound { int samples; const int16_t *data; };
Sound sound(const char *name);

// ---- frame
struct Environment {
    v3 sun_dir, sun, fog;
    float fog_density, wet, vignette, hurt;
};
extern Environment g_env;
/** Sky brightness in a direction, on the CPU; for baking. */
v3 sky_radiance(v3 dir);
/** Irradiance volume: three RGBA16F images (one per colour, spherical harmonics in RGBA). */
void render_volume(v3 lo, v3 size, int nx, int ny, int nz, const void *data);

bool assets_open(const char *path);
bool render_init(int out_w, int out_h, float scale);
/** Placed for good; all of these come before the first frame. */
void draw_static(int mesh, const xf &t, const Look &look);
void frame_begin(const Camera &cam, float dt, bool cut);
/** A key above 0 names the object across frames, for motion blur-free anti-aliasing. */
void draw(int mesh, const xf &t, const Look &look, int key = 0);
/** `bones`: BONES world transforms, already multiplied by the inverse bind pose. */
void draw_skinned(int mesh, const xf *bones, const Look &look, int key);
void light(v3 p, v3 colour, float range);
void sprite(const Sprite &s);
void decal(v3 p, v3 n, float size);
void decals_clear();

// 2D overlay, in 1920x1080 pixels. Colours are 0xAARRGGBB.
void ui_rect(float x, float y, float w, float h, u32 colour, float skew = 0);
void ui_ring(float x, float y, float radius, float thickness, u32 colour);
void ui_disc(float x, float y, float radius, u32 colour);
/** Fades from colour at the left edge to transparent at `reach` pixels. */
void ui_shade(u32 colour, float reach);
enum Font : u8 { FONT_S, FONT_M, FONT_L, FONT_XL, FONT_COUNT };
enum Align : u8 { LEFT, CENTRE, RIGHT };
float ui_text(Font f, float x, float baseline, const char *s, u32 colour, Align a = LEFT, bool shadow = true);
float ui_width(Font f, const char *s);

/** Renders everything queued since frame_begin and shows it. */
void frame_end();
/** 3D resolution as a fraction of the screen's. */
void render_scale(float scale);
float render_scale();
struct RenderStats { int draws, tris, width, height; float gpu_ms, pass_ms[8], cpu_ms; };
extern RenderStats g_stats;
/** Test builds: the last frame as 8-bit RGBA. */
bool render_capture(u32 *rgba, int &w, int &h);
double clock_ms();
