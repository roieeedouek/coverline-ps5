// Mission flow, players, enemies, co-op rules, menus and HUD.
#include "actor.h"
#include "aim.h"
#include "audio.h"
#include "platform.h"
#include "stage.h"
#include "track.h"

// ================================================================ data

struct Weapon {
    const char *name;
    int mag, pellets;
    float spread, interval, break_at; // break_at: trigger travel where the shot fires
    bool automatic;
    float kick[3]; // strong, weak, seconds
};
static const Weapon WEAPONS[3] = {
    {"SIDEARM", 9, 1, 0, 0.1f, 0.5f, false, {0.55f, 0.9f, 0.11f}},
    {"RIFLE", 60, 1, 0.006f, 0.085f, 0.4f, true, {0.35f, 0.6f, 0.07f}},
    {"SHOTGUN", 8, 8, 0.025f, 0.45f, 0.62f, false, {1, 1, 0.24f}},
};
struct Kind {
    float hp;
    int score;
    v3 suit; // tint of the uniform
    int body;
    Hold hold;
    float wait0, wait1, hit;
    int burst;
    float speed, size;
};
static const Kind KINDS[5] = {
    {1, 100, {0.24f, 0.31f, 0.42f}, 1, HOLD_RIFLE, 0.9f, 2, 0.3f, 2, 5.5f, 1.05f},
    {1, 300, {0.62f, 0.09f, 0.06f}, 2, HOLD_RIFLE, 0.4f, 1, 0.9f, 1, 6.5f, 1.05f},
    {7, 600, {0.13f, 0.11f, 0.10f}, 0, HOLD_RIFLE, 0.6f, 1.2f, 0.7f, 6, 2.8f, 1.22f},
    {1, 250, {0.30f, 0.40f, 0.12f}, 2, HOLD_GRENADE, 0.8f, 1.6f, 0, 1, 5.5f, 1.05f},
    {1, 500, {0.75f, 0.48f, 0.08f}, 1, HOLD_NOTHING, 1, 1, 0, 0, 6.8f, 1.05f},
};
struct Difficulty { const char *name; float hit, warn, time; };
static const Difficulty LEVELS[3] = {{"EASY", 0.55f, 1.35f, 1.3f}, {"NORMAL", 1, 1, 1}, {"HARD", 1.4f, 0.72f, 0.85f}};

constexpr int LIVES = 5;
constexpr float EYE = 1.62f, HIDE_Y = 0.96f, BULLET_TIME = 0.24f, NEAR = 0.6f;
constexpr u32 CREAM = 0xfffff0da, AMBER = 0xffffb31a, RED = 0xffff2a1a, INK = 0xff1a1020, MINT = 0xff8dffc4;
static const u32 PCOLOUR[PLAYERS] = {0xffff7a2a, 0xff28c8ff, 0xffff5fc8, 0xffa6e83c};
static inline u32 fade(u32 c, float a) { return (c & 0xffffff) | (u32)(clamp(a, 0.f, 1.f) * (c >> 24)) << 24; }

// ================================================================ state

struct Pulse { float strong, weak, time, age; };
struct Player {
    bool joined, stick, down;
    bool gun_left; // fires with L2 instead of R2
    MotionAim aim;
    float x, y;
    // input
    bool trigger, pedal_now, pedal_latch, fire_edge, cross_edge, options_edge, triangle_edge, square_edge;
    u32 last_buttons;
    // combat
    float out; // 0 behind cover, 1 exposed
    int weapon, ammo, lives;
    int spare, spare_ammo; // the picked-up weapon while the sidearm is out, or the other way round; 0 ammo: none
    bool ducked;
    float cooldown, safe, threat, dry, kick, hurt, nudge;
    // score
    int score, combo, best_combo, shots, hits, heads, assists;
    // feel
    Pulse pulses[8];
    v3 flash;
    float flash_age, flash_time;
    // the gun in view
    xf gun;
    float recoil, recoil_v, roll, reload, lift, swipe;
    bool gun_out;
};
enum EState : u8 { E_WAIT, E_RISE, E_ENTER, E_REST, E_AIM, E_DEAD, E_GONE };
struct Enemy {
    Actor now, before; // this frame's skeleton and the last one's
    float run;
    bool posed;
    EnemyType type;
    EState state;
    u8 flags;
    int id;
    v3 pos, goal;
    float yaw, t, hp, crouch, aim, stride, flinch;
    bool danger;
    int target, shots;
    int last_hit;
    float last_hit_at;
    bool alive() const { return state < E_DEAD; }
    bool visible() const { return state > E_WAIT && state < E_GONE; }
};
struct Shell { bool on, missile; v3 from, pos, dir; float t, time, arc, puff; };
struct Boss {
    bool on, alive;
    enum : u8 { ARRIVE, MOVE, GUNS, MISSILES, CRASH } state, next;
    v3 pos, goal;
    float yaw, pitch, roll, t, time, hp, max, flash, rotor;
    int shots, calls, target;
};
struct Incoming { float t; int id, target; };
struct Mark { bool on; int id, target; float age, time, size; };
struct Spark { v3 p, v, c; float life, size; };
struct Puff { v3 p, c, v; float from, to, time, alpha, age, seed; SpriteKind kind; };
struct Glow { v3 p, c; float range, time, age; };
struct Chunk { int mesh; xf m; v3 v, spin, tint; float life, radius; bool rest, rang; }; // shell cases, dropped rifles, scrap
struct Tracer { v3 a, b, c; float time, age, width, length; };
struct Corpse { Ragdoll rag; int kind, key; };
struct Pop { v3 p; char text[28]; float age; bool big; u32 colour; };
struct Medkit { bool on; v3 p; float wait; };

enum Phase : u8 { ATTRACT, MOVING, FIGHT, CLEAR, OVER, WON };
enum Screen : u8 { NONE, TITLE, SETTINGS, PHONE, PAUSE, GAMEOVER, RESULTS };
constexpr int BOSS_ID = -7;

static struct {
    Player p[PLAYERS];
    const PadState *pads;
    Camera cam;
    Phase phase;
    Screen screen, back, back2;
    v3 eye;    // where the camera really is: cam.origin()
    v3 lean;   // smoothed head offset, in game metres
    float dt, now, phase_time, clock, shake, over_wait, countdown;
    float seconds;
    int continues, second, step;
    int stop, wave;
    // calibration
    int cal_player, cal_shot;
    quat cal_pose[3];
    const char *cal_error;
    float cal_quiet, cal_time;
    // travel
    v3 path[8];
    int path_n;
    float path_time, path_yaw, path_len;
    // actors
    Enemy e[24];
    Corpse dead[14];
    int dead_i;
    int next_id;
    Shell shell[10];
    Boss boss;
    Incoming in[16];
    int in_n;
    Mark mark[8];
    Medkit kit;
    struct { float t; int barrel, player; } fuse[8];
    // effects
    Spark spark[500];
    int spark_i;
    Puff puff[260];
    int puff_i;
    Glow glow[16];
    int glow_i;
    Chunk chunk[110];
    int chunk_i;
    Tracer tracer[100];
    int tracer_i;
    Pop pop[16];
    int pop_i;
    char banner[24], banner_sub[48], toast[40];
    float banner_age, banner_time, toast_age;
    const char *over_reason;
    // settings
    int difficulty, trigger, rumble, speed, pedal, music;
    int head, body, rears, guns; // head tracking off/subtle/full; body off/duck/full; rear speakers swapped; guns shown
    int speaker;
    int best;
    bool exit;
} G;

static const Stop &stop() { return g_stops[G.stop]; }
static const Difficulty &level() { return LEVELS[G.difficulty]; }
static int joined() { int n = 0; for (const Player &p : G.p) n += p.joined; return n; }
static bool coop() { return joined() > 1; }
/** Three or four: the screen needs a tighter layout. */
static bool crowd() { return joined() > 2; }
/** Players sit from left to right in the order of their numbers; gaps close up. */
static int seat(int i) { int n = 0; for (int k = 0; k < i; k++) n += G.p[k].joined; return n; }
/** -1 for the leftmost, 1 for the rightmost, 0 when alone. */
static float seat_x(int i) { int n = joined(); return n < 2 ? 0 : 2.f * seat(i) / (n - 1) - 1; }
static bool playing() { return G.phase == MOVING || G.phase == FIGHT || G.phase == CLEAR; }
static v3 eye_stand() { return place(stop(), 0, 0, EYE); }
static v3 eye_hide(const Stop &s) { return place(s, s.side * 1.75f, 0, HIDE_Y); }
static int slot(const Player &p) { return (int)(&p - G.p); }
static const Body &body_of(int i) { return body(min(seat(i), PEOPLE - 1)); }
static bool tracked(int i) { return track_linked() && body_of(i).seen; }
/** Standing up is stepping out; no pedal needed. */
static bool on_foot(int i) { return G.body == 2 && tracked(i); }

// ================================================================ settings file

static void save() {
    if (FILE *f = fopen(data_path("coverline.cfg"), "w")) {
        fprintf(f, "2 %d %d %d %d %d %d %d %d %d %d %d\n", G.difficulty, G.trigger, G.rumble, G.speed, G.pedal, G.music, G.best, G.head, G.body, G.rears, G.guns);
        fclose(f);
    }
}
static void load() {
    int *to[11] = {&G.difficulty, &G.trigger, &G.rumble, &G.speed, &G.pedal, &G.music, &G.best, &G.head, &G.body, &G.rears, &G.guns};
    static const int first[11] = {1, 2, 2, 1, 0, 1, 0, 2, 2, 0, 1}, most[11] = {2, 2, 2, 2, 1, 1, 999999999, 2, 2, 1, 1};
    for (int i = 0; i < 11; i++) *to[i] = first[i];
    if (FILE *f = fopen(data_path("coverline.cfg"), "r")) {
        int version = 0, v;
        if (fscanf(f, "%d", &version) == 1 && (version == 1 || version == 2))
            for (int i = 0; i < (version == 1 ? 7 : 11) && fscanf(f, "%d", &v) == 1; i++) *to[i] = clamp(v, 0, most[i]);
        fclose(f);
    }
}

// ================================================================ feel

static void pulse(Player &p, float strong, float weak, float time, float delay = 0) {
    Pulse *slot = &p.pulses[0];
    for (Pulse &q : p.pulses) if (q.age >= q.time) { slot = &q; break; }
    *slot = {strong, weak, time, -delay};
}
static void flash(Player &p, v3 c, float time) { p.flash = c; p.flash_time = time; p.flash_age = 0; }
static void all_pulse(float s, float w, float t) { for (Player &p : G.p) if (p.joined) pulse(p, s, w, t); }

static void feel(Player &p, PadOutput &o) {
    float strong = 0, weak = 0;
    for (Pulse &q : p.pulses) {
        if (q.age >= q.time) continue;
        q.age += G.dt;
        if (q.age < 0 || q.age > q.time) continue;
        float k = 1 - (q.age / q.time) * (q.age / q.time);
        strong = max(strong, q.strong * k);
        weak = max(weak, q.weak * k);
    }
    o.strong = strong * G.rumble * 0.5f;
    o.weak = weak * G.rumble * 0.5f;

    // Light bar: player colour while healthy, amber when hurt, pulsing red on the last life.
    u32 id = PCOLOUR[&p - G.p];
    v3 base = {(id >> 16 & 255) / 255.f, (id >> 8 & 255) / 255.f * 0.8f, (id & 255) / 255.f};
    v3 light = base;
    if (playing() && p.joined) {
        if (p.down) light = {0.05f, 0, 0};
        else if (p.lives == 1) light = v3{1, 0, 0} * (0.35f + 0.65f * fabsf(sinf(G.now * 5)));
        else if (p.lives <= 3) light = mix(base, {1, 0.35f, 0}, 0.6f);
    } else if (!p.joined) light = base * 0.25f;
    if (p.flash_age < p.flash_time) {
        light = mix(light, p.flash, 1 - p.flash_age / p.flash_time);
        p.flash_age += G.dt;
    }
    o.light = light;

    auto level_of = [](int most) { return (u8)(most * G.trigger / 2); };
    TriggerFx gun, pedal;
    bool fighting = p.joined && !p.down && G.screen == NONE && G.cal_player < 0 && playing();
    if (!fighting) gun = {TRIG_WEAPON, 2, 4, level_of(3)};
    else if (p.ammo <= 0) gun = {TRIG_RESIST, 1, level_of(8), 0}; // empty: a dead, hard wall
    else if (p.weapon == 0) gun = {TRIG_WEAPON, 2, 5, level_of(7)};
    else if (p.weapon == 1) gun = {TRIG_VIBRATE, 3, level_of(7), 12};
    else gun = {TRIG_WEAPON, 3, 7, level_of(8)};
    if (fighting && G.phase == FIGHT) pedal = {TRIG_RESIST, 3, level_of(4), 0};
    if (!G.trigger) gun = pedal = {};
    o.right = p.gun_left ? pedal : gun;
    o.left = p.gun_left ? gun : pedal;
}

// ================================================================ effects

static void sparks(v3 at, int n, v3 c, float speed, float up = 1.5f, v3 along = {0, 0, 0}) {
    for (int i = 0; i < n; i++) {
        Spark &s = G.spark[G.spark_i++ % countof(G.spark)];
        s = {at, (rnd_dir() + along) * (speed * rnd(0.25f, 1)) + v3{0, up, 0}, c * rnd(0.5f, 1.4f), rnd(0.2f, 0.7f), rnd(0.008f, 0.018f)};
    }
}
static void puff(v3 at, SpriteKind k, v3 c, float from, float to, float time, float alpha = 1, float rise = 0, float delay = 0, v3 drift = {0, 0, 0}) {
    G.puff[G.puff_i++ % countof(G.puff)] = {at, c, drift + v3{0, rise, 0}, from, to, time, alpha, -delay, rnd(0, 100), k};
}
static void shine(v3 at, v3 c, float range, float time) { G.glow[G.glow_i++ % countof(G.glow)] = {at, c, range, time, 0}; }
static void chunk(int mesh_, const xf &m, v3 v, v3 spin, float life, float radius, v3 tint = {1, 1, 1}) {
    G.chunk[G.chunk_i++ % countof(G.chunk)] = {mesh_, m, v, spin, tint, life, radius, false, false};
}
static const v3 FIRE = {14, 6, 1.7f}, SMOKE = {0.16f, 0.14f, 0.13f}, DUST = {0.42f, 0.37f, 0.32f}, HOT = {16, 1.0f, 0.4f};
static void tracer(v3 a, v3 b, v3 c, float time, float width, float length) {
    G.tracer[G.tracer_i++ % countof(G.tracer)] = {a, b, c, time, 0, width, length};
}
static void pop(v3 at, bool big, u32 colour, const char *label, int points) {
    Pop &p = G.pop[G.pop_i++ % countof(G.pop)];
    p = {at, {}, 0, big, colour};
    snprintf(p.text, sizeof p.text, *label ? "%s %d" : "%s%d", label, points);
}
static void banner(const char *text, const char *sub, float time) {
    snprintf(G.banner, sizeof G.banner, "%s", text);
    snprintf(G.banner_sub, sizeof G.banner_sub, "%s", sub);
    G.banner_age = 0;
    G.banner_time = time;
}
static void toast(const char *s) { snprintf(G.toast, sizeof G.toast, "%s", s); G.toast_age = 0; }

static void boom(v3 at, float size) {
    float power = min(1.f, size * 12 / max(6.f, len(at - G.eye)));
    puff(at, SPR_FLASH, {60, 38, 16}, 2 * size, 6 * size, 0.09f);
    puff(at, SPR_WAVE, {1, 1, 1}, 1 * size, 11 * size, 0.35f, 0.5f);
    for (int i = 0; i < 9; i++) puff(at + rnd_dir() * (0.6f * size), SPR_FIRE, FIRE, 1.1f * size, rnd(2.8f, 4.4f) * size, rnd(0.45f, 0.85f), 1, 1.2f, rnd(0, 0.08f), rnd_dir() * 1.6f);
    for (int i = 0; i < 12; i++) puff(at + rnd_dir() * (0.8f * size), SPR_SMOKE, SMOKE * rnd(0.5f, 1), 1.4f * size, rnd(4, 6.5f) * size, rnd(1.8f, 3.6f), 0.6f, rnd(0.8f, 2), rnd(0.05f, 0.25f), rnd_dir() * 0.9f);
    if (at.y < 2.5f) for (int i = 0; i < 8; i++) { // dust racing out along the ground
        float a = rnd(0, 2 * PI);
        puff({at.x + cosf(a) * size, 0.3f, at.z + sinf(a) * size}, SPR_SMOKE, DUST, 0.7f * size, 3 * size, rnd(0.9f, 1.6f), 0.35f, 0.2f, 0, v3{cosf(a), 0, sinf(a)} * (4.5f * size));
    }
    sparks(at, (int)(70 * min(1.f, size)), {26, 12, 3.5f}, 15 * size, 4);
    static const int cube = mesh("cube");
    for (int i = 0; i < 9; i++) {
        v3 k = {rnd(0.02f, 0.11f), rnd(0.01f, 0.03f), rnd(0.03f, 0.16f)};
        chunk(cube, move(at) * roty(rnd(0, 6)) * scale(k.x, k.y, k.z), (rnd_dir() + v3{0, 0.8f, 0}) * rnd(4, 11), rnd_dir() * rnd(5, 18), rnd(3, 6), 0.03f, v3{0.05f, 0.045f, 0.04f});
    }
    shine(at + v3{0, 0.5f, 0}, v3{420, 200, 60} * size, 22 * size, 0.55f);
    if (at.y < 3) decal({at.x, 0.01f, at.z}, {0, 1, 0}, 2.2f * size);
    snd_explosion(at, size);
    for (Player &p : G.p) if (p.joined) { pulse(p, power, power * 0.6f, 0.45f); flash(p, {1, 0.35f, 0}, 0.3f); }
    G.shake = max(G.shake, power * 0.06f);
}

static void update_effects() {
    float dt = G.dt;
    for (Spark &s : G.spark) {
        if (s.life <= 0) continue;
        s.life -= dt;
        s.v.y -= 12 * dt;
        s.v = s.v * (1 - 1.2f * dt);
        s.p += s.v * dt;
        if (s.p.y < 0.02f) { s.p.y = 0.02f; s.v = {s.v.x * 0.6f, s.v.y * -0.4f, s.v.z * 0.6f}; }
        s.c = s.c * (1 - 2.6f * dt);
    }
    for (Puff &p : G.puff) if (p.age < p.time) { p.age += dt; if (p.age > 0) { p.p += p.v * dt; p.v = p.v * (1 - min(1.f, 1.8f * dt)); } }
    for (Glow &g : G.glow) if (g.age < g.time) g.age += dt;
    for (Tracer &t : G.tracer) if (t.age < t.time) t.age += dt;
    for (Pop &p : G.pop) p.age += dt;
    for (Chunk &c : G.chunk) {
        if (c.life <= 0) continue;
        c.life -= dt;
        if (c.rest) continue;
        c.v.y -= 9.8f * dt;
        c.m.p += c.v * dt;
        float a = len(c.spin) * dt;
        if (a > 1e-4f) { quat q = from_rotvec(c.spin * dt); c.m.x = rotate(q, c.m.x); c.m.y = rotate(q, c.m.y); c.m.z = rotate(q, c.m.z); }
        v3 free = c.m.p;
        if (stage_push(c.m.p, c.radius)) {
            v3 n = unit(c.m.p - free);
            float in = dot(c.v, n);
            if (in < 0) {
                if (!c.rang && in < -1 && len(c.m.p - G.eye) < 12) { c.rang = true; if (c.radius < 0.02f) snd_casing(c.m.p); else snd_fall(c.m.p); }
                c.v = (c.v - n * (in * 1.35f)) * 0.62f;
                c.spin = c.spin * 0.5f;
            }
            if (len(c.v) < 0.35f) c.rest = true;
        }
    }
    for (Corpse &c : G.dead) if (c.rag.step(dt)) { snd_fall(c.rag.p[0]); puff({c.rag.p[0].x, 0.1f, c.rag.p[0].z}, SPR_SMOKE, DUST, 0.4f, 1.6f, 0.8f, 0.25f, 0.2f); }
}
static xf look_along(v3 at, v3 dir) {
    v3 z = unit(dir), x = unit(cross(fabsf(z.y) > 0.98f ? v3{1, 0, 0} : v3{0, 1, 0}, z));
    return {x, cross(z, x), z, at};
}
static void draw_effects() {
    for (const Spark &s : G.spark) if (s.life > 0) sprite({s.p, s.size, s.c, min(1.f, s.life * 5), s.v * 0.035f, 0, SPR_STREAK});
    for (const Puff &p : G.puff) {
        if (p.age < 0 || p.age >= p.time) continue;
        float k = p.age / p.time, a = p.kind == SPR_SMOKE ? min(1.f, k * 6) * (1 - k) * (1 - k) * 1.5f : 1 - k * k;
        sprite({p.p, lerp(p.from, p.to, 1 - (1 - k) * (1 - k)), p.c, min(1.f, a) * p.alpha, {0, 0, 0}, k, p.kind, p.seed, p.seed + k * 0.5f});
    }
    for (const Tracer &t : G.tracer) {
        if (t.age >= t.time) continue;
        v3 d = t.b - t.a, at = t.a + d * (t.age / t.time);
        if (len(at - G.eye) < 1.2f) continue; // would fill the screen
        sprite({at, t.width, t.c, 1, d * t.length, 0, SPR_STREAK});
    }
    for (const Glow &g : G.glow) if (g.age < g.time) { float k = 1 - g.age / g.time; light(g.p, g.c * (k * k), g.range); }
    for (const Chunk &c : G.chunk) {
        if (c.life <= 0) continue;
        Look l;
        l.colour = c.tint;
        static const int flat = material("flat"), cube = mesh("cube"), ball = mesh("sphere");
        if (c.mesh == cube || c.mesh == ball) l.mat = flat;
        xf m = c.m;
        if (c.life < 0.5f) m = m * scale(c.life * 2, c.life * 2, c.life * 2);
        draw(c.mesh, m, l);
    }
}

// ================================================================ marks: "this shot will hit P1"

static void mark(int id, int target, float time, float size) {
    for (Mark &m : G.mark) if (m.on && m.id == id) m.on = false;
    for (Mark &m : G.mark) if (!m.on) { m = {true, id, target, 0, time, size}; return; }
}
static void unmark(int id) { for (Mark &m : G.mark) if (m.id == id) m.on = false; }

// ================================================================ enemies

/** One skeleton for drawing and for hit testing, so what you see is what you hit. */
static void pose_enemy(Enemy &e) {
    const Kind &k = KINDS[e.type];
    Stance s = {e.pos, e.yaw, k.size, e.crouch, e.aim, e.run, e.stride, G.now + e.id * 0.73f, e.flinch, k.hold, G.eye - v3{0, 0.12f, 0}};
    e.before = e.now;
    actor_pose(s, e.now);
    if (!e.posed) e.before = e.now;
    e.posed = true;
}
static v3 enemy_muzzle(const Enemy &e) { return e.now.muzzle; }
static v3 enemy_chest(const Enemy &e) { return actor_chest(e.now); }
static Look uniform(int kind, float glow) {
    Look l;
    l.colour = KINDS[kind].suit;
    l.glow = glow;
    return l;
}
static void draw_enemy(const Enemy &e) {
    if (!e.visible() || !e.posed) return;
    const Kind &k = KINDS[e.type];
    int key = 1 + (int)(&e - G.e);
    actor_draw(e.now, k.body, uniform(e.type, e.flinch * 0.25f), key);
    if (e.type != BOMBER || e.state != E_REST || e.t < 1) actor_gun(e.now, k.hold, key + 100);
    if (e.type == RUNNER) { // the loot
        static const int box_ = mesh("toolbox");
        const xf &h = e.now.bone[28]; // right hand
        draw(box_, move(h.p + h.x * 0.12f - v3{0, 0.30f, 0}) * roty(e.yaw) * scale(1.2f, 1.2f, 1.2f), Look(), key + 100);
    }
}
/** The body stays where it falls; the rifle clatters down beside it. */
static void collapse(const Enemy &e, int bone, v3 push) {
    int i = G.dead_i++ % countof(G.dead);
    Corpse &c = G.dead[i];
    c.kind = e.type;
    c.key = 60 + i;
    c.rag.start(e.now, e.before, G.dt, KINDS[e.type].size, bone, push);
    if (KINDS[e.type].hold == HOLD_RIFLE) {
        static const int rifle = mesh("rifle");
        chunk(rifle, e.now.gun * roty(-PI / 2), push * 0.35f + v3{rnd(-0.6f, 0.6f), 1.2f, rnd(-0.6f, 0.6f)}, rnd_dir() * 5, 14, 0.045f);
    }
}

static void spawn(const Spec &s) {
    for (Enemy &e : G.e) {
        if (e.state != E_GONE) continue;
        e = {};
        e.type = s.type;
        e.flags = s.flags;
        e.state = E_WAIT;
        e.id = ++G.next_id;
        e.t = s.delay;
        e.hp = KINDS[s.type].hp;
        e.goal = place(stop(), s.r, s.f, s.y);
        e.pos = place(stop(), s.fr, s.ff, s.fy);
        e.last_hit = -1;
        if (s.flags & RISE) e.crouch = 1;
        else e.run = 1;
        return;
    }
}

static bool exposed(const Player &p) { return p.joined && !p.down && p.out > 0.35f; }
/** Picks who to shoot at: someone out of cover if possible, otherwise anyone standing. */
static int choose_target() {
    int pick[PLAYERS], n = 0;
    for (int pass = 0; pass < 2 && !n; pass++)
        for (int i = 0; i < PLAYERS; i++) if (G.p[i].joined && !G.p[i].down && (pass || G.p[i].out > 0.35f)) pick[n++] = i;
    return n ? pick[(int)(rnd() * n)] : 0;
}
/** One marked shot at a time per player, with a gap after it to peek and return fire. */
static bool claim_threat(int target, float windup) {
    Player &p = G.p[target];
    if (p.threat > 0) return false;
    p.threat = windup + BULLET_TIME + 0.7f * level().warn;
    return true;
}
static void warn(int id, int target, v3 at, float time, float size) {
    snd_warn(at);
    pulse(G.p[target], 0, 0.35f, 0.06f);
    flash(G.p[target], {1, 0, 0}, 0.12f);
    mark(id, target, time + BULLET_TIME, size); // closes exactly as the shot lands
}
static void enemy_fire(int id, v3 from, bool danger, int target) {
    puff(from, SPR_FLASH, danger ? v3{44, 9, 3} : v3{36, 22, 9}, 0.35f, danger ? 1.3f : 0.75f, 0.06f);
    puff(from, SPR_SMOKE, SMOKE * 2, 0.15f, 0.7f, 0.7f, 0.3f, 0.5f);
    shine(from, danger ? v3{60, 14, 5} : v3{40, 24, 9}, 9, 0.07f);
    v3 to = G.eye - v3{0, 0.08f, 0};
    if (coop()) to += v3{cosf(stop().yaw), 0, -sinf(stop().yaw)} * (seat_x(target) * 0.3f);
    if (!danger) to += {rnd(-1.5f, 1.5f), rnd(-0.2f, 1.4f), rnd(-1.5f, 1.5f)};
    float time = danger ? BULLET_TIME : 0.14f;
    tracer(from, to, danger ? HOT * 1.6f : v3{20, 13, 5}, time, danger ? 0.05f : 0.018f, danger ? 0.16f : 0.2f);
    snd_enemy_shot(from, id == BOSS_ID, danger);
    if (danger && G.in_n < countof(G.in)) G.in[G.in_n++] = {time, id, target};
}
static void launch(v3 from, bool missile, float time, float arc, float delay) {
    for (Shell &s : G.shell) if (!s.on) { s = {true, missile, from, from, {0, 0, 1}, -delay, time, arc, 0}; return; }
}

static void rest(Enemy &e, float scale_ = 1) {
    e.state = E_REST;
    e.t = rnd(KINDS[e.type].wait0, KINDS[e.type].wait1) * scale_;
}

static void update_enemy(Enemy &e) {
    if (e.state == E_GONE) return;
    float dt = G.dt;
    const Kind &k = KINDS[e.type];
    e.t -= dt;
    float crouch = 0, aim = 0;
    bool run = false;
    switch (e.state) {
    case E_WAIT:
        if (e.t > 0) return;
        e.state = e.flags & RISE ? E_RISE : E_ENTER;
        e.t = 0.4f;
        break;
    case E_RISE:
        if (e.t <= 0) rest(e, 0.5f);
        break;
    case E_ENTER: {
        run = true;
        v3 d = e.goal - e.pos;
        float l = len(d);
        e.yaw = atan2f(d.x, d.z);
        if (l < k.speed * dt * 1.1f) {
            e.pos = e.goal;
            if (e.type == RUNNER) { e.state = E_GONE; return; }
            rest(e, 0.55f);
        } else e.pos += d * (k.speed * dt / l);
        break;
    }
    case E_REST:
        crouch = e.flags & DUCK ? 1 : 0;
        aim = 0.35f;
        if (e.t <= 0) {
            float w = level().warn;
            e.state = E_AIM;
            e.target = choose_target();
            e.danger = e.type != BOMBER && rnd() < k.hit * level().hit && claim_threat(e.target, 0.8f * w);
            e.t = (e.danger ? 0.8f : 0.55f) * w;
            e.shots = k.burst;
            if (e.danger) warn(e.id, e.target, enemy_muzzle(e), e.t, 1);
        }
        break;
    case E_AIM:
        aim = 1;
        if (e.t > 0) break;
        if (e.type == BOMBER) {
            launch(enemy_muzzle(e), false, 2.1f, 3.4f, 0);
            rest(e, 2.2f);
            break;
        }
        enemy_fire(e.id, enemy_muzzle(e), e.danger, e.target);
        e.danger = false; // only the first round of a burst is on target
        if (--e.shots > 0) e.t = 0.13f;
        else rest(e);
        break;
    default: break;
    }
    e.crouch = ease(e.crouch, crouch, 13, dt);
    e.aim = ease(e.aim, run ? 0.2f : aim, 14, dt);
    e.flinch = max(0.f, e.flinch - dt * 5);
    e.run = ease(e.run, run, 11, dt);
    if (!run) e.yaw = turn(e.yaw, atan2f(G.eye.x - e.pos.x, G.eye.z - e.pos.z), min(1.f, dt * 12));
    float was = e.stride;
    e.stride += dt * k.speed / (3.5f * k.size);
    if (run && (int)(was * 2) != (int)(e.stride * 2)) snd_step(e.pos, 0.35f);
    pose_enemy(e);
}

static void hurt_enemy(Enemy &e, float damage, bool head, v3 push, int bone = 3) {
    if (!e.alive()) return;
    e.hp -= head ? damage * 3 : damage;
    e.flinch = 1;
    if (e.hp > 0 || !e.posed) return;
    collapse(e, bone, push);
    e.state = E_GONE;
    unmark(e.id);
}

// ================================================================ gunship

constexpr float HIND = 0.8f;
static xf boss_pose() { return move(G.boss.pos) * roty(G.boss.yaw) * rotx(G.boss.pitch) * rotz(G.boss.roll) * scale(HIND, HIND, HIND); }
static v3 boss_muzzle() { return boss_pose()({0, -2.2f, 8.5f}); }

static void draw_boss() {
    const Boss &b = G.boss;
    if (!b.on) return;
    static const int hull = mesh("hind"), blades = mesh("rotor");
    xf r = boss_pose();
    Look l;
    l.colour = {0.30f, 0.34f, 0.26f};
    l.glow = b.flash * 0.12f;
    draw(hull, r * roty(PI), l, 130);
    draw(blades, r * move(0, 1.15f, 2.33f) * roty(b.rotor), Look(), 131);
    // Landing light, sweeping the pier, and navigation lights.
    if (b.alive) {
        v3 lamp_ = r({0.4f, -1.9f, 6.8f});
        sprite({lamp_, 0.9f, {9, 8.5f, 7}, 1, {0, 0, 0}, 0, SPR_GLOW});
        light(lamp_ + unit(r.z) * 1.5f, {120, 110, 90}, 26);
        if (fmodf(b.time, 1) < 0.12f) for (int s = -1; s <= 1; s += 2) sprite({r({s * 3.95f, -1.2f, 1.2f}), 0.5f, s > 0 ? v3{0.5f, 10, 2} : v3{12, 0.6f, 0.3f}, 1, {0, 0, 0}, 0, SPR_GLOW});
    }
}

static void reposition(float extra = 0) {
    Boss &b = G.boss;
    b.state = Boss::MOVE;
    b.goal = place(stop(), rnd(-8, 8), rnd(19, 25), rnd(6.8f, 8.6f));
    b.t = rnd(1.6f, 2.4f) + extra;
}
static void update_boss() {
    Boss &b = G.boss;
    if (!b.on) return;
    float dt = G.dt;
    b.time += dt;
    b.t -= dt;
    b.rotor = wrap(b.rotor + dt * 26);
    b.flash = max(0.f, b.flash - dt * 8);
    if (b.state == Boss::CRASH) {
        float age = -b.t;
        b.yaw += dt * (2 + age * 3);
        b.roll += dt * 0.25f;
        b.pos.y -= dt * age * 3.2f;
        if (age > b.shots * 0.22f) { b.shots++; boom(boss_pose()({rnd(-1, 1), rnd(0, 1), rnd(-3, 5)}), 0.8f); }
        if (rnd() < dt * 40) puff(boss_pose()({0, 1, 0}), SPR_SMOKE, SMOKE * 0.5f, 1, 5, 2.4f, 0.8f, 1);
        audio_rotor(b.pos, 0.5f, max(0.5f, 1 - age * 0.2f));
        if (b.pos.y < 1.6f || age > 3) { boom(b.pos, 2.4f); boom(boss_pose()({0, 0, 5}), 1.6f); audio_rotor(b.pos, 0, 1); b.on = false; }
        return;
    }
    v3 want = b.goal + v3{sinf(b.time * 1.1f) * 0.7f, sinf(b.time * 1.7f) * 0.4f, 0}, d = want - b.pos;
    b.pos += d * (1 - expf(-1.6f * dt));
    b.yaw = atan2f(G.eye.x - b.pos.x, G.eye.z - b.pos.z);
    audio_rotor(b.pos, 0.5f, 1 + clamp(len(d) * 0.01f, 0.f, 0.08f));
    b.pitch = 0.18f;
    float side = dot(d, {cosf(stop().yaw), 0, -sinf(stop().yaw)});
    b.roll = ease(b.roll, clamp(side * 0.07f, -0.4f, 0.4f), 4, dt);
    if (b.hp < b.max * 0.35f && rnd() < dt * 14) puff(boss_pose()({0.9f, 0.6f, 1}), SPR_SMOKE, SMOKE * 0.6f, 0.6f, 3.4f, 1.6f, 0.6f, 1);
    if (b.t > 0) return;
    float w = level().warn;
    if (b.state == Boss::GUNS) {
        enemy_fire(BOSS_ID, boss_muzzle(), b.shots % 5 == 4, b.target);
        b.t = 0.085f;
        if (--b.shots <= 0) { unmark(BOSS_ID); reposition(); }
        return;
    }
    if (b.state == Boss::MISSILES) {
        for (int i = 0; i < b.shots; i++) launch(boss_pose()({i % 2 ? 3.2f : -3.2f, -1.7f, 2}), true, 2.5f * w, i % 2 ? 1.5f : 3, i * 0.55f);
        reposition(1.6f);
        return;
    }
    b.state = b.next;
    b.next = b.next == Boss::GUNS ? Boss::MISSILES : Boss::GUNS;
    if (b.state == Boss::GUNS) {
        b.target = choose_target();
        b.shots = 14;
        b.t = 1.05f * w;
        warn(BOSS_ID, b.target, boss_muzzle(), b.t, 1.8f);
    } else {
        b.shots = (b.hp < b.max / 2 ? 4 : 3) + max(0, joined() - 1);
        b.t = 0.5f;
    }
}

// ================================================================ mission flow

static void clear_actors() {
    for (Enemy &e : G.e) e.state = E_GONE;
    for (Shell &s : G.shell) s.on = false;
    for (Mark &m : G.mark) m.on = false;
    for (auto &f : G.fuse) f.t = 0;
    if (G.boss.on) audio_rotor(G.boss.pos, 0, 1);
    G.boss.on = false;
    G.in_n = 0;
    G.kit.on = false;
    G.kit.wait = 0;
}
static void equip(Player &p, int weapon) { p.weapon = weapon; p.ammo = WEAPONS[weapon].mag; }
/** Sidearm out, picked-up weapon away, or back again. */
static void swap_weapon(Player &p) {
    if (!p.spare_ammo) return;
    int w = p.weapon, a = p.ammo;
    p.weapon = p.spare;
    p.ammo = p.spare_ammo;
    p.spare = w;
    p.spare_ammo = max(1, a);
    p.cooldown = max(p.cooldown, 0.25f);
    p.reload = 0.35f;
    snd_switch(slot(p));
    pulse(p, 0.2f, 0.6f, 0.06f);
}
static void fresh(Player &p, int lives) {
    p.lives = lives;
    p.down = false;
    p.out = 0;
    p.safe = p.threat = p.cooldown = p.hurt = 0;
    p.pedal_latch = false;
    p.combo = 0;
    p.spare_ammo = 0;
    equip(p, 0);
}
static void wipe_score(Player &p) { p.score = p.combo = p.best_combo = p.shots = p.hits = p.heads = p.assists = 0; }

static void travel(float yaw, float time) {
    G.phase = MOVING;
    G.phase_time = 0;
    G.path_yaw = yaw;
    G.path_time = time;
    G.path_len = 0;
    for (int i = 1; i < G.path_n; i++) G.path_len += len(G.path[i] - G.path[i - 1]);
    audio_mood(MOOD_MOVE);
}
static void go(Screen s) { G.screen = s; if (s != NONE) G.banner_time = 0; }

static void start_mission() {
    clear_actors();
    stage_reset();
    decals_clear();
    for (Corpse &c : G.dead) c.rag.on = false;
    for (Player &p : G.p) { wipe_score(p); fresh(p, LIVES); }
    G.seconds = 0;
    G.continues = 0;
    G.stop = 0;
    const Stop &s = stop();
    G.path[0] = place(s, 0, -9, EYE);
    G.path[1] = place(s, 0, -4, EYE);
    G.path[2] = eye_hide(s);
    G.path_n = 3;
    G.cam.yaw = s.yaw;
    G.cam.pitch = G.cam.roll = 0;
    travel(s.yaw, 2.6f);
    go(NONE);
    banner("PIER 9", coop() ? "They took the harbour. Take it back, together." : "They took the harbour. Take it back.", 2.4f);
}

static void next_wave() {
    G.wave++;
    const Wave &w = stop().waves[G.wave];
    for (int i = 0; i < w.count; i++) spawn(w.spec[i]);
    // More guns, more targets: ground troops again, on the other side and further back.
    static const float across[3] = {-0.45f, 0.6f, -0.8f}, back[3] = {2.5f, 4, 1.2f};
    int extra = 0, most = 2 * (joined() - 1);
    for (int pass = 0; pass < 3; pass++) for (int i = 0; i < w.count && extra < most; i++) {
        Spec s = w.spec[i];
        if (s.y || s.type == RUNNER || s.type == HEAVY) continue;
        s.r *= across[pass];
        s.f += back[pass];
        if (pass) { // the first pass is known to fit; the others may land behind something
            v3 to = place(stop(), s.r, s.f, 1.35f) - eye_stand();
            float l = len(to);
            if (stage_trace(eye_stand(), to * (1 / l), NEAR, 400) < l + 0.3f) continue;
        }
        s.type = extra % 3 == 0 && G.wave ? ELITE : GRUNT;
        if (pass != 1) s.fr = -s.fr;
        s.delay += 1.3f + pass * 1.2f;
        s.flags = 0;
        spawn(s);
        extra++;
    }
}
static void begin_fight() {
    const Stop &s = stop();
    G.phase = FIGHT;
    G.phase_time = 0;
    G.clock = s.time * level().time;
    G.second = 99;
    G.wave = -1;
    G.kit.on = false;
    for (Player &p : G.p) {
        if (!p.joined) continue;
        if (p.down) fresh(p, 2);
        p.out = 0;
        p.pedal_latch = false;
        p.threat = 0;
    }
    audio_mood(s.boss ? MOOD_BOSS : MOOD_FIGHT);
    snd_go();
    banner("ACTION!", s.name, 1.1f);
    if (s.boss) {
        Boss &b = G.boss;
        b = {};
        b.on = b.alive = true;
        b.state = Boss::ARRIVE;
        b.next = Boss::GUNS;
        b.pos = place(s, -40, 70, 30);
        b.goal = place(s, 0, 23, 7.6f);
        b.hp = b.max = 25 + 60 * max(1, joined());
        b.t = 3;
    } else next_wave();
}
static void reinforce() {
    static const Spec crew[6] = {{GRUNT, -5, 10.4f, 0, -11, 12.5f, 0, 0.2f, DUCK}, {ELITE, 5, 10.4f, 0, 11, 12.5f, 0, 1.2f, DUCK},
                                 {GRUNT, 2, 15, 0, 11, 14, 0, 0.8f, 0}, {GRUNT, -2, 16, 0, -11, 14.5f, 0, 1.8f, 0},
                                 {ELITE, -6.5f, 14, 0, -12, 14, 0, 2.6f, 0}, {GRUNT, 6.5f, 14, 0, 12, 14, 0, 3.2f, 0}};
    for (int i = 0; i < min(6, 1 + joined() + (joined() > 1)); i++) spawn(crew[i]);
}
static void cleared() {
    for (Shell &s : G.shell) s.on = false;
    int bonus = (int)(G.clock + 0.5f) * 50;
    for (Player &p : G.p) if (p.joined) p.score += bonus;
    G.phase = CLEAR;
    G.phase_time = 0;
    snd_pickup();
    char sub[40];
    snprintf(sub, sizeof sub, "Time bonus %d", bonus);
    banner(stop().boss ? "GUNSHIP DOWN" : "AREA CLEAR", sub, stop().boss ? 3 : 1.5f);
}
static void advance() {
    if (stop().boss) {
        G.phase = WON;
        audio_mood(MOOD_MENU);
        int total = 0;
        for (Player &p : G.p) if (p.joined) {
            p.score += p.lives * 1000 + (p.shots ? (int)(10000.f * p.hits / p.shots) : 0);
            total += p.score;
        }
        if (total > G.best) { G.best = total; save(); }
        go(RESULTS);
        G.over_wait = 1;
        return;
    }
    const Stop &prev = stop();
    G.path[0] = G.cam.pos;
    G.path[1] = place(prev, 0, 3.5f, EYE);
    G.path_n = 2;
    G.stop++;
    const Stop &s = stop();
    for (int i = 0; i < s.vias; i++) G.path[G.path_n++] = {s.via[i][0], EYE, s.via[i][1]};
    G.path[G.path_n++] = place(s, 0, -2.5f, EYE);
    G.path[G.path_n++] = eye_hide(s);
    travel(s.yaw, s.vias > 1 ? 7.5f : 5.5f);
    banner("MOVE!", s.name, 1.6f);
}
static void game_over(const char *why) {
    G.phase = OVER;
    G.phase_time = 0;
    for (Mark &m : G.mark) m.on = false;
    G.over_reason = why;
    G.over_wait = 0.9f; // so a stray shot can't pick a button
    G.countdown = 9.99f;
    audio_mood(MOOD_MENU);
    go(GAMEOVER);
}
static void continue_mission() {
    G.continues++;
    clear_actors();
    for (Player &p : G.p) { p.score /= 2; fresh(p, LIVES); }
    for (int i = 0; i < g_barrel_count; i++) if (g_barrels[i].stop == G.stop) g_barrels[i].live = true;
    for (int i = 0; i < g_pickup_count; i++) if (g_pickups[i].stop == G.stop) g_pickups[i].live = true;
    go(NONE);
    begin_fight();
}
static void to_title() {
    clear_actors();
    stage_reset();
    decals_clear();
    for (Corpse &c : G.dead) c.rag.on = false;
    G.phase = ATTRACT;
    audio_mood(MOOD_MENU);
    go(TITLE);
}

// ================================================================ damage to players

static void hurt_player(int i) {
    Player &p = G.p[i];
    if (!p.joined || p.down || p.safe > 0 || G.phase != FIGHT) return;
    p.safe = 1.6f;
    p.combo = 0;
    p.hurt = 1;
    p.lives--;
    G.shake = 0.09f;
    snd_hurt(i);
    pulse(p, 1, 1, 0.5f);
    pulse(p, 0.6f, 0, 0.25f, 0.55f);
    flash(p, {1, 0, 0}, 0.6f);
    if (p.lives > 0) return;
    p.down = true;
    p.out = 0;
    bool anyone = false;
    for (Player &q : G.p) anyone |= q.joined && !q.down;
    if (!anyone) { game_over(crowd() ? "EVERYONE WENT DOWN" : coop() ? "YOU BOTH WENT DOWN" : "YOU WENT DOWN"); return; }
    if (!G.kit.on && G.kit.wait <= 0) G.kit = {false, {}, 4}; // one medkit brings back everyone who is down
    char s[40];
    snprintf(s, sizeof s, "P%d IS DOWN", i + 1);
    toast(s);
}

// ================================================================ shooting

static void score(Player &p, int points, v3 at, const char *label, bool show = true) {
    int mult = min(5, 1 + p.combo / 6);
    p.score += points * mult;
    if (show) pop(at, *label != 0, coop() ? PCOLOUR[&p - G.p] : *label ? AMBER : CREAM, label, points * mult);
}
static void killed(Player &p, Enemy &e, bool head) {
    if (head) p.heads++;
    int me = &p - G.p;
    bool cross_fire = coop() && e.last_hit >= 0 && e.last_hit != me && G.now - e.last_hit_at < 1;
    score(p, KINDS[e.type].score * (head ? 2 : 1), enemy_chest(e), head ? "HEADSHOT" : "");
    if (cross_fire) {
        Player &mate = G.p[e.last_hit];
        mate.score += 300;
        p.score += 300;
        mate.assists++;
        p.assists++;
        toast("CROSSFIRE  +300 EACH");
    }
    if (e.type == RUNNER) {
        G.clock += 8;
        toast("TIME +8");
        snd_pickup();
    }
}
static void detonate(int i, Player &p) {
    Barrel &b = g_barrels[i];
    if (!b.live) return;
    b.live = false;
    boom(b.p, 1);
    for (Enemy &e : G.e)
        if (e.alive() && e.visible() && len(e.pos - b.p) < 3.6f) { hurt_enemy(e, 6, false, unit(e.pos - b.p) * 5 + v3{0, 3.6f, 0}); if (!e.alive()) killed(p, e, false); }
    for (int k = 0; k < g_barrel_count; k++)
        if (g_barrels[k].live && len(g_barrels[k].p - b.p) < 3.2f)
            for (auto &f : G.fuse) if (f.t <= 0) { f = {0.14f, k, (int)(&p - G.p)}; break; }
}

struct Hit { float t = 1e9f; Enemy *enemy = nullptr; Shell *shell = nullptr; int barrel = -1, pickup = -1; bool boss = false, head = false, legs = false, kit = false; int bone = 3; };

static Hit cast(v3 from, v3 dir) {
    Hit h;
    auto closer = [&](const xf &m, v3 half) {
        float t = ray_box(m, half, from, dir, NEAR);
        if (t < 0 || t >= h.t) return false;
        h = Hit();
        h.t = t;
        return true;
    };
    for (Enemy &e : G.e) {
        if (!e.alive() || !e.visible()) continue;
        if (!e.posed) continue;
        Part part = PART_BODY;
        int bone = 3;
        float t = actor_hit(e.now, KINDS[e.type].size, from, dir, NEAR, part, bone);
        if (t < 0 || t >= h.t) continue;
        h = Hit();
        h.t = t;
        h.enemy = &e;
        h.head = part == PART_HEAD;
        h.legs = part == PART_LIMB;
        h.bone = bone;
    }
    for (Shell &s : G.shell)
        if (s.on && s.t > 0) { float r = s.missile ? 0.55f : 0.42f; if (closer(move(s.pos), {r, r, r})) h.shell = &s; }
    if (G.boss.on && G.boss.alive) {
        xf r = boss_pose();
        if (closer(r * move(0, -0.6f, 3), {1, 1.4f, 4.6f})) h.boss = true;
        if (closer(r * move(0, 0.7f, 2.4f), {1.4f, 0.7f, 2.6f})) h.boss = true;
        if (closer(r * move(0, -0.1f, -5), {0.5f, 0.7f, 4.2f})) h.boss = true;
        if (closer(r * move(0, -1.1f, 1.3f), {3.9f, 0.45f, 0.7f})) h.boss = true;
        if (closer(r * move(0, -1.2f, 6.4f), {0.8f, 0.7f, 1.5f})) h.boss = h.head = true;
    }
    for (int i = 0; i < g_barrel_count; i++) if (g_barrels[i].live && closer(move(g_barrels[i].p), {0.34f, 0.5f, 0.34f})) h.barrel = i;
    for (int i = 0; i < g_pickup_count; i++) if (g_pickups[i].live && closer(move(g_pickups[i].p), {0.5f, 0.34f, 0.5f})) h.pickup = i;
    if (G.kit.on && closer(move(G.kit.p), {0.5f, 0.45f, 0.5f})) h.kit = true;
    return h;
}

static bool trace(Player &p, float sx, float sy) {
    v3 from = G.eye, dir = G.cam.ray(sx, sy), normal = {0, 1, 0}, muzzle = p.gun_out ? p.gun(gun_muzzle(p.weapon)) : from + dir;
    float wall = stage_trace(from, dir, NEAR, 400, &normal);
    Hit h = cast(from, dir);
    // Slight forgiveness: hands are less steady than a mouse.
    const float nudge[4][2] = {{0.0055f, 0}, {-0.0055f, 0}, {0, 0.01f}, {0, -0.01f}};
    for (int i = 0; i < 4 && h.t > wall; i++) {
        v3 d = G.cam.ray(sx + nudge[i][0], sy + nudge[i][1]);
        Hit g = cast(from, d);
        if (g.t < stage_trace(from, d, NEAR, 400)) { h = g; dir = d; wall = 1e9f; }
    }
    if (h.t >= wall || h.t > 1e8f) {
        if (wall < 399) {
            v3 at = from + dir * wall, off = dir - normal * (2 * dot(dir, normal));
            tracer(muzzle, at, {9, 6, 2.6f}, 0.05f, 0.010f, 0.3f);
            decal(at, normal, 0.055f);
            sparks(at + normal * 0.02f, 9, {24, 13, 5}, 3.4f, 0.6f, off * 0.9f);
            puff(at + normal * 0.05f, SPR_FLASH, {16, 10, 4}, 0.08f, 0.28f, 0.05f);
            puff(at + normal * 0.08f, SPR_SMOKE, DUST, 0.10f, 0.75f, 0.8f, 0.5f, 0.3f, 0, normal * 1.3f);
            shine(at + normal * 0.2f, {7, 4.4f, 2}, 3, 0.05f);
            snd_ricochet(at);
        }
        return false;
    }
    v3 at = from + dir * h.t;
    tracer(muzzle, at, {9, 6, 2.6f}, 0.05f, 0.010f, 0.3f);
    if (h.enemy) {
        Enemy &e = *h.enemy;
        // Armour and dust, not blood.
        sparks(at, 8, {20, 9, 3}, 3.2f, 0.8f, dir * -0.8f);
        puff(at, SPR_SMOKE, DUST * 0.7f, 0.08f, 0.6f, 0.5f, 0.55f, 0.2f, 0, dir * -1.2f);
        snd_thud(at, h.head);
        hurt_enemy(e, h.legs && KINDS[e.type].hp > 1 ? 0.75f : 1, h.head, dir * (p.weapon == 2 ? 4.6f : 3.0f) + v3{0, 0.5f, 0}, h.bone);
        if (!e.alive()) killed(p, e, h.head);
        else { e.last_hit = &p - G.p; e.last_hit_at = G.now; }
    } else if (h.boss) {
        Boss &b = G.boss;
        sparks(at, 14, {26, 17, 7}, 6, 1, dir * -0.7f);
        puff(at, SPR_FLASH, {22, 14, 6}, 0.2f, 0.7f, 0.06f);
        shine(at - dir * 0.3f, {16, 10, 4}, 5, 0.06f);
        snd_ricochet(at);
        if (b.state != Boss::ARRIVE) {
            b.hp -= h.head ? 1.5f : 1;
            b.flash = 1;
            score(p, h.head ? 60 : 30, at, "", false);
            const float calls[3] = {0.7f, 0.4f, 0.2f};
            if (b.calls < 3 && b.hp / b.max < calls[b.calls]) { b.calls++; reinforce(); }
            if (b.hp <= 0) {
                b.hp = 0;
                b.alive = false;
                b.state = Boss::CRASH;
                b.t = 0;
                b.shots = 0;
                unmark(BOSS_ID);
                score(p, 5000, at, "GUNSHIP");
                for (Enemy &e : G.e) if (e.alive()) hurt_enemy(e, 99, false, {rnd(-2, 2), 2, rnd(-2, 2)});
            }
        }
    } else if (h.shell) {
        h.shell->on = false;
        boom(h.shell->pos, 0.6f);
        score(p, 200, h.shell->pos, "INTERCEPT");
    } else if (h.barrel >= 0) detonate(h.barrel, p);
    else if (h.kit) {
        G.kit.on = false;
        int back = 0;
        for (Player &mate : G.p) {
            if (!mate.joined || !mate.down) continue;
            fresh(mate, 2);
            mate.safe = 2;
            pulse(mate, 0.4f, 0.9f, 0.4f);
            back++;
        }
        snd_pickup();
        sparks(at, 30, {3, 16, 7}, 5);
        p.assists++;
        score(p, 500, at, "REVIVE");
        toast(back > 1 ? "EVERYONE BACK IN THE FIGHT" : "PARTNER BACK IN THE FIGHT");
    } else if (h.pickup >= 0) {
        Pickup &k = g_pickups[h.pickup];
        k.live = false;
        sparks(at, 30, {3, 16, 7}, 5);
        snd_pickup();
        if (p.weapon == 0) { p.spare = 0; p.spare_ammo = max(1, p.ammo); }
        equip(p, k.kind);
        p.reload = 0.5f;
        pulse(p, 0.3f, 0.8f, 0.2f);
        char s[40];
        if (coop()) snprintf(s, sizeof s, "P%d: %s", (int)(&p - G.p) + 1, WEAPONS[k.kind].name);
        else snprintf(s, sizeof s, "%s ACQUIRED", WEAPONS[k.kind].name);
        toast(s);
    }
    return true;
}

static void shoot(Player &p, float sx, float sy) {
    int me = &p - G.p;
    if (p.cooldown > 0) return;
    if (p.ammo <= 0) {
        if (G.now - p.dry < 0.25f) return;
        p.dry = G.now;
        snd_dry(me);
        pulse(p, 0, 0.3f, 0.03f);
        return;
    }
    const Weapon &w = WEAPONS[p.weapon];
    p.cooldown = w.interval;
    p.ammo--;
    p.shots++;
    p.kick = 1;
    snd_shot(p.weapon, me, sx * 2 - 1);
    p.recoil_v += p.weapon == 2 ? 26 : p.weapon ? 9 : 14;
    if (p.gun_out) {
        v3 m = p.gun(gun_muzzle(p.weapon)), out_ = unit(p.gun.x) * (p.gun_left ? 1.f : -1.f);
        puff(m, SPR_FLASH, {30, 18, 7}, 0.10f, p.weapon == 2 ? 0.42f : 0.26f, 0.045f);
        puff(m, SPR_SMOKE, DUST, 0.05f, 0.45f, 0.6f, 0.22f, 0.35f, 0, unit(p.gun.z) * 1.4f);
        shine(m + unit(p.gun.z) * 0.3f, {26, 16, 7}, 9, 0.06f);
        static const int ball = mesh("sphere"); // stretched, it passes for a cartridge case
        v3 size = p.weapon == 2 ? v3{0.009f, 0.009f, 0.026f} : p.weapon ? v3{0.005f, 0.005f, 0.018f} : v3{0.0045f, 0.0045f, 0.010f};
        xf c = p.gun;
        c.p = p.gun({0, 0.05f, 0});
        chunk(ball, c * scale(size.x, size.y, size.z), out_ * rnd(1.6f, 2.4f) + v3{0, rnd(1.2f, 2), 0}, rnd_dir() * 30, 5, 0.01f, {0.62f, 0.38f, 0.10f});
    }
    pulse(p, w.kick[0], w.kick[1], w.kick[2]);
    flash(p, {1, 0.8f, 0.45f}, 0.08f);
    G.shake = max(G.shake, w.kick[0] * 0.012f);
    int was = p.weapon;
    bool hit = false;
    for (int i = 0; i < w.pellets; i++) {
        float a = rnd(0, 2 * PI), s = w.spread * sqrtf(rnd());
        hit |= trace(p, sx + cosf(a) * s, sy + sinf(a) * s * OUT_W / OUT_H);
    }
    if (hit) { p.hits++; p.best_combo = max(p.best_combo, ++p.combo); }
    else p.combo = 0;
    if (p.ammo <= 0 && was && p.weapon == was) { equip(p, 0); p.spare_ammo = 0; p.reload = 0.35f; snd_switch(me); toast("BACK TO SIDEARM"); }
}

// ================================================================ input

static bool gun_down(const Player &p, const PadState &s) {
    float t = p.gun_left ? s.l2 : s.r2;
    float at = playing() && G.screen == NONE && G.cal_player < 0 ? WEAPONS[p.weapon].break_at : 0.45f;
    return t > (p.trigger ? at - 0.12f : at);
}

static void begin_calibration(int i) {
    G.cal_player = i;
    G.cal_shot = 0;
    G.cal_error = nullptr;
    G.cal_quiet = 0.25f;
    G.cal_time = 0;
    G.p[i].aim.relearn();
    G.p[i].trigger = true; // must release first
    G.p[i].pedal_latch = false;
}
/** The gyro's zero has been measured, or this hand is too shaky to wait for. */
static bool cal_ready() { return G.cal_shot || G.cal_time > 6 || G.p[G.cal_player].aim.steadiness() >= 1; }
static void end_calibration(bool stick) {
    Player &p = G.p[G.cal_player];
    bool dropped_in = !p.joined && playing();
    p.joined = true;
    p.stick = stick;
    if (stick) p.x = p.y = 0.5f;
    if (dropped_in) { wipe_score(p); fresh(p, LIVES); }
    G.cal_player = -1;
    snd_pickup();
    if (!playing() && G.screen == NONE) go(TITLE);
}

static void read_input(int i, const PadState &s) {
    Player &p = G.p[i];
    static const float speeds[3] = {0.8f, 1, 1.25f};
    p.aim.sensitivity = speeds[G.speed];
    for (int k = 0; k < s.count; k++) p.aim.update(s.samples[k].gyro, s.samples[k].accel, s.samples[k].dt);
    if (p.stick) {
        float mag = sqrtf(s.sx * s.sx + s.sy * s.sy);
        if (mag > 0.14f) {
            float v = (0.25f + mag * 0.75f) * mag * G.dt * 0.85f / mag;
            p.x = clamp(p.x + s.sx * v, 0.f, 1.f);
            p.y = clamp(p.y + s.sy * v * OUT_W / OUT_H, 0.f, 1.f);
        }
    } else { p.x = p.aim.x; p.y = p.aim.y; }

    if (!p.joined || G.cal_player == i) { // either trigger will do, and decides the gun hand
        bool l = s.l2 > (p.trigger ? 0.3f : 0.45f), r = s.r2 > (p.trigger ? 0.3f : 0.45f);
        p.fire_edge = (l || r) && !p.trigger;
        if (p.fire_edge && G.cal_shot == 0) p.gun_left = l && s.l2 > s.r2;
        p.trigger = l || r;
    } else {
        bool now = gun_down(p, s);
        p.fire_edge = now && !p.trigger;
        p.trigger = now;
    }
    u32 pressed = s.buttons & ~p.last_buttons;
    p.last_buttons = s.buttons;
    p.cross_edge = pressed & BTN_CROSS;
    p.options_edge = pressed & BTN_OPTIONS;
    p.triangle_edge = pressed & BTN_TRIANGLE;
    p.square_edge = pressed & BTN_SQUARE;
    bool pedal = (p.gun_left ? s.r2 : s.l2) > 0.3f || (s.buttons & (BTN_L1 | BTN_R1 | BTN_CROSS));
    if (G.pedal && pedal && !p.pedal_now) p.pedal_latch = !p.pedal_latch;
    p.pedal_now = pedal;
    if (!s.fingers) p.swipe = -1;
    else if (p.swipe < 0) p.swipe = s.tx;
    bool swiped = p.swipe >= 0 && p.swipe < 2 && fabsf(s.tx - p.swipe) > 0.3f;
    if (swiped) p.swipe = 3; // until the finger lifts
    if ((swiped || (pressed & BTN_CIRCLE)) && G.phase == FIGHT && G.screen == NONE && !p.down) swap_weapon(p);
    p.cooldown -= G.dt;
    p.safe -= G.dt;
    p.threat -= G.dt;
    p.kick = max(0.f, p.kick - G.dt * 8);
    p.hurt = max(0.f, p.hurt - G.dt * 1.6f);
    p.nudge = max(0.f, p.nudge - G.dt * 4);
    // Point at the middle and press Square: that's the middle now, for the aim and for your head.
    // Triangle and a click of the touchpad do the same.
    if ((p.square_edge || p.triangle_edge || (pressed & BTN_TOUCHPAD)) && p.joined && G.cal_player != i) {
        if (!p.stick) p.aim.recentre();
        p.x = p.y = 0.5f;
        if (tracked(i)) track_recentre(seat(i));
        pulse(p, 0, 0.3f, 0.05f);
    }
}

// ================================================================ frame: fight

static void run_fight() {
    G.seconds += G.dt;
    bool boss_dying = G.boss.on && !G.boss.alive;
    if (!boss_dying) {
        G.clock -= G.dt;
        int s = (int)ceilf(G.clock);
        if (s != G.second && s <= 10 && s > 0) { snd_tick(s <= 3); all_pulse(0, 0.25f, 0.04f); }
        G.second = s;
        if (G.clock <= 0) { G.clock = 0; game_over("TIME UP"); return; }
    }
    for (int i = 0; i < PLAYERS; i++) {
        Player &p = G.p[i];
        if (!p.joined || p.down) continue;
        bool want = G.pedal ? p.pedal_latch : p.pedal_now, was_hidden = p.out < 0.25f;
        if (G.body && tracked(i)) {
            float d = body_of(i).duck;
            p.ducked = d > (p.ducked ? 0.4f : 0.6f);
            if (G.body == 2) want = !p.ducked && !p.pedal_now; // on your feet: standing up is stepping out
            else want = want && !p.ducked;
        }
        p.out = clamp(p.out + (want ? 1 : -1) * G.dt / 0.17f, 0.f, 1.f);
        bool hidden = p.out < 0.25f;
        if (was_hidden && !hidden) pulse(p, 0.16f, 0, 0.06f);
        if (hidden && p.weapon == 0 && p.ammo < WEAPONS[0].mag) {
            p.ammo = WEAPONS[0].mag;
            p.reload = 0.6f;
            snd_reload(i, 0);
            pulse(p, 0, 0.5f, 0.05f);
            pulse(p, 0.45f, 0.3f, 0.07f, 0.13f);
        }
        // Flick the muzzle up, off the top of the screen, to reload without hiding.
        if (!p.stick && p.y < -0.3f && p.lift >= 0 && p.weapon == 0 && p.ammo < WEAPONS[0].mag) {
            p.lift = -1;
            p.ammo = WEAPONS[0].mag;
            p.cooldown = p.reload = 0.6f;
            snd_reload(i, 0);
            pulse(p, 0.45f, 0.4f, 0.08f, 0.1f);
        }
        if (p.y > -0.05f) p.lift = 0;
        if (p.out < 0.55f) { if (p.fire_edge) p.nudge = 1; continue; }
        float sx = p.x, sy = p.y;
        if (p.fire_edge) { if (!p.stick) p.aim.steady(sx, sy); shoot(p, sx, sy); }
        else if (p.trigger && WEAPONS[p.weapon].automatic) shoot(p, sx, sy);
    }
    for (int i = 0; i < G.in_n;) {
        Incoming &b = G.in[i];
        b.t -= G.dt;
        if (b.t > 0) { i++; continue; }
        bool alive = b.id == BOSS_ID ? G.boss.alive : false;
        for (Enemy &e : G.e) alive |= e.id == b.id && e.alive();
        if (b.id != BOSS_ID) unmark(b.id);
        int target = b.target;
        G.in[i] = G.in[--G.in_n];
        if (alive && exposed(G.p[target])) {
            if (tracked(target) && fabsf(body_of(target).slide) > 0.6f) { // stepped aside in time
                G.p[target].score += 150;
                toast("DODGED  +150");
                pulse(G.p[target], 0, 0.6f, 0.08f);
            } else hurt_player(target);
        }
        if (G.phase != FIGHT) return;
    }
    for (auto &f : G.fuse) if (f.t > 0 && (f.t -= G.dt) <= 0) detonate(f.barrel, G.p[f.player]);
    bool hurt = false;
    for (Player &p : G.p) hurt |= p.joined && p.down;
    if (G.kit.wait > 0 && (G.kit.wait -= G.dt) <= 0 && hurt) {
        G.kit.on = true;
        G.kit.p = place(stop(), rnd(-2.5f, 2.5f), 7, 2.0f);
        toast("SHOOT THE MEDKIT TO REVIVE");
    }

    int left = 0;
    for (Enemy &e : G.e) left += e.alive();
    if (stop().boss) { if (!G.boss.on) cleared(); }
    else if (G.wave < 2) { if (left <= (G.wave == 0 ? 0 : 1)) next_wave(); }
    else if (!left) cleared();
}

static void update_shells() {
    for (Shell &s : G.shell) {
        if (!s.on) continue;
        float before = s.t;
        s.t += G.dt;
        if (s.t < 0) continue;
        if (before <= 0 && s.missile) snd_explosion(s.from, 0.3f);
        float k = s.t / s.time;
        v3 old = s.pos;
        s.pos = mix(s.from, eye_stand(), k) + v3{0, sinf(k * PI) * s.arc, 0};
        if (len(s.pos - old) > 1e-4f) s.dir = s.pos - old;
        s.puff -= G.dt;
        if (s.missile && s.puff < 0) { s.puff = 0.04f; puff(s.pos, SPR_SMOKE, {0.5f, 0.48f, 0.46f}, 0.25f, 1.1f, 1.1f, 0.5f); }
        if (k < 1) continue;
        s.on = false;
        boom(G.eye + G.cam.ray(0.5f, 0.5f) * 2.5f, 0.6f);
        for (int i = 0; i < PLAYERS; i++) if (exposed(G.p[i])) hurt_player(i);
    }
}

static v3 path_at(float u) { // Catmull-Rom, with tangents scaled for uneven segments
    float want = u * G.path_len;
    for (int i = 0; i + 1 < G.path_n; i++) {
        v3 b = G.path[i], c = G.path[i + 1];
        float l = len(c - b);
        if (want > l && i + 2 < G.path_n) { want -= l; continue; }
        float t = l > 0 ? clamp(want / l, 0.f, 1.f) : 1;
        v3 a = i ? G.path[i - 1] : b - (c - b), d = i + 2 < G.path_n ? G.path[i + 2] : c + (c - b);
        v3 m0 = (c - a) * (l / (len(b - a) + l)), m1 = (d - b) * (l / (l + len(d - c)));
        float t2 = t * t, t3 = t2 * t;
        return b * (2 * t3 - 3 * t2 + 1) + m0 * (t3 - 2 * t2 + t) + c * (3 * t2 - 2 * t3) + m1 * (t3 - t2);
    }
    return G.path[G.path_n - 1];
}

/**
 * Head tracking: the TV is a window, and the picture is drawn for where the eyes are.
 * At full strength it matches a 55-inch TV; several players share the middle of their heads.
 */
static void lean() {
    v3 want = {0, 0, 0};
    float n = 0;
    for (int i = 0; i < PLAYERS; i++) if (tracked(i) && (G.p[i].joined || !joined())) { want += body_of(i).head; n++; if (!joined()) break; }
    static const float strength[3] = {0, 1.7f, 3.5f};
    float k = n ? strength[G.head] / n * (n > 1 ? 0.6f : 1) : 0;
    bool hiding = G.phase == FIGHT;
    if (hiding) { float out = 0; for (Player &p : G.p) if (p.joined) out = max(out, p.out); k *= lerp(0.35f, 1, out); }
    want = want * k;
    // Ducking moves the whole camera already; here it only tilts the view a little.
    want = {clamp(want.x, -1.2f, 1.2f), clamp(want.y, G.body ? -0.25f : -0.7f, 0.6f), clamp(want.z, -1.1f, 1.1f)};
    G.lean = mix(G.lean, want, 1 - expf(-26 * G.dt));
}

static void move_camera() {
    Camera &c = G.cam;
    float dt = G.dt;
    G.shake *= expf(-9 * dt);
    if (G.phase == ATTRACT || G.phase == WON) {
        const Stop &s = g_stops[G.phase == WON ? 4 : 0];
        float t = G.now;
        c.pos = place(s, -3.2f + sinf(t * 0.12f) * 1.4f, -4.5f, 1.9f + sinf(t * 0.2f) * 0.2f);
        c.yaw = s.yaw - 0.1f + sinf(t * 0.1f) * 0.06f;
        c.pitch = 0.05f;
        c.roll = 0;
        return;
    }
    if (G.phase == MOVING) {
        float jog = 0; // running on the spot covers ground faster
        for (int i = 0; i < PLAYERS; i++) if (G.p[i].joined && G.body && tracked(i)) jog = max(jog, body_of(i).jog);
        G.phase_time += dt * jog * 0.7f;
        float k = min(1.f, G.phase_time / G.path_time), u = smooth(k), moving = sinf(k * PI), beat = G.phase_time * 8.5f;
        c.pos = path_at(u);
        v3 ahead = path_at(min(1.f, u + 0.03f)) - path_at(max(0.f, u - 0.01f));
        float course = atan2f(-ahead.x, -ahead.z), settle = smooth(clamp((k - 0.62f) / 0.3f, 0.f, 1.f));
        c.yaw = turn(c.yaw, turn(course, G.path_yaw, settle), min(1.f, dt * 7 * smooth(min(1.f, k * 4)) + (k > 0.97f ? 0.3f : 0)));
        c.pitch += -c.pitch * min(1.f, dt * 5);
        c.pos.y += fabsf(sinf(beat)) * 0.07f * moving;
        c.roll = sinf(beat) * 0.007f * moving;
        int step = (int)(beat / PI);
        if (step != G.step && moving > 0.3f) { G.step = step; snd_step(c.pos - v3{0, 1.2f, 0}, 0.3f); all_pulse(step % 2 ? 0.1f : 0.16f, step % 2 ? 0.1f : 0, 0.06f); }
        return;
    }
    // The camera stays up while anyone is out; it only ducks when everyone hides.
    float out = 0, ax = 0, ay = 0, n = 0;
    for (Player &p : G.p) {
        if (!p.joined || p.down) continue;
        out = max(out, p.out);
        if (p.out > 0.5f) { ax += clamp(p.x, 0.f, 1.f); ay += clamp(p.y, 0.f, 1.f); n++; }
    }
    static float lx = 0.5f, ly = 0.5f;
    lx = ease(lx, n ? ax / n : 0.5f, 8, dt);
    ly = ease(ly, n ? ay / n : 0.5f, 8, dt);
    const Stop &s = stop();
    float k = smooth(out), side = (float)s.side;
    c.pos = mix(eye_hide(s), eye_stand(), k);
    c.pitch = 0.02f + (0.5f - ly) * 0.05f * k + rnd(-0.5f, 0.5f) * G.shake;
    c.yaw = s.yaw - (lx - 0.5f) * 0.08f * k + rnd(-0.5f, 0.5f) * G.shake;
    c.roll = -side * (1 - k) * k * 0.35f + rnd(-0.25f, 0.25f) * G.shake;
}

// ================================================================ the players' own guns

/** Muzzle on the crosshair, twisting with the controller, kicking with each shot. */
static void update_gun(Player &p) {
    float dt = G.dt;
    p.recoil_v += (-520 * p.recoil - 34 * p.recoil_v) * dt; // a stiff spring
    p.recoil = clamp(p.recoil + p.recoil_v * dt, -0.2f, 1.f);
    p.reload = max(0.f, p.reload - dt);
    p.roll = p.stick ? 0 : p.roll + wrap(p.aim.roll() - p.roll) * (1 - expf(-30 * dt));
    p.gun_out = G.guns && p.joined && !p.down && playing() && G.screen == NONE && G.cal_player < 0;
    if (!p.gun_out) return;
    int i = slot(p);
    float side = p.gun_left ? -1 : 1, place_ = coop() ? seat_x(i) * (crowd() ? joined() > 3 ? 0.365f : 0.33f : 0.24f) : side * 0.14f;
    float x = clamp(p.x, -0.2f, 1.2f), y = clamp(p.y, -0.6f, 1.2f), hh = G.cam.window * tanf(G.cam.fov / 2), hw = hh * OUT_W / OUT_H;
    float ready = G.phase == FIGHT || G.phase == CLEAR ? p.out : 0.15f, work = sinf(min(1.f, p.reload / 0.5f) * PI);
    // A spot low on the window, brought near along the line to the eye, so it stays put on the TV.
    float sx = 0.5f + place_ + (x - 0.5f) * (crowd() ? 0.08f : 0.12f), sy = 1.03f + (y - 0.5f) * 0.07f + (1 - ready) * 0.10f + work * 0.05f;
    float depth = p.weapon == 0 ? 0.50f : p.weapon == 1 ? 0.47f : 0.44f;
    if (crowd()) depth *= 1.3f; // smaller, to share the screen
    v3 at = v3{(sx * 2 - 1) * hw, (1 - sy * 2) * hh, -G.cam.window} - G.cam.eye;
    at = at * (depth / -at.z);
    xf b = G.cam.basis();
    b.p = G.eye;
    if (G.phase == MOVING) { float beat = G.phase_time * 8.5f; at += {sinf(beat) * 0.008f, fabsf(cosf(beat)) * 0.012f, 0}; }
    v3 from = b(at), aim = G.eye + G.cam.ray(x, y) * 16, dir = unit(aim - from), right = unit(cross(dir, b.y)), up = cross(right, dir);
    float raise = p.recoil * (p.weapon == 2 ? 0.26f : p.weapon ? 0.10f : 0.20f) + (1 - ready) * 0.5f + work * 0.45f;
    dir = unit(dir * cosf(raise) + up * sinf(raise));
    up = cross(right, dir);
    float twist = p.roll - work * 0.5f * side;
    v3 r2 = right * cosf(twist) - up * sinf(twist), u2 = cross(r2, dir);
    p.gun = {-r2, u2, dir, from - dir * (p.recoil * 0.055f)};
}
static void draw_gun(const Player &p) {
    if (!p.gun_out) return;
    xf eye = G.cam.basis();
    eye.p = G.eye;
    Look sleeve;
    static const v3 cloth[PLAYERS] = {{0.13f, 0.08f, 0.05f}, {0.05f, 0.09f, 0.11f}, {0.13f, 0.06f, 0.10f}, {0.07f, 0.10f, 0.04f}};
    sleeve.colour = cloth[slot(p)];
    sleeve.shadow = false;
    arms_draw(p.gun, p.weapon, eye, p.gun_left, sinf(min(1.f, p.reload / 0.5f) * PI), sleeve, 200 + slot(p) * 10);
}

// ================================================================ HUD and menus

enum Action : u8 { A_NONE, A_START, A_SETTINGS, A_BACK, A_RESUME, A_TITLE, A_CONTINUE, A_EXIT, A_CAL, A_LEVEL, A_TRIGGER, A_RUMBLE, A_SPEED, A_PEDAL, A_MUSIC, A_PHONE, A_HEAD, A_BODY, A_GUNS, A_REARS, A_SPEAKER, A_CENTRE, A_PHONE_BACK };
static const struct { u8 channel; const char *name; } SPEAKERS[7] = {
    {CH_L, "Front left"}, {CH_C, "Centre"}, {CH_R, "Front right"}, {CH_SR, "Side right"}, {CH_BR, "Back right"}, {CH_BL, "Back left"}, {CH_SL, "Side left"}};
struct Item { Action action; const char *label, *value; bool main; };

/** Carries on without anyone whose controller is off. They can pull the trigger to rejoin. */
static void resume() {
    bool standing = false;
    for (int i = 0; i < PLAYERS; i++) {
        if (!G.pads[i].connected) G.p[i].joined = false;
        standing |= G.p[i].joined && !G.p[i].down;
    }
    for (Player &p : G.p) if (p.joined && !standing) { fresh(p, 2); p.safe = 2; }
}
static void act(Action a, Player &by) {
    snd_tick(true);
    switch (a) {
    case A_START: start_mission(); break;
    case A_SETTINGS: G.back = G.screen; go(SETTINGS); break;
    case A_BACK: go(G.back); break;
    case A_RESUME: resume(); go(NONE); audio_mood(G.phase == FIGHT ? (stop().boss ? MOOD_BOSS : MOOD_FIGHT) : MOOD_MOVE); break;
    case A_TITLE: to_title(); break;
    case A_CONTINUE: continue_mission(); break;
    case A_EXIT: G.exit = true; break;
    case A_CAL: begin_calibration(slot(by)); break; // whoever shot the button
    case A_LEVEL: G.difficulty = (G.difficulty + 1) % 3; save(); break;
    case A_TRIGGER: G.trigger = (G.trigger + 2) % 3; save(); break;
    case A_RUMBLE: G.rumble = (G.rumble + 2) % 3; save(); pulse(by, 1, 1, 0.3f); break;
    case A_SPEED: G.speed = (G.speed + 1) % 3; save(); break;
    case A_PEDAL: G.pedal = !G.pedal; save(); break;
    case A_MUSIC: G.music = !G.music; audio_music(G.music); save(); break;
    case A_PHONE: G.back2 = G.screen; go(PHONE); break;
    case A_PHONE_BACK: go(G.back2); break;
    case A_HEAD: G.head = (G.head + 1) % 3; save(); break;
    case A_BODY: G.body = (G.body + 1) % 3; save(); break;
    case A_GUNS: G.guns = !G.guns; save(); break;
    case A_REARS: G.rears = !G.rears; audio_swap_rears(G.rears); save(); break;
    case A_SPEAKER: G.speaker = (G.speaker + 1) % 7; snd_speaker(SPEAKERS[G.speaker].channel); break;
    case A_CENTRE: track_recentre(); toast("CENTRED"); break;
    default: break;
    }
}

static void menu(const Item *items, int n, float x, float y, float w, int columns = 1) {
    constexpr float H = 72, GAP = 12;
    bool ready = G.over_wait <= 0 || (G.screen != GAMEOVER && G.screen != RESULTS);
    Action chosen = A_NONE;
    Player *by = nullptr;
    for (int i = 0; i < n; i++) {
        float bx = x + (i % columns) * (w + 34), by_ = y + (i / columns) * (H + GAP);
        bool aimed = false;
        for (Player &p : G.p) {
            if (!p.joined) continue;
            float px = p.x * OUT_W, py = p.y * OUT_H;
            if (px < bx || px > bx + w + 24 || py < by_ - GAP / 2 || py > by_ + H + GAP / 2) continue;
            aimed = true;
            if (ready && G.cal_player < 0 && (p.fire_edge || p.cross_edge)) { chosen = items[i].action; by = &p; }
        }
        ui_rect(bx, by_, w, H, aimed ? AMBER : items[i].main ? 0xffff5a1f : 0xe03e3046, 0.32f);
        u32 c = aimed ? INK : CREAM;
        ui_text(FONT_M, bx + 46, by_ + 55, items[i].label, c, LEFT, !aimed);
        if (items[i].value) ui_text(FONT_M, bx + w - 16, by_ + 55, items[i].value, aimed ? INK : items[i].main ? CREAM : AMBER, RIGHT, !aimed);
    }
    for (Player &p : G.p) if (p.joined && p.fire_edge && G.cal_player < 0) { snd_shot(0, slot(p), p.x * 2 - 1); pulse(p, 0.4f, 0.7f, 0.09f); p.kick = 1; }
    if (chosen) act(chosen, *by);
}

static void draw_title() {
    ui_shade(0xf01a1020, 1250);
    ui_text(FONT_XL, 106, 236, "COVER", 0xffff5a1f, LEFT, false);
    ui_text(FONT_XL, 98, 228, "COVER", CREAM, LEFT, false);
    ui_text(FONT_XL, 106, 386, "LINE", 0xffff5a1f, LEFT, false);
    ui_text(FONT_XL, 98, 378, "LINE", CREAM, LEFT, false);
    Item it[7];
    int n = 0;
    it[n++] = {A_START, coop() ? "Start co-op mission" : "Start solo mission", nullptr, true};
    it[n++] = {A_PHONE, "Phone camera", track_linked() ? "On" : "3D view", false};
    it[n++] = {A_SETTINGS, "Settings", nullptr, false};
    it[n++] = {A_CAL, coop() ? "Calibrate my aim" : "Calibrate aim", nullptr, false};
    it[n++] = {A_EXIT, "Quit", nullptr, false};
    if (joined()) menu(it, n, 98, 420, 620);
    else ui_text(FONT_L, 98, 540, "Pull R2 to join", (int)(G.now * 2) % 2 ? AMBER : CREAM);
    for (int i = 0; i < PLAYERS; i++) {
        char s[96];
        float x = 98 + i * 445;
        const Player &p = G.p[i];
        if (p.joined) snprintf(s, sizeof s, "P%d ready%s", i + 1, p.stick ? " (stick)" : "");
        else if (G.pads[i].connected) snprintf(s, sizeof s, "P%d: pull R2 to join", i + 1);
        else snprintf(s, sizeof s, i ? "P%d: sign in another user" : "P%d: turn on a controller", i + 1);
        ui_disc(x + 12, 992, 11, p.joined ? PCOLOUR[i] : fade(PCOLOUR[i], 0.35f));
        ui_text(FONT_S, x + 36, 1004, s, CREAM);
    }
    if (G.best) { char s[40]; snprintf(s, sizeof s, "Best score %d", G.best); ui_text(FONT_S, 1860, 110, s, AMBER, RIGHT); }
}

static void draw_settings() {
    ui_shade(0xf41a1020, 2300);
    ui_text(FONT_L, 98, 170, "Settings", CREAM);
    static const char *force[3] = {"Off", "Light", "Full"}, *speeds[3] = {"Slow", "As calibrated", "Fast"}, *names[3] = {"Easy", "Normal", "Hard"};
    static const char *heads[3] = {"Off", "Gentle", "Like a window"}, *bodies[3] = {"Off", "Duck only", "Stand and duck"};
    const Item it[12] = {{A_LEVEL, "Difficulty", names[G.difficulty], false}, {A_PEDAL, "Step out", G.pedal ? "Toggle" : "Hold", false},
                         {A_TRIGGER, "Trigger force", force[G.trigger], false}, {A_RUMBLE, "Vibration", force[G.rumble], false},
                         {A_SPEED, "Aim speed", speeds[G.speed], false}, {A_GUNS, "Gun in view", G.guns ? "On" : "Off", false},
                         {A_HEAD, "Head tracking", heads[G.head], false}, {A_BODY, "Body control", bodies[G.body], false},
                         {A_MUSIC, "Music", G.music ? "On" : "Off", false}, {A_SPEAKER, "Speaker test", SPEAKERS[G.speaker].name, false},
                         {A_REARS, "Rear speakers", G.rears ? "Swapped" : "Normal", false}, {A_PHONE, "Phone camera", track_linked() ? "On" : "Set up", false}};
    menu(it, 12, 98, 240, 800, 2);
    const Item back = {A_BACK, "Back", nullptr, true};
    if (G.screen == SETTINGS) menu(&back, 1, 98, 780, 360);
    ui_text(FONT_S, 98, 930, "Speaker test plays a shot from the speaker shown. If back and side are the wrong way round, swap the rear speakers.", fade(CREAM, 0.8f));
}

/** How to connect, and once connected, who the phone sees. */
static void draw_phone() {
    ui_shade(0xf61a1020, 2600);
    ui_text(FONT_L, 98, 170, "Phone camera", CREAM);
    const char *url = track_url();
    int n = 0;
    const u8 *qr = track_qr(n);
    float x = 1190, y = 250;
    if (track_linked()) {
        // The players from above: where they stand and how they lean.
        ui_rect(x, y, 600, 520, 0xc0100a16);
        ui_text(FONT_S, x + 300, y + 44, "TV", fade(CREAM, 0.6f), CENTRE);
        ui_rect(x + 150, y + 56, 300, 6, CREAM);
        for (int i = 0; i < PLAYERS; i++) {
            int count = max(1, joined());
            if (joined() ? !G.p[i].joined : i) continue;
            const Body &b = body_of(i);
            float mid = x + 600 * (seat(i) + 0.5f) / count;
            if (!b.seen) { char t[8]; snprintf(t, sizeof t, "P%d", i + 1); ui_text(FONT_M, mid, y + 280, t, fade(PCOLOUR[i], 0.8f), CENTRE); ui_text(FONT_S, mid, y + 324, "not seen", fade(CREAM, 0.7f), CENTRE); continue; }
            float bx = mid + clamp(b.head.x, -0.7f, 0.7f) * 380 / count, by = y + 290 + clamp(b.head.z, -0.6f, 0.6f) * 300, r = lerp(46, 26, b.duck);
            ui_disc(bx, by, r, PCOLOUR[i]);
            char t[24];
            snprintf(t, sizeof t, "P%d", i + 1);
            ui_text(FONT_S, bx, by + r + 40, t, CREAM, CENTRE);
            if (b.duck > 0.5f || b.jog > 0.3f) ui_text(FONT_S, bx, by + r + 76, b.duck > 0.5f ? "ducking" : "running", AMBER, CENTRE);
        }
        ui_text(FONT_M, 98, 280, "Connected.", MINT);
        ui_text(FONT_S, 98, 340, "Move your head: the picture is a window you can look through.", CREAM);
        ui_text(FONT_S, 98, 392, "Stand up to fight. Duck to hide and reload.", CREAM);
        ui_text(FONT_S, 98, 444, "Step aside to dodge a red shot. Run on the spot to move faster.", CREAM);
        ui_text(FONT_S, 98, 496, coop() ? "Stand side by side: player 1 on the left, then in order." : "Stand where you'll play, then centre. SQUARE centres too.", CREAM);
    } else {
        static const char *steps[5] = {"Put your phone on the same Wi-Fi as this PS5.", "Scan the code with the phone's camera.",
                                       "The browser warns that the page is not trusted: it comes from this PS5,",
                                       "so choose Advanced, then Proceed (Show Details, then visit, on iPhone).", "Allow the camera, and stand the phone below the TV, facing you."};
        for (int i = 0; i < 5; i++) ui_text(FONT_S, 98, 270 + i * 50.f, steps[i], CREAM);
        ui_text(FONT_S, 98, 550, "The video never leaves the phone. It sends the game positions only.", fade(CREAM, 0.7f));
        if (url) ui_text(FONT_M, 98, 640, url, AMBER);
        else ui_text(FONT_M, 98, 640, "Waiting for the network...", AMBER);
        if (qr) {
            float cell = 520.f / (n + 8);
            ui_rect(x, y, 520, 520, 0xffffffff);
            for (int j = 0; j < n; j++) for (int i = 0; i < n;) { // one bar per run of dark cells
                int k = i;
                while (k < n && qr[j * n + k]) k++;
                if (k > i) ui_rect(x + (i + 4) * cell, y + (j + 4) * cell, (k - i) * cell + 0.6f, cell + 0.6f, 0xff000000);
                i = k + 1;
            }
        }
    }
    const Item it[2] = {{A_PHONE_BACK, "Back", nullptr, true}, {A_CENTRE, "Centre", nullptr, false}};
    menu(it, track_linked() ? 2 : 1, 98, 720, 420, 2);
}

static void draw_results() {
    ui_shade(0xf41a1020, 2300);
    ui_text(FONT_L, 98, 190, "Pier 9 secured", CREAM);
    static const char *rows[7] = {"Score", "Accuracy", "Headshots", "Longest combo", "Assists", "Lives left", "Grade"};
    const int n = 7;
    for (int r = 0; r < n; r++) ui_text(FONT_M, 98, 330 + r * 66, rows[r], CREAM);
    for (int i = 0, col = 0; i < PLAYERS; i++) {
        const Player &p = G.p[i];
        if (!p.joined) continue;
        float x = 760 + col++ * 330.f, acc = p.shots ? (float)p.hits / p.shots : 0;
        int rank = (acc > 0.75f ? 2 : acc > 0.5f ? 1 : 0) + (p.lives >= 4 ? 2 : p.lives >= 2 ? 1 : 0) + (G.continues ? -1 : 1);
        char s[7][20];
        snprintf(s[0], 20, "%d", p.score);
        snprintf(s[1], 20, "%d%%", (int)(acc * 100 + 0.5f));
        snprintf(s[2], 20, "%d", p.heads);
        snprintf(s[3], 20, "%d", p.best_combo);
        snprintf(s[4], 20, "%d", p.assists);
        snprintf(s[5], 20, "%d", p.lives);
        snprintf(s[6], 20, "%s", rank >= 5 ? "S" : rank >= 4 ? "A" : rank >= 2 ? "B" : "C");
        char name[4] = {'P', (char)('1' + i), 0, 0};
        ui_text(FONT_M, x, 262, name, PCOLOUR[i], RIGHT);
        for (int r = 0; r < n; r++) ui_text(FONT_M, x, 330 + r * 66, s[r], r == 6 ? AMBER : PCOLOUR[i], RIGHT);
    }
    const Item it[2] = {{A_START, "Play again", nullptr, true}, {A_TITLE, "Title", nullptr, false}};
    menu(it, 2, 98, 810, 420, 2);
}

static void draw_pause() {
    ui_shade(0xf01a1020, 1700);
    ui_text(FONT_L, 98, 250, "Paused", CREAM);
    Item it[7];
    int n = 0;
    it[n++] = {A_RESUME, "Resume", nullptr, true};
    it[n++] = {A_CAL, coop() ? "Calibrate my aim" : "Calibrate aim", nullptr, false};
    it[n++] = {A_PHONE, "Phone camera", track_linked() ? "On" : "Off", false};
    it[n++] = {A_SETTINGS, "Settings", nullptr, false};
    it[n++] = {A_TITLE, "Quit to title", nullptr, false};
    char off[80] = "";
    for (int i = 0, k = 0; i < PLAYERS; i++) if (G.p[i].joined && !G.pads[i].connected) k += snprintf(off + k, sizeof off - k, k ? ", P%d" : "Controller off: P%d", i + 1);
    if (*off) { strcat(off, ". Resume to go on without them."); ui_text(FONT_S, 98, 304, off, AMBER); }
    menu(it, n, 98, 340, 620);
    ui_text(FONT_S, 98, 1004, "Aim off to one side? Point at the middle of the screen and press SQUARE.", CREAM);
}

static void draw_gameover() {
    ui_shade(0xf01a1020, 1700);
    ui_text(FONT_L, 98, 270, G.over_reason, CREAM);
    char s[12];
    snprintf(s, sizeof s, "%d", max(0, (int)ceilf(G.countdown) - 1));
    ui_text(FONT_XL, 98, 470, s, AMBER);
    const Item it[2] = {{A_CONTINUE, "Continue", "half score", true}, {A_TITLE, "Give up", nullptr, false}};
    menu(it, 2, 98, 540, 620);
}

static void draw_calibration() {
    int i = G.cal_player;
    const Player &p = G.p[i];
    ui_rect(0, 0, OUT_W, OUT_H, 0xd21a1020);
    float x = TARGETS[G.cal_shot][0] * OUT_W, y = TARGETS[G.cal_shot][1] * OUT_H, k = fmodf(G.now, 1);
    bool ready = cal_ready();
    if (ready) ui_ring(x, y, 78 + k * 46, 5, fade(PCOLOUR[i], 1 - k));
    else ui_ring(x, y, lerp(230, 82, max(p.aim.steadiness(), min(1.f, G.cal_time / 6))), 8, AMBER);
    ui_disc(x, y, 76, CREAM);
    ui_disc(x, y, 54, PCOLOUR[i]);
    ui_disc(x, y, 34, CREAM);
    ui_disc(x, y, 14, PCOLOUR[i]);
    static const char *heads[3] = {"shoot the centre target", "now the top left", "and the bottom right"};
    static const char *lines[3] = {"Hold it like a gun, trigger edge toward the screen. Any grip works, flat or on its side.",
                                   "Swing your whole hand, as if it were a real barrel.", "Last one."};
    char head[48];
    snprintf(head, sizeof head, "P%d: %s", i + 1, ready ? heads[G.cal_shot] : "point at the centre, hold steady");
    float ty = G.cal_shot ? 380 : 840;
    ui_text(FONT_L, OUT_W / 2, ty, head, CREAM, CENTRE);
    ui_text(FONT_S, OUT_W / 2, ty + 62, lines[G.cal_shot], CREAM, CENTRE);
    if (G.cal_error) ui_text(FONT_S, OUT_W / 2, ty + 116, G.cal_error, 0xffff9c8a, CENTRE);
    else if (G.cal_shot == 0) ui_text(FONT_S, OUT_W / 2, ty + 116, "Fire with whichever trigger you like: R2 or L2.", AMBER, CENTRE);
    bool dead = !G.pads[i].motion && G.now > 3;
    ui_text(FONT_S, OUT_W / 2, 1010, dead ? "No motion data from this controller. Press TRIANGLE to aim with the stick." : "Press TRIANGLE to aim with the stick instead", dead ? AMBER : fade(CREAM, 0.7f), CENTRE);
}

static void draw_player_panel(int i) {
    const Player &p = G.p[i];
    // Two corners for two players; for more, two columns on each side of the clock.
    bool tight = crowd(), right = coop() && (tight ? seat(i) * 2 >= joined() : seat(i) == 1);
    int inner = tight && seat(i) > 0 && seat(i) < joined() - 1;
    Align a = right ? RIGHT : LEFT;
    float x = 60 + inner * 440, dir = right ? -1 : 1;
    if (right) x = OUT_W - x;
    char s[48];
    // Score
    snprintf(s, sizeof s, "%d", p.score);
    ui_text(FONT_L, x, 104, s, CREAM, a);
    int mult = min(5, 1 + p.combo / 6);
    if (p.combo > 1) { snprintf(s, sizeof s, mult > 1 ? "%d HITS  x%d" : "%d HITS", p.combo, mult); ui_text(FONT_M, x, 164, s, AMBER, a); }
    else if (coop()) { snprintf(s, sizeof s, "P%d", i + 1); ui_text(FONT_M, x, 164, s, PCOLOUR[i], a); }
    if (p.down) {
        snprintf(s, sizeof s, "P%d DOWN", i + 1);
        ui_text(FONT_L, x, 1020, s, (int)(G.now * 4) % 2 ? RED : CREAM, a);
        return;
    }
    // Lives
    for (int k = 0; k < LIVES; k++) {
        float w = 34, bx = x + dir * k * 46 - (right ? w : 0);
        ui_rect(bx + 3, 963, w, 64, 0x961a1020, 0.25f);
        ui_rect(bx, 960, w, 64, k < p.lives ? PCOLOUR[i] : 0x8c1a1020, 0.25f);
    }
    // Ammunition
    const Weapon &w = WEAPONS[p.weapon];
    float ax = coop() ? x : OUT_W - 60, ay = coop() ? 870 : 960;
    bool ar = coop() ? right : true;
    ui_text(FONT_S, ax, ay - 16, w.name, CREAM, ar ? RIGHT : LEFT);
    if (p.spare_ammo) { snprintf(s, sizeof s, "%s  %d", WEAPONS[p.spare].name, p.spare_ammo); ui_text(FONT_S, ax, ay - 56, s, fade(CREAM, 0.55f), ar ? RIGHT : LEFT); }
    if (!p.ammo) ui_text(FONT_L, ax, ay + 66, "RELOAD", (int)(G.now * 6) % 2 ? RED : CREAM, ar ? RIGHT : LEFT);
    else if (w.mag > 12) { snprintf(s, sizeof s, "%d", p.ammo); ui_text(FONT_L, ax, ay + 66, s, CREAM, ar ? RIGHT : LEFT); }
    else for (int k = 0; k < w.mag; k++) {
        float bx = ar ? ax - 18 - (w.mag - 1 - k) * 27 : ax + k * 27;
        bool have = k < p.ammo;
        ui_rect(bx + 3, ay + 5, 18, 62, 0x961a1020);
        ui_rect(bx, ay + 2, 18, 24, have ? 0xffffdf9a : 0x8c1a1020);
        ui_rect(bx, ay + 26, 18, 38, have ? AMBER : 0x8c1a1020);
    }
    // Cover prompt
    if (G.phase == FIGHT && p.out < 0.5f) {
        if (on_foot(i)) snprintf(s, sizeof s, "STAND UP TO FIGHT");
        else snprintf(s, sizeof s, G.pedal ? "PRESS %s TO STEP OUT" : "HOLD %s TO STEP OUT", p.gun_left ? "R2" : "L2");
        u32 c = p.nudge > 0 ? AMBER : CREAM;
        if (coop()) ui_text(tight ? FONT_S : FONT_M, x, 800, s, c, a);
        else {
            ui_text(FONT_L, OUT_W / 2, 850, s, c, CENTRE);
            ui_text(FONT_S, OUT_W / 2, 902, on_foot(i) ? "Duck to take cover and reload" : G.pedal ? "Press again to take cover and reload" : "Let go to take cover and reload", CREAM, CENTRE);
        }
    }
}

static void draw_hud() {
    char s[24];
    for (const Mark &m : G.mark) {
        if (!m.on) continue;
        v3 at = boss_muzzle();
        for (const Enemy &e : G.e) if (e.id == m.id && e.state != E_GONE) at = enemy_muzzle(e);
        float x, y;
        if (!G.cam.project(at, x, y)) continue;
        float k = min(1.f, m.age / m.time), r = lerp(120, 22, k) * m.size;
        x *= OUT_W;
        y *= OUT_H;
        ui_ring(x, y, r, 14, 0x60ff2010);
        ui_ring(x, y, r, 7, RED);
        if (coop()) {
            ui_ring(x, y, r + 9, 5, PCOLOUR[m.target]);
            snprintf(s, sizeof s, "P%d", m.target + 1);
            ui_text(FONT_M, x, y - r - 16, s, PCOLOUR[m.target], CENTRE);
        }
    }
    if (G.kit.on) {
        float x, y;
        if (G.cam.project(G.kit.p + v3{0, 0.6f, 0}, x, y)) ui_text(FONT_M, x * OUT_W, y * OUT_H - 10, "REVIVE", MINT, CENTRE);
    }
    for (const Pop &p : G.pop) {
        if (p.age >= 0.8f || !*p.text) continue;
        float x, y, k = p.age / 0.8f;
        if (G.cam.project(p.p, x, y)) ui_text(p.big ? FONT_M : FONT_S, x * OUT_W, y * OUT_H - 20 - k * 70, p.text, fade(p.colour, min(1.f, (1 - k) * 3)), CENTRE);
    }
    if (G.phase == FIGHT || G.phase == OVER) {
        int c = (int)(G.clock * 100);
        u32 col = G.clock <= 10 ? RED : AMBER;
        snprintf(s, sizeof s, "%02d", c / 100);
        float w = ui_width(FONT_XL, "00");
        ui_text(FONT_XL, OUT_W / 2 + (c >= 10000 ? 70 : 0) - 30, 170, s, col, CENTRE);
        snprintf(s, sizeof s, "%02d", c % 100);
        ui_text(FONT_M, OUT_W / 2 + w / 2 + (c >= 10000 ? 120 : 0) - 14, 170, s, col);
    }
    if (G.boss.on) {
        float w = 1040, x = (OUT_W - w) / 2;
        // Along the bottom: the gunship itself fills the top of the picture.
        float y = crowd() ? 1042 : 992; // under the middle players' lives
        if (crowd()) ui_text(FONT_S, x - 18, y + 20, "GUNSHIP", CREAM, RIGHT);
        else ui_text(FONT_S, OUT_W / 2, y - 16, "GUNSHIP", CREAM, CENTRE);
        ui_rect(x, y, w, crowd() ? 20 : 24, 0xb01a1020, 0.32f);
        ui_rect(x, y, w * G.boss.hp / G.boss.max, crowd() ? 20 : 24, RED, 0.32f);
    }
    for (int i = 0; i < PLAYERS; i++) if (G.p[i].joined) draw_player_panel(i);
    if (G.toast_age < 1.5f) ui_text(FONT_M, OUT_W / 2, 330, G.toast, fade(MINT, min(1.f, (1.5f - G.toast_age) * 4)), CENTRE);
    if (G.banner_age < G.banner_time) {
        float k = G.banner_age / G.banner_time, in = min(1.f, k * 8), out_ = clamp((1 - k) * 5, 0.f, 1.f);
        float x = OUT_W / 2 - (1 - in) * 240 + (1 - out_) * 160;
        ui_text(FONT_XL, x, 470, G.banner, fade(CREAM, min(in, out_)), CENTRE);
        ui_text(FONT_M, x, 540, G.banner_sub, fade(AMBER, min(in, out_)), CENTRE);
    }
}

static void draw_crosshairs() {
    for (int i = 0; i < PLAYERS; i++) {
        const Player &p = G.p[i];
        if (!p.joined || G.cal_player >= 0 || (p.down && G.screen == NONE)) continue;
        float x = p.x * OUT_W, y = p.y * OUT_H, r = 34 * (1 + p.kick * 0.5f);
        float a = G.screen == NONE && G.phase == FIGHT && p.out < 0.5f ? 0.45f : 1;
        ui_ring(x, y, r, 9, fade(INK, a * 0.8f));
        ui_ring(x, y, r, 5, fade(coop() ? PCOLOUR[i] : 0xffffffff, a));
        ui_disc(x, y, 8, fade(0xffffffff, a));
        ui_disc(x, y, 5, fade(coop() ? PCOLOUR[i] : RED, a));
        if (crowd()) { char t[4] = {'P', (char)('1' + i), 0, 0}; ui_text(FONT_S, x + r + 8, y + r + 14, t, fade(PCOLOUR[i], a)); } // four colours are a lot to follow
    }
}

// ================================================================ frame

static void draw_world() {
    g_eye = G.eye;
    stage_draw(G.now);
    for (const Enemy &e : G.e) draw_enemy(e);
    for (const Corpse &c : G.dead) {
        if (!c.rag.on) continue;
        static Actor a;
        c.rag.pose(a);
        actor_draw(a, KINDS[c.kind].body, uniform(c.kind, 0), c.key);
    }
    draw_boss();
    static const int rocket = mesh("rocket"), grenade = mesh("grenade"), kit = mesh("medkit");
    for (const Shell &s : G.shell) {
        if (!s.on || s.t < 0) continue;
        int key = 140 + (int)(&s - G.shell);
        if (s.missile) {
            xf m = look_along(s.pos, s.dir);
            Look l;
            l.colour = {0.55f, 0.08f, 0.05f};
            draw(rocket, m * rotz(s.t * 5) * scale(0.9f, 0.9f, 0.9f), l, key);
            v3 tail = m({0, 0, -0.7f});
            sprite({tail, 0.75f + sinf(s.t * 70) * 0.12f, FIRE, 1, {0, 0, 0}, 0.2f, SPR_FLASH, s.t});
            light(tail, {46, 22, 7}, 9);
        } else draw(grenade, move(s.pos) * roty(1) * rotx(s.t * 9) * move(0, -0.18f, 0) * scale(1.25f, 1.25f, 1.25f), Look(), key);
        sprite({s.pos, 1.1f + sinf(s.t * 22) * 0.25f, HOT * 0.35f, 0.8f, {0, 0, 0}, 0, SPR_GLOW}); // shoot this
    }
    if (G.kit.on) {
        const Bounds &b = mesh_bounds(kit);
        float k = 0.8f / (b.hi.x - b.lo.x);
        xf m = move(G.kit.p + v3{0, sinf(G.now * 3) * 0.08f, 0}) * roty(stop().yaw + sinf(G.now * 2) * 0.3f) * rotx(1.25f) * scale(k, k, k);
        Look l;
        draw(kit, m, l, 155);
        light(G.kit.p + v3{0, 0.5f, 0}, {4, 14, 7}, 5);
        sprite({G.kit.p, 1.8f, {0.5f, 2.2f, 1.1f}, 0.6f, {0, 0, 0}, 0, SPR_GLOW});
    }
    for (const Player &p : G.p) draw_gun(p);
    draw_effects();
}

void game_init() {
    memset((void *)&G, 0, sizeof G);
    G.cam = Camera();
    G.eye = G.cam.pos;
    actor_init();
    for (Player &p : G.p) { p.aim = MotionAim(); p.x = p.y = 0.5f; p.flash_age = 1; }
    for (Enemy &e : G.e) e.state = E_GONE;
    for (Pop &p : G.pop) p.age = 9;
    G.toast_age = 9;
    G.cal_player = -1;
    load();
    audio_music(G.music);
    audio_swap_rears(G.rears);
    audio_mood(MOOD_MENU);
    stage_build();
    stage_reset();
    stage_light_load(asset_path("coverline.gi"));
    track_start();
    go(TITLE);
}
bool game_wants_exit() { return G.exit; }

void game_frame(float dt, const PadState pads[PLAYERS], PadOutput out[PLAYERS]) {
    G.dt = dt;
    G.now += dt;
    G.pads = pads;
    track_update(dt, joined());
    for (int i = 0; i < PLAYERS; i++) read_input(i, pads[i]);

    // Joining and calibration
    if (G.cal_player >= 0) {
        int i = G.cal_player;
        Player &p = G.p[i];
        G.cal_quiet -= dt;
        G.cal_time += dt;
        if (!pads[i].connected || (p.joined && p.options_edge)) { G.cal_player = -1; p.aim.learning = false; }
        else if (p.triangle_edge) end_calibration(true);
        else if (p.fire_edge && !cal_ready()) { G.cal_error = "Hold steady until the ring closes."; p.fire_edge = false; }
        else if (p.fire_edge && G.cal_quiet <= 0) {
            G.cal_quiet = 0.25f;
            G.cal_error = nullptr;
            G.cal_pose[G.cal_shot++] = p.aim.steady_pose();
            snd_shot(0, i, 0);
            pulse(p, 0.55f, 0.9f, 0.11f);
            if (G.cal_shot == 3) {
                G.cal_shot = 0;
                G.cal_error = p.aim.calibrate(G.cal_pose);
                if (!G.cal_error) end_calibration(false);
            }
            p.fire_edge = false;
        }
    } else {
        for (int i = 0; i < PLAYERS; i++) {
            Player &p = G.p[i];
            if (!p.joined && pads[i].connected && p.fire_edge && G.phase != OVER && G.phase != WON) {
                if (playing() && G.screen == NONE) go(PAUSE); // a partner can drop in mid-mission
                begin_calibration(i);
                p.fire_edge = false;
                break;
            }
            if (p.joined && playing() && G.screen == NONE && (p.options_edge || !pads[i].connected)) { go(PAUSE); audio_mood(MOOD_MENU); p.options_edge = false; }
            else if (p.joined && G.screen == PAUSE && p.options_edge) act(A_RESUME, p);
        }
    }

    bool running = G.screen != PAUSE && G.screen != SETTINGS && G.screen != PHONE && G.cal_player < 0;
    if (G.phase == ATTRACT || G.phase == WON) running = true;
    if (running) {
        G.phase_time += dt;
        G.banner_age += dt;
        G.toast_age += dt;
        for (Mark &m : G.mark) if (m.on) m.age += dt;
        if (G.phase == FIGHT) run_fight();
        if (playing()) {
            for (Enemy &e : G.e) update_enemy(e);
            update_boss();
            update_shells();
        }
        if (G.phase == MOVING && G.phase_time >= G.path_time) begin_fight();
        else if (G.phase == CLEAR && G.phase_time > (stop().boss ? 3.2f : 1.6f)) advance();
        update_effects();
        move_camera();
        for (Player &p : G.p) update_gun(p);
    }
    G.over_wait -= dt;
    if (G.screen == GAMEOVER && G.cal_player < 0 && (G.countdown -= dt) <= 0) to_title();

    lean();
    G.cam.eye = G.lean;
    v3 old = G.eye;
    G.eye = G.cam.origin();
    static float yaw;
    bool jump = len(G.eye - old) > 1.5f || fabsf(wrap(G.cam.yaw - yaw)) > 0.6f;
    yaw = G.cam.yaw;
    xf ear = G.cam.basis();
    ear.p = G.eye;
    audio_listener(ear, stage_indoors(G.eye));

#ifdef HOST_TEST
    extern bool g_skip_render;
    const bool skip = g_skip_render;
#else
    constexpr bool skip = false;
#endif
    float hurt = 0;
    for (Player &p : G.p) hurt = max(hurt, p.hurt);
    g_env.hurt = G.screen == NONE ? hurt : 0;
    if (!skip) { frame_begin(G.cam, dt, jump); draw_world(); }
    if (G.phase != ATTRACT && G.phase != WON && G.screen == NONE && G.cal_player < 0) draw_hud();
    if (G.cal_player >= 0) draw_calibration();
    else {
        switch (G.screen) {
        case TITLE: draw_title(); break;
        case SETTINGS: draw_settings(); break;
        case PHONE: draw_phone(); break;
        case PAUSE: draw_pause(); break;
        case GAMEOVER: draw_gameover(); break;
        case RESULTS: draw_results(); break;
        default: break;
        }
        draw_crosshairs();
    }
    if (!skip) frame_end();
    for (int i = 0; i < PLAYERS; i++) feel(G.p[i], out[i]);
}

#ifdef HOST_TEST
#include "../test/probe.h"
#endif
