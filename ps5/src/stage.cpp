#include "stage.h"

u32 g_seed = 0x1234567;
constexpr float EAST = -90 * RAD;
#define WAVE(a) {a, countof(a)}

static const Spec yard1[] = {{GRUNT, -3.4f, 14, 0, -9, 16, 0, 0, DUCK}, {GRUNT, 3.6f, 15, 0, 9.5f, 16.5f, 0, 0.7f, DUCK}};
static const Spec yard2[] = {{ELITE, 5, 21, 2.6f, 5, 21, 2.6f, 0, DUCK | RISE}, {GRUNT, -1.6f, 18, 0, -4, 27, 0, 0.5f, 0}, {GRUNT, -3.4f, 14, 0, -9, 16, 0, 1.4f, DUCK}};
static const Spec yard3[] = {{RUNNER, 12, 18, 0, -12, 18, 0, 0, 0}, {GRUNT, 3.6f, 15, 0, 9.5f, 16.5f, 0, 0.6f, DUCK}, {ELITE, -5, 21, 2.6f, -5, 21, 2.6f, 1, DUCK | RISE}};
static const Spec crane1[] = {{GRUNT, -4.2f, 13, 0, -9, 15, 0, 0, DUCK}, {GRUNT, 2.8f, 16, 0, 8.5f, 17.5f, 0, 0.4f, 0}, {ELITE, 5.4f, 23, 2.6f, 5.4f, 23, 2.6f, 1, DUCK | RISE}};
static const Spec crane2[] = {{GRUNT, -1.5f, 20, 0, -5, 29, 0, 0, 0}, {GRUNT, 4.4f, 12, 0, 9, 14, 0, 0.5f, DUCK}, {GRUNT, -4.2f, 13, 0, -9, 15, 0, 1, DUCK}, {RUNNER, -12, 17, 0, 12, 17, 0, 1.6f, 0}};
static const Spec crane3[] = {{HEAVY, 1.2f, 17, 0, 6, 28, 0, 0, 0}, {ELITE, -5.4f, 23, 2.6f, -5.4f, 23, 2.6f, 0.8f, DUCK | RISE}, {GRUNT, 4.4f, 12, 0, 9, 14, 0, 1.4f, DUCK}};
static const Spec ware1[] = {{GRUNT, -3.6f, 12, 0, -10, 13, 0, 0, DUCK}, {GRUNT, 3.8f, 14, 0, 10, 15, 0, 0.3f, DUCK}, {GRUNT, 0, 20, 0, -7, 25, 0, 0.9f, 0}};
static const Spec ware2[] = {{ELITE, -5, 26, 3.6f, -12, 26, 3.6f, 0, 0}, {ELITE, 5, 26, 3.6f, 12, 26, 3.6f, 0.8f, 0}, {BOMBER, -1.8f, 21, 0, -8, 24, 0, 1.2f, 0}};
static const Spec ware3[] = {{BOMBER, 3.8f, 14, 0, 10, 15, 0, 0, DUCK}, {GRUNT, -3.6f, 12, 0, -10, 13, 0, 0.4f, DUCK}, {HEAVY, 0.4f, 19, 0, 7, 25, 0, 0.9f, 0}, {RUNNER, -12, 26, 3.6f, 12, 26, 3.6f, 2, 0}};
static const Spec dock1[] = {{GRUNT, -4, 13, 0, -10, 14, 0, 0, DUCK}, {ELITE, 3.6f, 12, 0, 10, 13, 0, 0.3f, DUCK}, {GRUNT, 1, 19, 0, 5, 28.5f, 0, 0.8f, 0}, {GRUNT, -1.6f, 22, 0, -5, 29.5f, 0, 1.2f, 0}};
static const Spec dock2[] = {{HEAVY, -1.4f, 17, 0, -9, 21, 0, 0, 0}, {BOMBER, 6, 20, 1.25f, 10, 22, 1.25f, 0.6f, 0}, {ELITE, 3.6f, 12, 0, 10, 13, 0, 1.3f, DUCK}};
static const Spec dock3[] = {{HEAVY, 1.6f, 15, 0, 9, 19, 0, 0, 0}, {HEAVY, -2, 20, 0, -9, 21, 0, 0.8f, 0}, {ELITE, -4, 13, 0, -10, 14, 0, 1.2f, DUCK}, {RUNNER, 13, 23.5f, 0, -13, 23.5f, 0, 1.8f, 0}};

const Stop g_stops[STOPS] = {
    {"CONTAINER YARD", 0, 0, 0, 1, 45, false, 0, {}, {WAVE(yard1), WAVE(yard2), WAVE(yard3)}},
    {"CRANE YARD", 0, -36, 0, -1, 45, false, 0, {}, {WAVE(crane1), WAVE(crane2), WAVE(crane3)}},
    {"WAREHOUSE", 13, -72, EAST, 1, 50, false, 2, {{0, -60}, {1.5f, -71}}, {WAVE(ware1), WAVE(ware2), WAVE(ware3)}},
    {"LOADING DOCK", 50, -72, EAST, -1, 50, false, 1, {{32, -72}}, {WAVE(dock1), WAVE(dock2), WAVE(dock3)}},
    {"PIER 9", 84, -72, EAST, 1, 80, true, 1, {{66, -72}}, {}},
};

Barrel g_barrels[32];
int g_barrel_count;
Pickup g_pickups[12];
int g_pickup_count;

v3 place(const Stop &s, float r, float f, float y) {
    float a = sinf(s.yaw), c = cosf(s.yaw);
    return {s.x + c * r - a * f, y, s.z - a * r - c * f};
}


struct Solid { xf m; v3 half, colour; float radius; };
static Solid g_solid[2600];
static int g_solids;
static struct { v3 p, c; float range; } g_lamp[40];
static int g_lamps;

enum : int { NO_SOLID = 1, NO_SHADOW = 2 };

static void solid(const xf &m, v3 half, v3 colour) { if (g_solids < countof(g_solid)) g_solid[g_solids++] = {m, half, colour, len(half)}; }
static void lamp(v3 p, v3 c, float range) { if (g_lamps < countof(g_lamp)) g_lamp[g_lamps++] = {p, c, range}; }

static Look paint(u32 hex, const char *mat, float tile = 3) { Look l; l.colour = rgb(hex); l.mat = material(mat); l.tile = tile; return l; }
static Look tint(u32 hex) { Look l; l.colour = rgb(hex); return l; }

/** World-space box centred at p, textured in metres. */
static void box(v3 p, float w, float h, float d, float yaw, const Look &look, int flags = 0) {
    static int cube = mesh("cube");
    xf m = move(p) * roty(yaw);
    if (!(flags & NO_SOLID)) solid(m, {w / 2, h / 2, d / 2}, look.colour * 0.6f);
    Look l = look;
    l.shadow = !(flags & NO_SHADOW);
    draw_static(cube, m * scale(w, h, d), l);
}
/** Box in a stop's local frame; y is its underside. */
static void at(const Stop &s, float r, float f, float y, float w, float h, float d, const Look &l, int flags = 0) {
    box(place(s, r, f, y + h / 2), w, h, d, s.yaw, l, flags);
}
/** A model standing at p; it stops bullets like its bounding box unless told otherwise. */
static void prop(const char *name, v3 p, float yaw, float size = 1, const Look &look = Look(), int flags = 0) {
    int id = mesh(name);
    xf m = move(p) * roty(yaw) * scale(size, size, size);
    draw_static(id, m, look);
    if (flags & NO_SOLID) return;
    Bounds b = mesh_bounds(id);
    v3 c = (b.lo + b.hi) * 0.5f, h = (b.hi - b.lo) * (0.46f * size);
    solid(move(m(c)) * roty(yaw), h, v3{0.3f, 0.28f, 0.25f} * look.colour);
}
static void prop(const Stop &s, const char *name, float r, float f, float y, float yaw, float size = 1, const Look &look = Look(), int flags = 0) {
    prop(name, place(s, r, f, y), s.yaw + yaw, size, look, flags);
}

// ---------- pieces ----------

static int g_paint;
static void container(float x, float y, float z, float yaw, u32 colour, float l = 6.06f) {
    static const int id[4] = {mesh("container0"), mesh("container1"), mesh("container2"), mesh("container3")};
    int skin = g_paint++ * 3 % 4;
    if (g_paint * 7 % 5 < 2) yaw += PI; // doors at either end
    xf m = move(x, y, z) * roty(yaw);
    draw_static(id[skin], m * scale(l / 6.06f, 1, 1), tint(colour));
    solid(move(x, y + 1.3f, z) * roty(yaw), {l / 2, 1.3f, 1.22f}, rgb(colour) * 0.55f);
}
/** A pile of ammunition crates filling w x h x d. */
static void crate(const Stop &s, float r, float f, float w = 1.5f, float h = 1.3f, float d = 1, float y = 0) {
    static const int id[3] = {mesh("crate"), mesh("crate_small"), mesh("crate_old")};
    int nw = max(1, (int)(w / 1.3f + 0.5f)), nh = max(1, (int)(h / 0.45f + 0.5f)), nd = max(1, (int)(d / 0.52f + 0.5f));
    int kind = (int)(rnd() * 2.99f);
    Bounds b = mesh_bounds(id[kind]);
    v3 size = b.hi - b.lo;
    for (int k = 0; k < nh; k++) for (int i = 0; i < nw; i++) for (int j = 0; j < nd; j++) {
        v3 p = place(s, r + ((i + 0.5f) / nw - 0.5f) * w, f + ((j + 0.5f) / nd - 0.5f) * d, y + h * k / nh);
        xf m = move(p) * roty(s.yaw + rnd(-0.025f, 0.025f) + (rnd() < 0.5f ? PI : 0)) * scale(w / nw / size.x * 0.985f, h / nh / size.y, d / nd / size.z * 0.97f);
        draw_static(id[kind], m, Look());
    }
    solid(move(place(s, r, f, y + h / 2)) * roty(s.yaw), {w / 2, h / 2, d / 2}, {0.2f, 0.14f, 0.08f});
}
static void barrier(const Stop &s, float r, float f, float w = 2.2f) {
    static const int id = mesh("barrier");
    int n = max(1, (int)(w / 1.35f + 0.5f));
    for (int i = 0; i < n; i++) {
        xf m = move(place(s, r + ((i + 0.5f) / n - 0.5f) * w, f + rnd(-0.03f, 0.03f), 0)) * roty(s.yaw + (i % 2 ? PI : 0) + rnd(-0.03f, 0.03f)) * scale(w / n / 1.56f, 1, 1);
        draw_static(id, m, Look());
    }
    solid(move(place(s, r, f, 0.55f)) * roty(s.yaw), {w / 2, 0.55f, 0.2f}, {0.4f, 0.37f, 0.33f});
}
static void barrel(int stop, float r, float f) { g_barrels[g_barrel_count++] = {place(g_stops[stop], r, f, 0.5f), stop, true}; }
static void pickup(int stop, float r, float f, PickupKind k) {
    g_pickups[g_pickup_count++] = {place(g_stops[stop], r, f, 1.35f), stop, k, true};
    prop(g_stops[stop], "barrel_rust", r, f, 0, 0.4f, 1.06f, Look(), NO_SOLID);
    solid(move(place(g_stops[stop], r, f, 0.5f)) * roty(g_stops[stop].yaw), {0.33f, 0.5f, 0.3f}, {0.1f, 0.15f, 0.25f});
}
static void crane(float x, float z, float yaw = 0) { prop("crane", {x, 0, z}, yaw, 1, tint(0xc8402a), NO_SOLID); }
/** Loaded pallet, about a metre and a half tall at most. */
static void pallet(v3 p, float yaw, int kind) {
    prop("pallet", p, yaw, 1.05f);
    xf m = move(p) * roty(yaw);
    if (kind == 0) for (int i = 0; i < 6; i++) prop("carton", m({(i % 2 - 0.5f) * 0.55f, 0.15f + i / 4 * 0.54f, (i / 2 % 2 - 0.5f) * 0.5f}), yaw + rnd(-0.06f, 0.06f), rnd(0.72f, 0.78f), Look(), NO_SOLID);
    if (kind == 1) for (int i = 0; i < 12; i++) prop("sandbag", m({(i % 2 - 0.5f) * 0.52f, 0.15f + i / 4 * 0.16f, (i / 2 % 2 - 0.5f) * 0.48f}), yaw + PI / 2 + rnd(-0.08f, 0.08f), 0.8f, Look(), NO_SOLID);
    if (kind == 2) for (int i = 0; i < 4; i++) prop("barrel_rust", m({(i % 2 - 0.5f) * 0.6f, 0.15f, (i / 2 - 0.5f) * 0.6f}), rnd(0, 6), 0.9f, Look(), NO_SOLID);
    if (kind == 3) for (int i = 0; i < 4; i++) prop("tote", m({(i % 2 - 0.5f) * 0.52f, 0.15f + i / 2 * 0.4f, 0}), yaw, 1, Look(), NO_SOLID);
    if (kind < 3) solid(m * move(0, 0.55f, 0), {0.55f, 0.45f, 0.5f}, {0.3f, 0.24f, 0.17f});
}
static void lamp_post(float x, float z, float side) {
    Look steel = paint(0x5a626a, "plate", 2);
    box({x, 3.6f, z}, 0.16f, 7.2f, 0.16f, 0, steel, NO_SOLID);
    box({x - side * 0.5f, 7.1f, z}, 1.2f, 0.1f, 0.12f, 0, steel, NO_SOLID);
    box({x - side * 0.95f, 7.02f, z}, 0.7f, 0.12f, 0.34f, 0, steel, NO_SOLID | NO_SHADOW);
    box({x - side * 0.95f, 6.94f, z}, 0.6f, 0.05f, 0.26f, 0, paint(0xffffff, "lamp", 0), NO_SOLID | NO_SHADOW);
    prop("utility_box", {x + side * 0.3f, 0, z}, side > 0 ? -PI / 2 : PI / 2, 1, Look(), NO_SOLID);
    lamp({x - side * 0.95f, 6.6f, z}, {14, 9.5f, 5}, 17);
}

static void yard() {
    const u32 colours[6] = {0xc4452f, 0x2f6fa8, 0xe09a2d, 0x3d8a72, 0x8a3b52, 0xd9d2c5};
    int n = 0;
    auto next = [&] { return colours[(n++ * 5 + 2) % 6]; };
    const float half = PI / 2;
    for (float z = 6; z > -84; z -= 6.4f)
        for (int side = -1; side <= 1; side += 2) {
            if (side > 0 && z < -56) continue; // way into the warehouse
            int tall = 1 + n * 7 % 3;
            for (int i = 0; i <= tall; i++) container(side * 11.6f + (i ? rnd(-0.06f, 0.06f) : 0), i * 2.6f, z, half, next());
            container(side * 14.6f, 0, z, half, next());
            container(side * 14.6f, 2.6f, z, half, next());
        }
    for (float x = -10; x < 12; x += 6.4f) for (int i = 0; i < 3; i++) container(x, i * 2.6f, -88.5f, 0, next());
    const Stop &a = g_stops[0], &b = g_stops[1];
    for (int k = 0; k < 2; k++) {
        const Stop &s = g_stops[k];
        for (int side = -1; side <= 1; side += 2) {
            v3 w = place(s, side * 9.4f, 10.5f); // wings enemies run out from behind
            container(w.x, 0, w.z, 0, next());
            float f = k ? 23 : 21, r = k ? 5.8f : 5.4f;
            v3 p = place(s, side * r, f);
            container(p.x, 0, p.z, 0, next());
            crate(s, side * (r - 0.4f), f - 1, 1.3f, 0.7f, 0.4f, 2.6f);
        }
    }
    crate(a, -3.4f, 13); crate(a, 3.6f, 14, 1.7f);
    barrel(0, -5, 13.6f); barrel(0, 5.2f, 15.4f);
    barrier(b, -4.2f, 12); barrier(b, 4.4f, 11);
    barrel(1, 2.6f, 14.6f); barrel(1, -5.9f, 13.5f); barrel(1, 6.2f, 17);
    pickup(1, -2.6f, 9.5f, PICK_SMG);
    crane(-30, -52); crane(28, -20, PI); crane(62, -112, -PI / 2); crane(100, -118, 0.5f);
    Look steel = paint(0xe8a020, "plate", 2.4f), dark = paint(0x3a4148, "plate", 2);
    for (float x = -9.6f; x < 10; x += 19.2f) box({x, 5.5f, -51}, 0.6f, 11, 0.6f, 0, steel);
    box({0, 11, -51}, 20.4f, 0.9f, 1, 0, steel);
    box({2.5f, 10.2f, -51}, 1.8f, 1, 1.6f, 0, dark);
    for (int i = 0; i < 4; i++) box({2.5f + (i % 2 - 0.5f) * 1.2f, 8.1f, -52.2f + (i / 2 - 0.5f) * 0.8f}, 0.04f, 3.6f, 0.04f, 0, dark, NO_SOLID);
    box({2.5f, 6.55f, -52.6f}, 5.6f, 0.2f, 1.6f, 0.12f, dark, NO_SOLID);
    container(2.5f, 3.9f, -53.5f, 0.12f, 0xc4452f);
    for (float z = -2; z > -60; z -= 28) for (int side = -1; side <= 1; side += 2) if (side < 0 || z > -56) lamp_post(side * 9.5f, z, side);
    // Clutter against the stacks, out of everyone's way.
    pallet({-9.4f, 0, 1.4f}, 0.1f, 0); pallet({9.3f, 0, -4.4f}, 0.3f, 1); pallet({-9.3f, 0, -17.4f}, -0.1f, 2); pallet({9.4f, 0, -26.2f}, 0.1f, 0);
    pallet({-9.4f, 0, -32.6f}, 0.2f, 1); pallet({9.3f, 0, -39}, 0, 3); pallet({-9.3f, 0, -63}, 0.4f, 0); pallet({-8.8f, 0, -74}, 0.1f, 2);
    prop("tyre", {-9.6f, 0.09f, -4.2f}, 0, 1.2f, Look(), NO_SOLID);
    for (int i = 0; i < 5; i++) draw_static(mesh("tyre"), move(9.55f + rnd(-0.05f, 0.05f), 0.1f + i * 0.19f, -7.3f) * rotx(PI / 2) * scale(1.2f, 1.2f, 1.2f), Look());
    prop("generator", {-9.2f, 0, -22}, 1.4f, 1.3f); prop("floodlight", {9.2f, 0, -30.6f}, -1.9f, 1.25f, Look(), NO_SOLID); prop("floodlight", {-8.9f, 0, -46.5f}, 1.3f, 1.25f, Look(), NO_SOLID);
    prop("propane", {9.7f, 0, -34}, 0, 1.1f, Look(), NO_SOLID); prop("propane", {9.3f, 0, -34.2f}, 1, 1.1f, Look(), NO_SOLID);
    prop("trash_can", {-9.8f, 0, -36}, 0); prop("trash_can", {9.7f, 0, -11}, 1); prop("handtruck", {-9.6f, 0, -39.4f}, 1.8f, 1.1f, Look(), NO_SOLID);
    prop("car", {8.2f, 0, -66.5f}, 0.25f, 1.05f); prop("car", {-8.6f, 0, -82}, 1.9f, 1.05f);
}

static void warehouse() {
    const Stop &s = g_stops[2];
    Look wall = paint(0x8fa4ae, "sheet", 3), trim = paint(0x46525c, "plate", 2), rail = paint(0xffb31a, "plate", 1.5f), roof = paint(0xffffff, "corrugated", 2.5f), kerb = paint(0xffffff, "concrete", 3);
    for (int side = -1; side <= 1; side += 2) {
        box({29, 4.5f, -72 + side * 14.f}, 36, 9, 0.24f, 0, wall);
        box({29, 0.5f, -72 + side * 13.95f}, 36, 1, 0.4f, 0, kerb);
    }
    // Roof with two long skylights.
    const float strips[3][2] = {{-86.3f, 9.2f}, {-75.1f, 6.2f}, {-66.9f, 9.2f}};
    for (const float *r : strips) box({29, 9.1f, r[0] + r[1] / 2}, 36.6f, 0.24f, r[1], 0, roof);
    for (float x = 11.4f; x < 47; x += 3.6f) for (float z = -76.1f; z < -66; z += 8.2f) box({x, 9.14f, z}, 0.09f, 0.1f, 2.1f, 0, trim, NO_SOLID);
    for (float x = 11; x < 48; x += 36) {
        for (float z = -81.5f; z < -60; z += 19) { box({x, 4.5f, z}, 9, 9, 0.24f, PI / 2, wall); box({x, 0.5f, z}, 9, 1, 0.4f, PI / 2, kerb); }
        box({x, 7.5f, -72}, 0.24f, 3, 10, 0, wall);
        box({x, 5.8f, -72}, 0.5f, 0.6f, 10.6f, 0, rail);
        for (float z = -77; z < -60; z += 10) box({x, 3, z}, 0.5f, 6, 0.3f, 0, rail);
        for (int i = 0; i < 2; i++) prop("wall_light", {x + (x < 20 ? -0.14f : 0.14f), 4.6f, i ? -65.5f : -78.5f}, x < 20 ? -PI / 2 : PI / 2, 1.6f, Look(), NO_SOLID), lamp({x + (x < 20 ? -0.9f : 0.9f), 4.2f, i ? -65.5f : -78.5f}, {5, 3.4f, 1.8f}, 9);
    }
    for (float x = 14; x < 47; x += 6) prop("portal", {x, 0, -72}, 0, 1, tint(0x5d7480), NO_SOLID);
    const float lamps[3] = {17, 29, 41};
    for (float x : lamps) for (float z = -78; z < -60; z += 12) {
        box({x, 7.45f, z}, 1.9f, 0.1f, 0.3f, 0, trim, NO_SOLID | NO_SHADOW);
        box({x, 7.38f, z}, 1.8f, 0.05f, 0.2f, 0, paint(0xffffff, "lamp", 0), NO_SOLID | NO_SHADOW);
        lamp({x, 7.1f, z}, {15, 11, 7}, 16);
    }
    prop("overhead_crane", {37, 7.35f, -72}, PI / 2, 1.12f, Look(), NO_SOLID);
    for (int side = -1; side <= 1; side += 2) box({29, 7.5f, -72 + side * 6.8f}, 35.5f, 0.3f, 0.22f, 0, paint(0xffb31a, "plate", 2), NO_SOLID);
    at(s, 0, 26, 3.45f, 26, 0.15f, 1.8f, paint(0xffffff, "steel", 1.5f));
    at(s, 0, 25.12f, 3.36f, 26, 0.26f, 0.1f, rail);
    for (int i = 0; i < 2; i++) at(s, 0, 25.1f, 4.1f + i * 0.5f, 26, 0.05f, 0.05f, rail, NO_SOLID);
    for (float r = -12; r <= 12; r += 3) at(s, r, 25.1f, 3.5f, 0.06f, 1.1f, 0.06f, rail, NO_SOLID);
    for (float r = -9; r < 10; r += 18) at(s, r, 26, 0, 0.3f, 3.45f, 0.3f, trim);
    int n = 0;
    for (int side = -1; side <= 1; side += 2)
        for (float f = 5; f < 24; f += 6) {
            prop(s, "rack", side * 11.3f, f, 0, 0, 1, tint(0x2f6fa8), NO_SOLID);
            for (float o = -2.8f; o < 3; o += 5.6f) solid(move(place(s, side * 11.3f, f + o, 3)) * roty(s.yaw), {0.7f, 3, 0.07f}, {0.1f, 0.2f, 0.35f});
            for (float y = 0.38f; y < 5; y += 2)
                for (float o = -1.9f; o < 2.2f; o += 1.27f) {
                    int kind = n++ * 7 % 6;
                    if (kind == 5) continue;
                    static const char *load[5] = {"carton", "tote", "crate_box", "carton", "crate_old"};
                    static const float size[5] = {1.5f, 1.55f, 1.35f, 1.8f, 1.35f};
                    prop(s, load[kind], side * 11.3f, f + o, y, PI / 2 + rnd(-0.08f, 0.08f), size[kind]);
                }
        }
    crate(s, -3.6f, 11, 1.8f); crate(s, 3.8f, 13, 1.8f);
    for (int side = -1; side <= 1; side += 2) {
        crate(s, side * 8.6f, 9.5f, 4, 1.3f, 1.4f); crate(s, side * 8.9f, 9.5f, 3.4f, 1.3f, 1.4f, 1.3f);
        crate(s, side * 6, 22.5f, 3, 1.2f, 1.5f); crate(s, side * 6, 22.5f, 3, 1.2f, 1.5f, 1.2f);
    }
    barrel(2, -5.3f, 12); barrel(2, 2.2f, 18.4f); barrel(2, -2.9f, 22.6f); barrel(2, 5.6f, 14.4f);
    pickup(2, 2.9f, 9, PICK_SHOTGUN);
    pallet(place(s, -9.2f, 4), 0.2f, 0); pallet(place(s, 9.3f, 17), 0, 1); pallet(place(s, -9.3f, 20), 0.1f, 3);
    prop(s, "toolbox", 9.1f, 6, 0, 0.5f, 1.4f); prop(s, "handtruck", -9.6f, 14.5f, 0, 1.2f, 1.1f, Look(), NO_SOLID);
    box({29, -0.045f, -72}, 36.4f, 0.1f, 28.4f, 0, paint(0xffffff, "floor", 5), NO_SOLID | NO_SHADOW);
}

static void dock() {
    const Stop &s = g_stops[3];
    const float trucks[2][2] = {{9.5f, 21}, {-7.8f, 25}};
    for (int i = 0; i < 2; i++) {
        float r = trucks[i][0], f = trucks[i][1];
        prop(s, "truck", r, f - 1, 0, 0, 1, tint(i ? 0x3f7fb8 : 0xc4452f), NO_SOLID);
        solid(move(place(s, r, f, 2.45f)) * roty(s.yaw), {1.25f, 1.35f, 4}, {0.4f, 0.38f, 0.35f});
        solid(move(place(s, r, f - 5.5f, 1.8f)) * roty(s.yaw), {1.2f, 1.3f, 1.05f}, rgb(i ? 0x3f7fb8 : 0xc4452f) * 0.5f);
        solid(move(place(s, r, f - 1, 0.85f)) * roty(s.yaw), {0.7f, 0.3f, 5.3f}, {0.03f, 0.03f, 0.03f});
    }
    at(s, 6.4f, 21.4f, 0, 3, 1.25f, 2.2f, paint(0xffffff, "concrete", 2.5f));
    at(s, 6.4f, 20.28f, 1.1f, 3, 0.15f, 0.06f, paint(0xffb31a, "plate", 1), NO_SOLID);
    crate(s, -4, 12, 1.8f); crate(s, 3.6f, 11, 1.8f);
    const float boxes[4][3] = {{-9.4f, 10.2f, 6.06f}, {9.4f, 10.2f, 6.06f}, {4.8f, 27, 6.06f}, {-3.9f, 28, 4.6f}};
    const u32 paints[4] = {0x3d8a72, 0xe09a2d, 0x8a3b52, 0xd9d2c5};
    for (int i = 0; i < 4; i++) { v3 p = place(s, boxes[i][0], boxes[i][1]); container(p.x, 0, p.z, s.yaw, paints[i], boxes[i][2]); }
    barrel(3, -5.6f, 14); barrel(3, 4.4f, 17.5f); barrel(3, -3.4f, 20.6f);
    pickup(3, -3, 8.6f, PICK_SMG);
    const u32 colours[4] = {0x2f6fa8, 0xe09a2d, 0x3d8a72, 0xc4452f};
    int n = 0;
    for (float x = 56; x < 92; x += 6.4f)
        for (int k = 0; k < 2; k++) {
            u32 c = colours[n % 4];
            int tall = 1 + n++ % 3;
            for (int i = 0; i < tall; i++) container(x, i * 2.6f, k ? -86 : -58.5f, 0, i % 2 ? colours[(n + 1) % 4] : c);
        }
    pallet({57, 0, -60.8f}, 0.1f, 1); pallet({59, 0, -83.6f}, 0, 0); pallet({72, 0, -60.9f}, 0.3f, 2); pallet({75, 0, -83.4f}, 0.2f, 0);
    prop("generator", {63, 0, -83.5f}, 0.3f, 1.3f); prop("floodlight", {66, 0, -61}, 2.6f, 1.3f, Look(), NO_SOLID); prop("car", {52.6f, 0, -84}, 0.1f, 1.05f);
    lamp_post(53, -60.2f, 1); lamp_post(53, -83.8f, 1);
    for (float z = -106; z < -88; z += 3.9f) prop("fence", {92, 0, z}, PI / 2, 2, Look(), NO_SOLID);
    for (float z = -52; z < -44; z += 3.9f) prop("fence", {92, 0, z}, PI / 2, 2, Look(), NO_SOLID);
}

static void pier() {
    const Stop &s = g_stops[4];
    for (int side = -1; side <= 1; side += 2) {
        barrier(s, side * 5, 9.5f, 2.6f);
        crate(s, side * 7.25f, 11, 1.6f, 1.5f, 1.4f);
        v3 p = place(s, side * 10.6f, 9.8f);
        container(p.x, 0, p.z, s.yaw, side < 0 ? 0x2f6fa8 : 0xc4452f);
        barrel(4, side * 3.4f, 13.4f);
    }
    pickup(4, -2.7f, 7.5f, PICK_SMG);
    pickup(4, 2.9f, 8, PICK_SHOTGUN);
    for (float z = -100; z < -44; z += 5) prop("bollard", {103, 0, z}, 0, 1.15f, Look(), NO_SOLID);
    box({103.7f, 0.1f, -72}, 0.6f, 0.36f, 60, 0, paint(0xe8b530, "plate", 2), NO_SOLID);
    prop("ship", {122, -2.5f, -78}, 0, 1, tint(0x7a2f2a), NO_SOLID);
    solid(move(122, 1.2f, -78), {7.2f, 4.6f, 46}, {0.12f, 0.05f, 0.05f});
    solid(move(122, 12, -113), {6.4f, 7, 5.6f}, {0.5f, 0.48f, 0.42f});
    const u32 colours[5] = {0xc4452f, 0x3d8a72, 0xe09a2d, 0x2f6fa8, 0x8a3b52};
    int n = 0;
    for (float z = -98; z < -40; z += 6.6f) for (int k = 0; k < 2; k++) { int tall = fabsf(z + 72) < 17 ? 0 : 1 + (n + k) % 3; n += !tall; for (int i = 0; i < tall; i++) container(117.6f + k * 2.7f, 5.9f + i * 2.6f, z, PI / 2, colours[n++ % 5]); }
    prop("buoy", {110.5f, -2.5f, -60}, 0.3f, 2, tint(0xd8401c), NO_SOLID);
    for (float z = -92; z < -50; z += 14) prop("lifebuoy", {92.2f, 1.6f, z}, PI / 2, 1, Look(), NO_SOLID), box({92.05f, 0.95f, z}, 0.12f, 1.9f, 0.12f, 0, paint(0xd9d2c5, "plate", 1), NO_SOLID);
    lamp_post(99.6f, -58.6f, 1); lamp_post(99.6f, -85.4f, 1);
}

static void ground() {
    Look tar = paint(0xffffff, "asphalt", 4.2f), slab = paint(0xffffff, "worn", 5), line = paint(0xc99a28, "flat", 1), wall = paint(0xffffff, "concrete", 4);
    constexpr float C = 12;
    for (float x = -100; x < 104; x += C)
        for (float z = -122; z < 22; z += C) box({min(x + C / 2, 104 - C / 2), -0.25f, z + C / 2}, C, 0.5f, C, 0, x > 78 ? slab : tar, NO_SOLID | NO_SHADOW);
    box({103.8f, -2, -50}, 0.5f, 4, 144, 0, wall, NO_SOLID | NO_SHADOW);
    Look sea = paint(0xffffff, "water", 1);
    for (int i = 0; i < 8; i++) for (int k = 0; k < 8; k++) box({-480 + i * 160.f, -2.6f, -640 + k * 160.f}, 160, 0.2f, 160, 0, sea, NO_SOLID | NO_SHADOW);
    for (float z = 4; z > -66; z -= 6) for (float x = -1.9f; x < 2; x += 3.8f) box({x, 0.002f, z}, 0.14f, 0.006f, 3.4f, 0, line, NO_SOLID | NO_SHADOW);
    for (float x = 52; x < 102; x += 6) for (float z = -73.9f; z < -70; z += 3.8f) box({x, 0.002f, z}, 3.4f, 0.006f, 0.14f, 0, line, NO_SOLID | NO_SHADOW);
}

// ---------- queries ----------

float ray_box(const xf &m, v3 h, v3 from, v3 dir, float near, v3 *normal) {
    v3 o = unapply(m, from), d = unapply_dir(m, dir);
    float t0 = near, t1 = 1e9f;
    int axis = -1;
    const float oo[3] = {o.x, o.y, o.z}, dd[3] = {d.x, d.y, d.z}, hh[3] = {h.x, h.y, h.z};
    for (int i = 0; i < 3; i++) {
        if (fabsf(dd[i]) < 1e-9f) { if (fabsf(oo[i]) > hh[i]) return -1; continue; }
        float a = (-hh[i] - oo[i]) / dd[i], b = (hh[i] - oo[i]) / dd[i];
        if (min(a, b) > t0) { t0 = min(a, b); axis = i; }
        t1 = min(t1, max(a, b));
    }
    if (t0 > t1) return -1;
    if (normal && axis >= 0) *normal = unit(axis == 0 ? m.x : axis == 1 ? m.y : m.z) * (dd[axis] > 0 ? -1.f : 1.f);
    return t0;
}
static int g_hit; // which solid the last trace on this thread ended at, for baking
#pragma omp threadprivate(g_hit)
float stage_trace(v3 from, v3 dir, float near, float far, v3 *normal) {
    g_hit = -1;
    if (dir.y < -1e-5f) { float t = -from.y / dir.y; if (t > near && t < far) { far = t; g_hit = -2; if (normal) *normal = {0, 1, 0}; } }
    for (int i = 0; i < g_solids; i++) {
        const Solid &s = g_solid[i];
        v3 c = s.m.p - from;
        float along = dot(c, dir), r = s.radius;
        if (along < -r || along - r > far || dot(c, c) - along * along > r * r) continue;
        v3 n = {0, 1, 0};
        float t = ray_box(s.m, s.half, from, dir, near, normal ? &n : nullptr);
        if (t >= 0 && t < far) { far = t; g_hit = i; if (normal) *normal = n; }
    }
    return far;
}
bool stage_push(v3 &p, float radius) {
    bool hit = false;
    if (p.y < radius) { p.y = radius; hit = true; }
    for (int i = 0; i < g_solids; i++) {
        const Solid &s = g_solid[i];
        v3 d = p - s.m.p;
        float reach = s.radius + radius;
        if (dot(d, d) > reach * reach) continue;
        v3 q = unapply(s.m, p);
        float x = s.half.x + radius - fabsf(q.x), y = s.half.y + radius - fabsf(q.y), z = s.half.z + radius - fabsf(q.z);
        if (x <= 0 || y <= 0 || z <= 0) continue;
        if (y <= x && y <= z) q.y += q.y < 0 ? -y : y;
        else if (x < z) q.x += q.x < 0 ? -x : x;
        else q.z += q.z < 0 ? -z : z;
        p = s.m(q);
        hit = true;
    }
    return hit;
}
float stage_indoors(v3 p) { return clamp((p.x - 9) / 3, 0.f, 1.f) * clamp((49 - p.x) / 3, 0.f, 1.f) * (p.z < -57 && p.z > -87 ? 1 : 0); }

// ---------- bounce light ----------

constexpr int VX = 130, VY = 13, VZ = 110;
struct LightHead { char magic[8]; int nx, ny, nz; v3 lo, size; };

bool stage_light_load(const char *path) {
    FILE *f = fopen(path, "rb");
    LightHead h;
    if (!f || fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "CVLGI001", 8) || h.nx != VX || h.ny != VY || h.nz != VZ) { log_line("FAILED: no baked light at %s", path); if (f) fclose(f); return false; }
    size_t n = (size_t)VX * VY * VZ * 8 * 3;
    void *d = malloc(n);
    bool ok = fread(d, 1, n, f) == n;
    fclose(f);
    if (ok) render_volume(h.lo, h.size, VX, VY, VZ, d);
    free(d);
    return ok;
}
#ifdef HOST_TEST
static const v3 VOL_LO = {-20, 0, -96}, VOL_SIZE = {130, 13, 110};
static u16 to_half(float v) {
    u32 b;
    memcpy(&b, &v, 4);
    u32 s = b >> 16 & 0x8000;
    int e = (int)(b >> 23 & 255) - 112;
    if (e <= 0) return (u16)s;
    if (e >= 31) return (u16)(s | 0x7bff);
    return (u16)(s | e << 10 | (b >> 13 & 1023));
}
/** Sunlight, lamps and one earlier bounce arriving at a surface, times its colour. */
static v3 surface_light(v3 p, v3 n, v3 colour, const float *previous) {
    v3 at_ = p + n * 0.05f, e = {0, 0, 0};
    float s = dot(n, g_env.sun_dir);
    if (s > 0 && stage_trace(at_, g_env.sun_dir, 0.001f, 300) >= 299) e += g_env.sun * s;
    for (int i = 0; i < g_lamps; i++) {
        v3 l = g_lamp[i].p - at_;
        float d2 = dot(l, l), r = g_lamp[i].range;
        if (d2 > r * r) continue;
        float d = sqrtf(d2), c = dot(l, n) / d, w = 1 - d2 * d2 / (r * r * r * r);
        if (c > 0 && stage_trace(at_, l * (1 / d), 0.001f, d) >= d - 0.3f) e += g_lamp[i].c * (c * w * w / (d2 + 0.05f));
    }
    if (previous) {
        int x = clamp((int)((at_.x - VOL_LO.x) + n.x * 0.5f), 0, VX - 1), y = clamp((int)(at_.y - VOL_LO.y + n.y * 0.5f), 0, VY - 1), z = clamp((int)(at_.z - VOL_LO.z + n.z * 0.5f), 0, VZ - 1);
        const float *c = previous + (((size_t)z * VY + y) * VX + x) * 12;
        auto pick = [&](int k) { return max(0.f, c[k] * 0.282095f + 0.488603f * (c[k + 3] * n.y + c[k + 6] * n.z + c[k + 9] * n.x)); };
        e += {pick(0), pick(1), pick(2)};
    }
    return e * colour;
}
/** 12 floats per cell: constant, y, z, x coefficients of irradiance / pi, in RGB. */
bool stage_light_bake(const char *path) {
    size_t cells = (size_t)VX * VY * VZ;
    float *now = (float *)calloc(cells, 48), *before = nullptr;
    for (int bounce = 0; bounce < 3; bounce++) {
#pragma omp parallel for schedule(dynamic, 1)
        for (int z = 0; z < VZ; z++) for (int y = 0; y < VY; y++) for (int x = 0; x < VX; x++) {
            v3 p = {VOL_LO.x + x + 0.5f, VOL_LO.y + y + 0.5f, VOL_LO.z + z + 0.5f};
            float *c = now + (((size_t)z * VY + y) * VX + x) * 12;
            memset(c, 0, 48);
            stage_push(p, 0.12f); // cells inside a box look out from its surface
            constexpr int RAYS = 160;
            for (int i = 0; i < RAYS; i++) {
                float h = 1 - 2 * (i + 0.5f) / RAYS, a = i * 2.399963f + (x * 7 + y * 13 + z * 5) * 0.7f, r = sqrtf(1 - h * h);
                v3 d = {r * cosf(a), h, r * sinf(a)}, n = {0, 1, 0}, l;
                float t = stage_trace(p, d, 0.001f, 160, &n);
                if (t >= 159.9f) l = sky_radiance(d);
                else {
                    int id = g_hit;
                    v3 q = p + d * t, colour = id >= 0 ? g_solid[id].colour : stage_indoors(q) > 0.5f ? v3{0.3f, 0.29f, 0.27f} : v3{0.13f, 0.12f, 0.115f};
                    l = surface_light(q, n, colour, before);
                }
                float w = 4 * PI / RAYS;
                const float b[4] = {0.282095f, 0.488603f * d.y * 2 / 3, 0.488603f * d.z * 2 / 3, 0.488603f * d.x * 2 / 3};
                for (int k = 0; k < 4; k++) { c[k * 3] += l.x * b[k] * w; c[k * 3 + 1] += l.y * b[k] * w; c[k * 3 + 2] += l.z * b[k] * w; }
            }
        }
        if (!before) before = (float *)malloc(cells * 48);
        memcpy(before, now, cells * 48);
    }
    u16 *out = (u16 *)malloc(cells * 24);
    for (int k = 0; k < 3; k++) for (size_t i = 0; i < cells; i++) for (int j = 0; j < 4; j++) out[(k * cells + i) * 4 + j] = to_half(now[i * 12 + j * 3 + k]);
    LightHead h = {{'C', 'V', 'L', 'G', 'I', '0', '0', '1'}, VX, VY, VZ, VOL_LO, VOL_SIZE};
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(out, 24, cells, f) == cells;
    fclose(f);
    return ok;
}
#endif

void stage_build() {
    g_env.sun_dir = unit({48, 25, 34});
    g_env.sun = {10.5f, 6.5f, 3.4f};
    g_env.fog = {0.42f, 0.27f, 0.2f};
    g_env.fog_density = 0.0055f;
    g_env.wet = 1;
    g_env.vignette = 1;
    g_barrel_count = g_pickup_count = 0;
    ground();
    yard();
    warehouse();
    dock();
    pier();
    for (const Stop &s : g_stops) { // the players' own cover: never blocks their bullets
        prop(s, "shield", s.side * 1.9f, 1.9f, 0, 0, 1, tint(0x59656e), NO_SOLID);
    }
    log_line("stage: %d solids, %d lamps", g_solids, g_lamps);
}

void stage_reset() {
    for (int i = 0; i < g_barrel_count; i++) g_barrels[i].live = true;
    for (int i = 0; i < g_pickup_count; i++) g_pickups[i].live = true;
}

/** The nearest lamps light the scene; the rest are too far to matter. */
static void lamps_near(v3 eye) {
    bool used[countof(g_lamp)] = {};
    for (int n = 0; n < 14; n++) {
        int best = -1;
        float d = 38;
        for (int i = 0; i < g_lamps; i++) {
            float q = len(g_lamp[i].p - eye) - g_lamp[i].range;
            if (!used[i] && q < d) { d = q; best = i; }
        }
        if (best < 0) return;
        used[best] = true;
        light(g_lamp[best].p, g_lamp[best].c * smooth(clamp((38 - d) / 10, 0.f, 1.f)), g_lamp[best].range);
    }
}

v3 g_eye;
void stage_draw(float time) {
    static const int barrel_ = mesh("barrel"), gun[3] = {0, mesh("rifle"), mesh("shotgun")}, ammo = mesh("ammo_box");
    lamps_near(g_eye);
    for (int i = 0; i < g_barrel_count; i++) if (g_barrels[i].live) draw(barrel_, move(g_barrels[i].p - v3{0, 0.5f, 0}) * roty(i * 1.7f) * scale(1.15f, 1.13f, 1.15f), Look(), 900 + i);
    for (int i = 0; i < g_pickup_count; i++) {
        if (!g_pickups[i].live) continue;
        v3 p = g_pickups[i].p;
        xf m = move(p + v3{0, 0.12f + sinf(time * 2.4f) * 0.04f, 0}) * roty(time * 1.1f) * rotz(0.12f);
        float s = g_pickups[i].kind == PICK_SMG ? 1.05f : 0.95f;
        draw(gun[g_pickups[i].kind], m * scale(s, s, s) * move(0, 0, g_pickups[i].kind == PICK_SHOTGUN ? -0.15f : 0), Look(), 940 + i);
        draw(ammo, move(p.x, 1, p.z) * roty(i * 1.3f) * scale(0.8f, 0.8f, 0.8f), Look(), 960 + i);
        light(p + v3{0, 0.5f, 0}, {0.6f, 2.4f, 1.3f}, 3);
        sprite({p + v3{0, 0.12f, 0}, 1.5f, {0.3f, 1.6f, 0.8f}, 0.1f, {0, 0, 0}, 0, SPR_GLOW});
    }
}
