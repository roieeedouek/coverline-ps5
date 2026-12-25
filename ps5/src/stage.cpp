#include "stage.h"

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
Shapes g_shape;

v3 place(const Stop &s, float r, float f, float y) {
    float a = sinf(s.yaw), c = cosf(s.yaw);
    return {s.x + c * r - a * f, y, s.z - a * r - c * f};
}

struct Object { Mesh *mesh; Look look; bool shadow; };
struct Solid { xf m; v3 half; };
static Object g_obj[1600];
static int g_objs;
static Solid g_solid[1200];
static int g_solids;

enum : int { NO_SOLID = 1, NO_SHADOW = 2 };

static void keep(Mesh *m, const Look &l, int flags) {
    if (g_objs < countof(g_obj)) g_obj[g_objs++] = {m, l, !(flags & NO_SHADOW)};
}
static void solid(const xf &m, v3 half) { if (g_solids < countof(g_solid)) g_solid[g_solids++] = {m, half}; }

/** World-space box centred at p. `ends` optionally textures the +-X faces differently. */
static void box(v3 p, float w, float h, float d, float yaw, const Look &look, int flags = 0, const Look *ends = nullptr) {
    xf m = move(p) * roty(yaw);
    if (!(flags & NO_SOLID)) solid(m, {w / 2, h / 2, d / 2});
    const v3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}, size = {w, h, d};
    Look plain = look;
    plain.tex = nullptr;
    for (int group = 0; group < (ends ? 3 : 1); group++) { // sides, doors, top
        Builder b;
        for (int i = 0; i < 6; i++) {
            if (ends && group != (i < 2 ? 1 : i < 4 ? 2 : 0)) continue;
            if (i == 3 && p.y - h / 2 < 0.05f) continue;
            v3 k = n[i], up = k.y ? v3{0, 0, -k.y} : v3{0, 1, 0}, right = cross(up, k);
            float lr = fabsf(dot(right, size)), lu = fabsf(dot(up, size));
            v3 o = k * (fabsf(dot(k, size)) / 2) - right * (lr / 2) + up * (lu / 2);
            float cell = flags & NO_SOLID ? 100 : 2.6f;
            b.quad(m(o), m.dir(right) * lr, m.dir(up) * -lu, m.dir(k), 0, 0, 1, 1, clamp((int)ceilf(lr / cell), 1, 14), clamp((int)ceilf(lu / cell), 1, 14));
        }
        if (b.nv) keep(b.finish(), !ends ? look : group == 1 ? *ends : group == 2 ? plain : look, flags);
    }
}
static Look paint(u32 hex, const Tex *t = nullptr) { Look l; l.colour = rgb(hex); l.tex = t; return l; }
static Look lamp(u32 hex) { Look l = paint(hex); l.colour = l.colour * 3; l.glow = 1; return l; }

/** Box in a stop's local frame; y is its underside. */
static void at(const Stop &s, float r, float f, float y, float w, float h, float d, const Look &l, int flags = 0) {
    box(place(s, r, f, y + h / 2), w, h, d, s.yaw, l, flags);
}
static void cylinder(const xf &m, const Look &l, int flags) {
    Builder b;
    for (int i = 0; i < g_shape.cylinder->nv; i++) {
        const Vert &v = g_shape.cylinder->v[i];
        v3 cx = cross(m.y, m.z), cy = cross(m.z, m.x), cz = cross(m.x, m.y);
        b.vert(m(v.p), unit(cx * v.n.x + cy * v.n.y + cz * v.n.z), v.u, v.v);
    }
    for (int i = 0; i < g_shape.cylinder->nt; i++) b.tri(g_shape.cylinder->idx[i * 3], g_shape.cylinder->idx[i * 3 + 1], g_shape.cylinder->idx[i * 3 + 2]);
    keep(b.finish(), l, flags);
}

// ---------- textures ----------

struct Canvas {
    int w, h;
    u32 *p;
    Canvas(int w_, int h_, u32 grey) : w(w_), h(h_), p((u32 *)mem_alloc(w_ * h_ * 4)) { for (int i = 0; i < w * h; i++) p[i] = 0xff000000 | grey * 0x010101; }
    void fill(int x, int y, int fw, int fh, u32 argb) {
        float a = (argb >> 24) / 255.f;
        for (int j = max(0, y); j < min(h, y + fh); j++)
            for (int i = max(0, x); i < min(w, x + fw); i++) {
                u32 d = p[j * w + i], o = 0xff000000;
                const int s[3] = {(int)(argb >> 16 & 255), (int)(argb >> 8 & 255), (int)(argb & 255)};
                for (int c = 0; c < 3; c++) o |= (u32)lerp((float)(d >> c * 8 & 255), (float)s[c], a) << c * 8;
                p[j * w + i] = o;
            }
    }
    void speckle(int n, float alpha) {
        for (int i = 0; i < n; i++) {
            int s = 1 + (int)rnd(0, 5);
            u32 a = (u32)(rnd() * alpha * 255) << 24;
            fill((int)(rnd() * w), (int)(rnd() * h), s, s, a | (rnd() < 0.6f ? 0 : 0xffffff));
        }
    }
    Tex *done() { Tex *t = tex_make(w, h, p); mem_free(p); return t; }
};

static Tex *corrugated(const char *label) {
    Canvas c(1024, 256, 255);
    for (int x = 0; x < 1024; x++) {
        float k = (x % 32) / 32.f;
        float g = k < 0.25f ? lerp(140, 244, k * 4) : k < 0.6f ? lerp(244, 220, (k - 0.25f) / 0.35f) : k < 0.8f ? lerp(220, 122, (k - 0.6f) * 5) : lerp(122, 140, (k - 0.8f) * 5);
        for (int y = 0; y < 256; y++) c.p[y * 1024 + x] = 0xff000000 | (u32)g * 0x010101;
    }
    if (label) {
        font_blit(FONT_XL, c.p, 1024, 256, 60, 196, label, 0xe0ffffff);
        font_blit(FONT_S, c.p, 1024, 256, 740, 52, "PNXU 409 113 7", 0xe0ffffff);
    }
    for (int i = 0; i < 26; i++) c.fill((int)rnd(0, 1024), 0, 2 + (int)rnd(0, 7), 30 + (int)rnd(0, 190), (u32)(rnd(0.1f, 0.3f) * 255) << 24 | 0x5c2a10);
    c.fill(0, 0, 1024, 9, 0x6b000000);
    c.fill(0, 243, 1024, 13, 0x6b000000);
    c.speckle(900, 0.14f);
    return c.done();
}

static struct { Tex *skin[4], *door, *wood, *tar, *wall; } T;

static void textures() {
    const char *names[4] = {"HALCYON", "NORDVIK", "TERN LINE", "OKAPI"};
    for (int i = 0; i < 4; i++) T.skin[i] = corrugated(names[i]);
    T.wall = corrugated(nullptr);
    Canvas d(256, 256, 220);
    d.fill(0, 0, 256, 8, 0x72000000); d.fill(0, 248, 256, 8, 0x72000000); d.fill(0, 0, 8, 256, 0x72000000); d.fill(248, 0, 8, 256, 0x72000000);
    d.fill(126, 0, 4, 256, 0x80000000);
    const int bars[4] = {44, 92, 160, 208};
    for (int x : bars) { d.fill(x, 8, 7, 240, 0xff8a8a8a); d.fill(x - 6, 150, 22, 9, 0xff444444); }
    d.speckle(300, 0.14f);
    T.door = d.done();
    Canvas w(256, 256, 0);
    w.fill(0, 0, 256, 256, 0xffb98a52);
    for (int y = 0; y < 256; y += 43) { w.fill(0, y, 256, 40, (u32)(rnd(0.08f, 0.28f) * 255) << 24 | 0x3c200c); w.fill(0, y + 40, 256, 3, 0xff4c3018); }
    w.fill(0, 0, 256, 26, 0xff8a6236); w.fill(0, 230, 256, 26, 0xff8a6236); w.fill(0, 0, 26, 256, 0xff8a6236); w.fill(230, 0, 26, 256, 0xff8a6236);
    w.fill(26, 26, 204, 3, 0x60000000); w.fill(26, 26, 3, 204, 0x60000000);
    w.speckle(500, 0.15f);
    T.wood = w.done();
    Canvas t(512, 512, 0);
    t.fill(0, 0, 512, 512, 0xff7d7672);
    t.speckle(6000, 0.13f);
    t.fill(0, 0, 512, 3, 0x8c1e1818); t.fill(0, 0, 3, 512, 0x8c1e1818);
    for (int k = 0; k < 5; k++) { // oil
        float cx = rnd(70, 440), cy = rnd(50, 460);
        for (int y = -30; y < 30; y++) for (int x = -54; x < 54; x++) {
            float q = 1 - (x * x / 2900.f + y * y / 850.f);
            if (q > 0) t.fill((int)cx + x, (int)cy + y, 1, 1, (u32)(min(1.f, q * 3) * 70) << 24 | 0x281c1a);
        }
    }
    T.tar = t.done();
}

// ---------- pieces ----------

static int g_paint;
static void container(float x, float y, float z, float yaw, u32 colour, float l = 6.06f) {
    int skin = g_paint++ * 3 % 4;
    Look side = paint(colour, T.skin[skin]), door = paint(colour, T.door);
    box({x, y + 1.3f, z}, l, 2.6f, 2.44f, yaw, side, 0, &door);
}
static void crate(const Stop &s, float r, float f, float w = 1.5f, float h = 1.3f, float d = 1, float y = 0) { at(s, r, f, y, w, h, d, paint(0xffffff, T.wood)); }
static void barrier(const Stop &s, float r, float f, float w = 2.2f) {
    at(s, r, f, 0, w, 0.35f, 0.8f, paint(0xb9aea4));
    at(s, r, f, 0.35f, w, 0.75f, 0.4f, paint(0xcfc5ba));
    at(s, r, f - 0.21f, 0.72f, w, 0.16f, 0.02f, paint(0xe0402a), NO_SOLID | NO_SHADOW);
}
static void barrel(int stop, float r, float f) { g_barrels[g_barrel_count++] = {place(g_stops[stop], r, f, 0.5f), stop, true}; }
static void pickup(int stop, float r, float f, PickupKind k) {
    g_pickups[g_pickup_count++] = {place(g_stops[stop], r, f, 1.35f), stop, k, true};
    at(g_stops[stop], r, f, 0, 0.8f, 1, 0.5f, paint(0x4b5560));
}
static void crane(float x, float z) {
    Look m = paint(0x9c3a30);
    int o = NO_SOLID | NO_SHADOW;
    for (float dx = -7; dx <= 7; dx += 14) for (float dz = -5; dz <= 5; dz += 10) box({x + dx, 17, z + dz}, 1.2f, 34, 1.2f, 0, m, o);
    box({x, 34, z - 5}, 16, 2, 1.4f, 0, m, o);
    box({x, 34, z + 5}, 16, 2, 1.4f, 0, m, o);
    box({x + 12, 37, z}, 56, 2, 3, 0, m, o);
    box({x, 43, z}, 1, 13, 1, 0, m, o);
    box({x + 6, 33.5f, z}, 4, 3, 4, 0, paint(0xd9d2c5), o);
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
            for (int i = 0; i <= tall; i++) container(side * 11.6f, i * 2.6f, z, half, next());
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
            at(s, side * (r - 0.4f), f - 1, 2.6f, 1.3f, 0.7f, 0.4f, paint(0x6b6f55));
        }
    }
    crate(a, -3.4f, 13); crate(a, 3.6f, 14, 1.7f);
    barrel(0, -5, 13.6f); barrel(0, 5.2f, 15.4f);
    barrier(b, -4.2f, 12); barrier(b, 4.4f, 11);
    barrel(1, 2.6f, 14.6f); barrel(1, -5.9f, 13.5f); barrel(1, 6.2f, 17);
    pickup(1, -2.6f, 9.5f, PICK_SMG);
    crane(-30, -52); crane(28, -20); crane(62, -112); crane(100, -118);
    Look steel = paint(0xe8a020), dark = paint(0x2d3238);
    for (float x = -9.6f; x < 10; x += 19.2f) box({x, 5.5f, -51}, 0.6f, 11, 0.6f, 0, steel);
    box({0, 11, -51}, 20.4f, 0.9f, 1, 0, steel);
    box({2.5f, 10.2f, -51}, 1.8f, 1, 1.6f, 0, dark);
    box({2.5f, 7.8f, -51}, 0.05f, 4, 0.05f, 0, dark, NO_SOLID);
    container(2.5f, 3.9f, -53.5f, 0.12f, 0xc4452f);
    for (float z = -2; z > -60; z -= 28)
        for (int side = -1; side <= 1; side += 2) {
            if (side > 0 && z < -56) continue;
            box({side * 9.4f, 3.5f, z}, 0.16f, 7, 0.16f, 0, dark, NO_SOLID);
            box({side * 9.f, 7, z}, 0.9f, 0.14f, 0.4f, 0, lamp(0xffe2a8), NO_SOLID | NO_SHADOW);
        }
}

static void warehouse() {
    const Stop &s = g_stops[2];
    Look wall = paint(0x6f8590, T.wall), trim = paint(0x2b343b), rail = paint(0xffb31a);
    box({29, 4.5f, -86}, 36, 9, 0.4f, 0, wall);
    box({29, 4.5f, -58}, 36, 9, 0.4f, 0, wall);
    box({29, 9.1f, -72}, 36.6f, 0.4f, 28.6f, 0, trim);
    for (float x = 11; x < 48; x += 36) {
        for (float z = -81.5f; z < -60; z += 19) box({x, 4.5f, z}, 9, 9, 0.4f, PI / 2, wall);
        box({x, 7.5f, -72}, 0.4f, 3, 10, 0, trim);
        for (float z = -77; z < -60; z += 10) box({x, 3, z}, 0.5f, 6, 0.3f, 0, rail);
    }
    for (float x = 14; x < 47; x += 6) box({x, 8.6f, -72}, 0.3f, 0.5f, 28, 0, trim, NO_SOLID | NO_SHADOW);
    const float lamps[3] = {19, 31, 42};
    for (float x : lamps) box({x, 8.1f, -72}, 2.6f, 0.12f, 0.5f, 0, lamp(0xfff0cf), NO_SOLID | NO_SHADOW);
    at(s, 0, 26, 3.45f, 26, 0.15f, 1.8f, trim);
    for (int i = 0; i < 2; i++) at(s, 0, 25.1f, 4.1f + i * 0.5f, 26, 0.05f, 0.05f, rail, NO_SOLID);
    for (float r = -12; r <= 12; r += 3) at(s, r, 25.1f, 3.5f, 0.06f, 1.1f, 0.06f, rail, NO_SOLID);
    for (float r = -9; r < 10; r += 18) at(s, r, 26, 0, 0.3f, 3.45f, 0.3f, trim);
    const u32 load[4] = {0xb98a52, 0xc4452f, 0x2f6fa8, 0xd9d2c5};
    int n = 0;
    for (int side = -1; side <= 1; side += 2)
        for (float f = 5; f < 24; f += 6) {
            for (float o = -2.4f; o < 3; o += 4.8f) at(s, side * 11.3f, f + o, 0, 1.4f, 6, 0.14f, paint(0x2f6fa8));
            for (float y = 0.3f; y < 5; y += 2) {
                at(s, side * 11.3f, f, y - 0.1f, 1.5f, 0.12f, 4.9f, paint(0xe0702a));
                for (float o = -1.5f; o < 2; o += 1.45f)
                    if (n++ * 7 % 5) at(s, side * 11.3f, f + o, y + 0.02f, 1.1f, 0.8f + n % 3 * 0.3f, 1.1f, paint(load[n % 4]));
            }
        }
    crate(s, -3.6f, 11, 1.8f); crate(s, 3.8f, 13, 1.8f);
    for (int side = -1; side <= 1; side += 2) {
        crate(s, side * 8.6f, 9.5f, 4, 1.3f, 1.4f); crate(s, side * 8.9f, 9.5f, 3.4f, 1.3f, 1.4f, 1.3f);
        crate(s, side * 6, 22.5f, 3, 1.2f, 1.5f); crate(s, side * 6, 22.5f, 3, 1.2f, 1.5f, 1.2f);
    }
    barrel(2, -5.3f, 12); barrel(2, 2.2f, 18.4f); barrel(2, -2.9f, 22.6f); barrel(2, 5.6f, 14.4f);
    pickup(2, 2.9f, 9, PICK_SHOTGUN);
}

static void dock() {
    const Stop &s = g_stops[3];
    const float trucks[2][2] = {{9.5f, 21}, {-7.8f, 25}};
    for (int i = 0; i < 2; i++) {
        float r = trucks[i][0], f = trucks[i][1];
        at(s, r, f, 1.1f, 2.5f, 2.7f, 8, paint(0xe6ded2));
        at(s, r, f - 5.6f, 0.5f, 2.4f, 2.5f, 2.1f, paint(i ? 0x2f6fa8 : 0xc4452f));
        at(s, r, f - 6.68f, 1.7f, 2.1f, 0.9f, 0.05f, paint(0x1a2330), NO_SOLID);
        at(s, r, f - 1, 0.7f, 1.4f, 0.4f, 11, paint(0x22262b));
        const float axles[3] = {-5.6f, 1.8f, 3.2f};
        for (float o : axles) for (float d = -1.05f; d < 2; d += 2.1f)
            cylinder(move(place(s, r + d, f + o, 0.5f)) * roty(s.yaw) * rotz(PI / 2) * scale(0.5f, 0.35f, 0.5f), paint(0x17181a), 0);
    }
    at(s, 6.4f, 21.4f, 0, 3, 1.25f, 2.2f, paint(0x8d8378));
    crate(s, -4, 12, 1.8f); crate(s, 3.6f, 11, 1.8f);
    const float boxes[4][3] = {{-9.4f, 10.2f, 6.06f}, {9.4f, 10.2f, 6.06f}, {4.8f, 27, 6.06f}, {-3.9f, 28, 4.6f}};
    const u32 tint[4] = {0x3d8a72, 0xe09a2d, 0x8a3b52, 0xd9d2c5};
    for (int i = 0; i < 4; i++) { v3 p = place(s, boxes[i][0], boxes[i][1]); container(p.x, 0, p.z, s.yaw, tint[i], boxes[i][2]); }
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
    for (float z = -100; z < -44; z += 5) cylinder(move(103.2f, 0.4f, z) * scale(0.32f, 0.8f, 0.32f), paint(0x23272b), 0);
    box({122, 1.4f, -78}, 15, 9, 92, 0, paint(0x7d5a58), NO_SHADOW);
    box({122, 4.6f, -78}, 15.1f, 0.5f, 92.1f, 0, paint(0xe6ded2), NO_SHADOW);
    box({122, -1.2f, -78}, 15.2f, 0.7f, 92.2f, 0, paint(0xb5432f), NO_SHADOW);
    box({122, 12, -112}, 12, 13, 12, 0, paint(0xe6ded2), NO_SHADOW);
    box({122, 15.5f, -112}, 12.3f, 1.6f, 12.3f, 0, paint(0x1a2330), NO_SHADOW);
    const u32 colours[5] = {0xc4452f, 0x3d8a72, 0xe09a2d, 0x2f6fa8, 0x8a3b52};
    int n = 0;
    for (float z = -98; z < -40; z += 6.6f) { int tall = 1 + n % 3; for (int i = 0; i < tall; i++) container(117.5f, 5.9f + i * 2.6f, z, PI / 2, colours[n++ % 5]); }
}

static void ground() {
    Look tar = paint(0xffffff, T.tar), line = paint(0xe8b530);
    constexpr float C = 12;
    for (float x = -100; x < 104; x += C)
        for (float z = -122; z < 22; z += C) {
            bool near = (x > -26 && x < 24 && z > -96) || (z > -98 && z < -44 && x > -26);
            Builder b;
            int n = near ? 9 : 1;
            b.quad({x, 0, z}, {C, 0, 0}, {0, 0, C}, {0, 1, 0}, x / 6, z / 6, (x + C) / 6, (z + C) / 6, n, n);
            keep(b.finish(), tar, NO_SHADOW);
        }
    Builder sea;
    sea.quad({-350, -2.5f, -400}, {700, 0, 0}, {0, 0, 700}, {0, 1, 0}, 0, 0, 1, 1, 14, 14);
    keep(sea.finish(), paint(0x31476b), NO_SHADOW);
    for (float z = 4; z > -66; z -= 6) for (float x = -1.9f; x < 2; x += 3.8f) box({x, 0.012f, z}, 0.14f, 0.02f, 3.4f, 0, line, NO_SOLID | NO_SHADOW);
    for (float x = 52; x < 102; x += 6) for (float z = -73.9f; z < -70; z += 3.8f) box({x, 0.012f, z}, 3.4f, 0.02f, 0.14f, 0, line, NO_SOLID | NO_SHADOW);
}

// ---------- queries ----------

float ray_box(const xf &m, v3 h, v3 from, v3 dir, float near) {
    v3 o = unapply(m, from), d = unapply_dir(m, dir);
    float t0 = near, t1 = 1e9f;
    const float oo[3] = {o.x, o.y, o.z}, dd[3] = {d.x, d.y, d.z}, hh[3] = {h.x, h.y, h.z};
    for (int i = 0; i < 3; i++) {
        if (fabsf(dd[i]) < 1e-9f) { if (fabsf(oo[i]) > hh[i]) return -1; continue; }
        float a = (-hh[i] - oo[i]) / dd[i], b = (hh[i] - oo[i]) / dd[i];
        t0 = max(t0, min(a, b));
        t1 = min(t1, max(a, b));
    }
    return t0 <= t1 ? t0 : -1;
}
float stage_trace(v3 from, v3 dir, float near, float far) {
    if (dir.y < -1e-5f) { float t = -from.y / dir.y; if (t > near) far = min(far, t); }
    for (int i = 0; i < g_solids; i++) {
        float t = ray_box(g_solid[i].m, g_solid[i].half, from, dir, near);
        if (t >= 0 && t < far) far = t;
    }
    return far;
}

/** Bakes sky occlusion, so corners darken and objects sit on the ground. */
static void bake_job(void *, int i, int) {
    Mesh &m = *g_obj[i].mesh;
    static const float dirs[13][3] = {{0, 0, 1}, {.7f, 0, .7f}, {-.7f, 0, .7f}, {0, .7f, .7f}, {0, -.7f, .7f}, {.62f, .62f, .47f}, {-.62f, .62f, .47f},
                                      {.62f, -.62f, .47f}, {-.62f, -.62f, .47f}, {.92f, .3f, .25f}, {-.92f, -.3f, .25f}, {.3f, -.92f, .25f}, {-.3f, .92f, .25f}};
    bool detailed = m.radius < 40 && m.centre.x > -28 && m.centre.x < 112 && m.centre.z > -100;
    for (int k = 0; k < m.nv; k++) {
        Vert &v = m.v[k];
        float open = 1;
        if (detailed) {
            v3 a = unit(fabsf(v.n.y) > 0.9f ? cross(v.n, {1, 0, 0}) : cross(v.n, {0, 1, 0})), b = cross(v.n, a);
            v3 p = mix(v.p, m.centre + v.n * dot(v.p - m.centre, v.n), 0.05f) + v.n * 0.04f;
            float hit = 0, total = 0;
            for (const float *d : dirs) {
                float t = stage_trace(p, a * d[0] + b * d[1] + v.n * d[2], 0.001f, 7), w = d[2] + 0.2f;
                hit += w * (1 - t / 7);
                total += w;
            }
            open = 1 - 0.8f * hit / total;
        }
        v3 amb = ambient_at(v.p, v.n);
        bool inside = v.p.x > 11.1f && v.p.x < 46.9f && v.p.z > -85.9f && v.p.z < -58.1f && v.p.y < 9;
        v.amb = inside ? (amb - mix(g_env.ground, g_env.sky, v.n.y * 0.5f + 0.5f) * 0.72f) * lerp(1, open, 0.7f) : amb * open;
    }
}

void stage_build() {
    g_shape = {mesh_box(), mesh_sphere(), mesh_cylinder(), mesh_dome(), mesh_capsule(3.2f), mesh_cone()};
    g_env.sun_dir = unit({48, 30, 34});
    g_env.sun = {2.6f, 1.55f, 0.85f};
    g_env.sky = {0.55f, 0.56f, 0.86f};
    g_env.ground = {0.36f, 0.24f, 0.21f};
    g_env.fog = {0.62f, 0.24f, 0.13f};
    g_env.fog_near = 30;
    g_env.fog_far = 230;
    g_env.point_count = 3;
    const float lamps[3] = {19, 31, 42};
    for (int i = 0; i < 3; i++) g_env.point[i] = {{lamps[i], 7.6f, -72}, {1.7f, 1.25f, 0.8f}, 21};
    textures();
    ground();
    yard();
    warehouse();
    dock();
    pier();
    for (const Stop &s : g_stops) { // the players' own cover: never blocks their bullets
        at(s, s.side * 1.9f, 2, 0, 2.2f, 1.02f, 0.8f, paint(0x4a535c), NO_SOLID);
        at(s, s.side * 1.9f, 1.58f, 0.84f, 2.2f, 0.1f, 0.03f, paint(0x262b30), NO_SOLID);
    }
    jobs_run(bake_job, nullptr, g_objs);
    log_line("stage: %d objects, %d solids", g_objs, g_solids);
}

void stage_reset() {
    for (int i = 0; i < g_barrel_count; i++) g_barrels[i].live = true;
    for (int i = 0; i < g_pickup_count; i++) g_pickups[i].live = true;
}

void stage_draw(float time) {
    for (int i = 0; i < g_objs; i++) draw_static(g_obj[i].mesh, g_obj[i].look, g_obj[i].shadow);
    static const Look red = paint(0xd8281c), band = paint(0xffc21a), box_ = [] { Look l = paint(0x1fa36b); l.glow = 0.35f; return l; }(), strip = [] { Look l = paint(0xffffff); l.glow = 0.9f; return l; }();
    for (int i = 0; i < g_barrel_count; i++) {
        if (!g_barrels[i].live) continue;
        xf m = move(g_barrels[i].p);
        draw(g_shape.cylinder, m * scale(0.33f, 1, 0.33f), red);
        draw(g_shape.cylinder, m * move(0, 0.17f, 0) * scale(0.35f, 0.05f, 0.35f), band, false);
        draw(g_shape.cylinder, m * move(0, -0.17f, 0) * scale(0.35f, 0.05f, 0.35f), band, false);
    }
    for (int i = 0; i < g_pickup_count; i++) {
        if (!g_pickups[i].live) continue;
        xf m = move(g_pickups[i].p + v3{0, sinf(time * 3) * 0.06f, 0}) * roty(time * 1.2f);
        draw(g_shape.box, m * scale(0.9f, 0.5f, 0.45f), box_);
        draw(g_shape.box, m * scale(0.94f, 0.12f, 0.49f), strip, false);
    }
}
