#include "actor.h"
#include "stage.h"

enum {
    PELVIS = 0, SPINE = 1, SPINE2 = 3, NECK = 4, HEAD = 5, L_ARM = 7, L_FORE, L_HAND, L_THUMB = 10, L_INDEX = 13,
    R_ARM = 26, R_FORE, R_HAND, R_THUMB = 29, R_INDEX = 32, L_THIGH = 44, L_CALF, L_FOOT, R_THIGH = 48, R_CALF, R_FOOT
};
static struct {
    const Bone *bone;
    int end[BONES]; // one past the last descendant
    xf inverse[BONES];
    Clip idle, run, crouch;
    int body[3], arm[2], rifle, grenade, gun[3];
} K;

void actor_init() {
    K.bone = skeleton(0);
    for (int i = BONES - 1; i >= 0; i--) {
        K.end[i] = max(K.end[i], i + 1);
        int p = K.bone[i].parent;
        if (p >= 0) K.end[p] = max(K.end[p], K.end[i]);
        float m[12]; // rows of a 3x4
        memcpy(m, K.bone[i].inv, sizeof m);
        K.inverse[i] = {{m[0], m[4], m[8]}, {m[1], m[5], m[9]}, {m[2], m[6], m[10]}, {m[3], m[7], m[11]}};
    }
    K.idle = clip("idle");
    K.run = clip("run");
    K.crouch = clip("crouch");
    for (int i = 0; i < 3; i++) { char s[12]; snprintf(s, sizeof s, "soldier%d", i); K.body[i] = mesh(s); }
    K.arm[0] = mesh("arm_l");
    K.arm[1] = mesh("arm_r");
    K.rifle = mesh("rifle");
    K.grenade = mesh("grenade");
    K.gun[0] = mesh("pistol");
    K.gun[1] = K.rifle;
    K.gun[2] = mesh("shotgun");
}

// ================================================================ skeleton maths

struct Local { v3 root; quat q[BONES]; };
static quat blend(quat a, quat b, float t) {
    float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -t : t, r = 1 - t;
    quat q = {a.x * r + b.x * s, a.y * r + b.y * s, a.z * r + b.z * s, a.w * r + b.w * s};
    float l = 1 / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x * l, q.y * l, q.z * l, q.w * l};
}
/** `at` in frames; loops. */
static void sample(const Clip &c, float at, Local &l) {
    int n = c.frames - 1, i = (int)floorf(at);
    float f = at - i;
    i = ((i % n) + n) % n;
    const float *a = c.row + i * (3 + BONES * 4), *b = a + 3 + BONES * 4;
    l.root = mix({a[0], a[1], a[2]}, {b[0], b[1], b[2]}, f);
    for (int k = 0; k < BONES; k++) {
        const float *p = a + 3 + k * 4, *q = b + 3 + k * 4;
        l.q[k] = blend({p[0], p[1], p[2], p[3]}, {q[0], q[1], q[2], q[3]}, f);
    }
}
static void mix_in(Local &a, const Local &b, float t) {
    if (t <= 0) return;
    a.root = mix(a.root, b.root, t);
    for (int k = 0; k < BONES; k++) a.q[k] = blend(a.q[k], b.q[k], t);
}
static xf turned(quat q) { return {rotate(q, {1, 0, 0}), rotate(q, {0, 1, 0}), rotate(q, {0, 0, 1}), {0, 0, 0}}; }
static quat about(v3 axis, float a) { return from_rotvec(axis * a); }
static quat between(v3 a, v3 b) {
    a = unit(a); b = unit(b);
    v3 c = cross(a, b);
    float d = dot(a, b);
    if (d < -0.9999f) return about(unit(cross(a, fabsf(a.x) < 0.9f ? v3{1, 0, 0} : v3{0, 1, 0})), PI);
    float s = sqrtf((1 + d) * 2);
    return {c.x / s, c.y / s, c.z / s, s / 2};
}
static void forward(const Local &l, const xf &root, xf *b) {
    for (int i = 0; i < BONES; i++) {
        xf m = turned(l.q[i]);
        m.p = i ? K.bone[i].t : l.root;
        b[i] = (i ? b[K.bone[i].parent] : root) * m;
    }
}
/** Turns a bone and everything below it about the bone's origin. */
static void swing(xf *b, int bone, quat q) {
    v3 o = b[bone].p;
    for (int i = bone; i < K.end[bone]; i++) {
        b[i].x = rotate(q, b[i].x);
        b[i].y = rotate(q, b[i].y);
        b[i].z = rotate(q, b[i].z);
        b[i].p = rotate(q, b[i].p - o) + o;
    }
}
/** Shoulder, elbow and wrist to a target; the elbow points toward `pole`. */
static void reach(xf *b, int upper, v3 to, v3 pole) {
    int lower = upper + 1, hand = upper + 2;
    v3 s = b[upper].p, d = to - s;
    float a = len(b[lower].p - s), c = len(b[hand].p - b[lower].p), l = clamp(len(d), fabsf(a - c) + 0.01f, (a + c) * 0.998f);
    v3 n = unit(d);
    pole = unit(pole - n * dot(pole, n));
    float along = (a * a - c * c + l * l) / (2 * l), off = sqrtf(max(0.f, a * a - along * along));
    v3 elbow = s + n * along + pole * off;
    swing(b, upper, between(b[lower].p - s, elbow - s));
    swing(b, lower, between(b[hand].p - b[lower].p, s + n * l - b[lower].p));
}
/** Sets a hand's fingers and palm directions; the thumb side follows. */
static void grip(xf *b, int hand, v3 fingers, v3 palm) {
    swing(b, hand, between(b[hand].x, fingers));
    v3 x = unit(b[hand].x), have = unit(b[hand].y), want = unit(palm - x * dot(palm, x));
    swing(b, hand, about(x, atan2f(dot(cross(have, want), x), dot(have, want))));
}
static void curl(Local &l, int index, float base, float middle, float tip, float first = 1) {
    for (int f = 0; f < 4; f++) {
        const float a[3] = {base, middle, tip};
        for (int k = 0; k < 3; k++) l.q[index + f * 3 + k] = l.q[index + f * 3 + k] * about({0, 0, 1}, a[k] * (f ? 1 : first));
    }
}

// ================================================================ guns in hands

// Guns share a frame here: muzzle +z, sights +y, so the right-hand side is -x.
struct GunShape { v3 grip, fore, muzzle; float tilt; };
static const GunShape GUNS[3] = {
    {{0, -0.012f, -0.022f}, {0, -0.03f, -0.005f}, {0, 0.063f, 0.172f}, 0.10f},
    {{0, -0.075f, -0.205f}, {0, -0.03f, 0.15f}, {0, 0, 0.49f}, 0.28f},
    {{0, 0.005f, -0.035f}, {0, 0.035f, 0.22f}, {0, 0.08f, 0.68f}, -0.25f},
};
v3 gun_muzzle(int weapon) { return GUNS[weapon].muzzle; }
static xf gun_mesh(int weapon, const xf &gun) { return weapon == 1 ? gun * roty(-PI / 2) : gun; }

static void hold(xf *b, const xf &gun, int weapon, float size, bool mirror, float slack) {
    const GunShape &g = GUNS[weapon];
    v3 u = unit(gun.y), f = unit(gun.z), r = unit(gun.x) * (mirror ? 1.f : -1.f); // r: the firing hand's side
    int fire = mirror ? L_ARM : R_ARM, help = mirror ? R_ARM : L_ARM;
    float k = size / max(1e-3f, len(gun.x));
    v3 fingers = unit(f - u * g.tilt);
    v3 at = gun(g.grip) - fingers * (0.078f * size) + r * (0.030f * size) + u * (0.012f * size);
    reach(b, fire, at, r * 0.8f - u - f * 0.3f);
    grip(b, fire + 2, fingers, -r);
    (void)k;
    if (weapon == 0) { // support hand wrapped round the firing hand
        v3 x = unit(f + r * 0.5f - u * 0.25f);
        reach(b, help, gun(g.fore) - x * (0.075f * size) - r * (0.042f * size) - u * (0.02f * size) + (-u * 0.2f - f * 0.05f) * slack, -r * 0.8f - u - f * 0.3f);
        grip(b, help + 2, x, r + u * 0.2f);
    } else {
        v3 x = unit(f * 0.75f + r * 0.6f);
        reach(b, help, gun(g.fore) - x * (0.085f * size) - u * (0.040f * size) + (-u * 0.22f - f * 0.12f) * slack, -r * 0.55f - u);
        grip(b, help + 2, x, u);
    }
}

void actor_pose(const Stance &s, Actor &a) {
    Local l, other;
    sample(K.idle, s.time * 30, l);
    if (s.crouch > 0.001f) { sample(K.crouch, s.time * 30, other); mix_in(l, other, s.crouch); }
    if (s.run > 0.001f) {
        float n = K.run.frames - 1, f = (s.stride - floorf(s.stride)) * n;
        sample(K.run, f, other);
        const float *first = K.run.row, *last = K.run.row + (K.run.frames - 1) * (3 + BONES * 4);
        other.root.z -= (last[2] - first[2]) * f / n;
        mix_in(l, other, s.run);
    }
    float up = s.hold == HOLD_NOTHING ? 0 : 1 - s.run * 0.3f;
    if (s.hold == HOLD_RIFLE) {
        curl(l, R_INDEX, 0.75f, 1.0f, 0.6f, 0.5f);
        curl(l, L_INDEX, 0.6f, 0.75f, 0.5f);
    } else if (s.hold == HOLD_GRENADE) curl(l, R_INDEX, 0.7f, 0.9f, 0.6f);
    // Bladed stance: the support shoulder leads when aiming.
    float blade = s.hold == HOLD_RIFLE ? 0.62f * lerp(0.6f, 1, s.aim) * (1 - s.run) * (1 - s.crouch * 0.6f) : 0;
    xf root = move(s.pos) * roty(s.yaw - blade) * scale(s.size, s.size, s.size);
    forward(l, root, a.bone);
    xf *b = a.bone;
    v3 ahead = {sinf(s.yaw), 0, cosf(s.yaw)}, side = {cosf(s.yaw), 0, -sinf(s.yaw)}; // side: their left
    if (s.flinch > 0) { swing(b, SPINE, about(side, -0.35f * s.flinch)); swing(b, NECK, about(side, -0.25f * s.flinch)); }
    if (s.run < 1 && s.hold != HOLD_NOTHING) swing(b, SPINE2, about(side, 0.10f * s.aim * (1 - s.run)));

    v3 shoulder = b[R_ARM].p, chest = (b[R_ARM].p + b[L_ARM].p) * 0.5f, look = unit(s.target - chest);
    a.gun = move(shoulder);
    a.muzzle = chest + ahead * 0.5f;
    if (s.hold == HOLD_RIFLE) {
        // Three carries: aimed from the shoulder, lowered, and slung across the chest at a run.
        float z = s.size;
        v3 dir = look, right = unit(cross(look, {0, 1, 0}));
        v3 aimed = mix(shoulder, chest, 0.35f) + look * (0.36f * z) + v3{0, 0.05f * z, 0} + right * (0.01f * z);
        v3 low_dir = unit(ahead * 0.85f + side * 0.35f - v3{0, 0.62f, 0}), low = chest + ahead * (0.30f * z) - v3{0, 0.17f * z, 0} - side * (0.06f * z);
        v3 run_dir = unit(ahead * 0.45f + side * 0.75f + v3{0, 0.42f, 0}), run = chest + ahead * (0.27f * z) - v3{0, 0.20f * z, 0} - side * (0.03f * z);
        float aim = smooth(clamp(s.aim, 0.f, 1.f));
        dir = unit(mix(low_dir, look, aim));
        v3 at = mix(low, aimed, aim);
        dir = unit(mix(dir, run_dir, s.run));
        at = mix(at, run, s.run);
        v3 x = unit(cross(v3{0, 1, 0}, dir));
        a.gun = {x * z, cross(dir, x) * z, dir * z, at};
        hold(b, a.gun, 1, z, false, 0);
        a.muzzle = a.gun(GUNS[1].muzzle);
    } else if (s.hold == HOLD_GRENADE) {
        // Aim is the wind-up: arm cocked behind the head, the other pointing at the target.
        float k = smooth(clamp(s.aim, 0.f, 1.f)) * up;
        v3 cocked = b[HEAD].p - side * (0.24f * s.size) - ahead * (0.18f * s.size) + v3{0, 0.16f * s.size, 0};
        reach(b, R_ARM, mix(b[R_HAND].p, cocked, k), -side - ahead * 0.5f);
        reach(b, L_ARM, mix(b[L_HAND].p, b[L_ARM].p + look * (0.5f * s.size), k * 0.9f), side * 0.3f - v3{0, 1, 0});
        const xf &h = b[R_HAND];
        a.gun = h * move(0.10f, 0.05f, 0) * rotx(PI / 2) * move(0, -0.18f, 0);
        a.muzzle = h.p;
    }
    // Heads turn toward the target, as far as necks go.
    if (s.run < 0.5f) {
        v3 face = unit(b[HEAD].y);
        quat q = between(face, unit(s.target - b[HEAD].p));
        float w = 2 * acosf(clamp(fabsf(q.w), 0.f, 1.f)), most = 1.1f;
        swing(b, HEAD, blend({0, 0, 0, 1}, q, (1 - s.run * 2) * (w > most ? most / w : 1) * 0.9f));
    }
}

void actor_draw(const Actor &a, int body, const Look &look, int key) {
    xf m[BONES];
    for (int i = 0; i < BONES; i++) m[i] = a.bone[i] * K.inverse[i];
    draw_skinned(K.body[body], m, look, key);
}
v3 actor_chest(const Actor &a) { return (a.bone[SPINE2].p + a.bone[NECK].p) * 0.5f; }
v3 actor_head(const Actor &a) { return a.bone[HEAD].p + a.bone[HEAD].x * 0.08f; }

// ================================================================ hits

/** Ray against a capsule: distance to its skin, or negative. */
static float capsule(v3 a, v3 b, float r, v3 from, v3 dir, float near) {
    v3 u = b - a, w = from - a;
    float uu = dot(u, u), ud = dot(u, dir), uw = dot(u, w), dw = dot(dir, w), k = uu - ud * ud;
    float s = k > 1e-6f ? clamp((uw - ud * dw) / k, 0.f, 1.f) : 0; // along the bone
    float t = max(near, s * ud - dw);
    v3 gap = from + dir * t - (a + u * s);
    float d2 = dot(gap, gap);
    if (d2 > r * r) return -1;
    t -= sqrtf(r * r - d2);
    return t > near ? t : -1;
}
struct Limb { u8 a, b; float r; Part part; };
static const Limb LIMBS[] = {
    {PELVIS, SPINE2, 0.18f, PART_BODY}, {SPINE2, NECK, 0.20f, PART_BODY}, {L_ARM, R_ARM, 0.11f, PART_BODY},
    {L_THIGH, L_CALF, 0.115f, PART_LIMB}, {L_CALF, L_FOOT, 0.095f, PART_LIMB}, {R_THIGH, R_CALF, 0.115f, PART_LIMB}, {R_CALF, R_FOOT, 0.095f, PART_LIMB},
    {L_ARM, L_FORE, 0.085f, PART_LIMB}, {L_FORE, L_HAND, 0.075f, PART_LIMB}, {R_ARM, R_FORE, 0.085f, PART_LIMB}, {R_FORE, R_HAND, 0.075f, PART_LIMB},
};
float actor_hit(const Actor &a, float size, v3 from, v3 dir, float near, Part &part, int &bone) {
    v3 mid = a.bone[SPINE].p - from;
    float along = dot(mid, dir), best = -1;
    if (dot(mid, mid) - along * along > 2.0f * size * size) return -1;
    for (const Limb &l : LIMBS) {
        float t = capsule(a.bone[l.a].p, a.bone[l.b].p, l.r * size, from, dir, near);
        if (t >= 0 && (best < 0 || t < best)) { best = t; part = l.part; bone = l.a; }
    }
    v3 h = actor_head(a);
    float t = capsule(h, h + a.bone[HEAD].x * 0.06f, 0.145f * size, from, dir, near);
    if (t >= 0 && (best < 0 || t < best + 0.12f * size)) { best = t; part = PART_HEAD; bone = HEAD; }
    return best;
}

// ================================================================ ragdolls

enum { J_PELVIS, J_CHEST, J_NECK, J_HEAD, J_LS, J_LE, J_LH, J_RS, J_RE, J_RH, J_LT, J_LC, J_LF, J_RT, J_RC, J_RF };
static const u8 JOINT[JOINTS] = {PELVIS, SPINE2, NECK, HEAD, L_ARM, L_FORE, L_HAND, R_ARM, R_FORE, R_HAND, L_THIGH, L_CALF, L_FOOT, R_THIGH, R_CALF, R_FOOT};
static const float THICK[JOINTS] = {0.13f, 0.14f, 0.09f, 0.11f, 0.08f, 0.06f, 0.05f, 0.08f, 0.06f, 0.05f, 0.10f, 0.07f, 0.06f, 0.10f, 0.07f, 0.06f};
static const u8 STICKS[][2] = {
    {J_LS, J_LE}, {J_LE, J_LH}, {J_RS, J_RE}, {J_RE, J_RH}, {J_LT, J_LC}, {J_LC, J_LF}, {J_RT, J_RC}, {J_RC, J_RF}, // limbs
    {J_PELVIS, J_LT}, {J_PELVIS, J_RT}, {J_LT, J_RT}, {J_PELVIS, J_CHEST}, {J_CHEST, J_LT}, {J_CHEST, J_RT},              // hips
    {J_CHEST, J_NECK}, {J_NECK, J_LS}, {J_NECK, J_RS}, {J_LS, J_RS}, {J_CHEST, J_LS}, {J_CHEST, J_RS}, {J_NECK, J_HEAD},
    {J_LT, J_LS}, {J_RT, J_RS}, {J_LT, J_RS}, {J_RT, J_LS}};                                                              // ribs
struct Least { u8 a, b; float k; }; // of the standing distance: keeps joints from folding the wrong way
static const Least LEAST[] = {{J_HEAD, J_LS, 0.8f}, {J_HEAD, J_RS, 0.8f}, {J_HEAD, J_CHEST, 0.85f}, {J_LS, J_LH, 0.45f}, {J_RS, J_RH, 0.45f}, {J_LT, J_LF, 0.5f},
                              {J_RT, J_RF, 0.5f}, {J_PELVIS, J_NECK, 0.8f}, {J_LC, J_RC, 0.9f}, {J_LF, J_RF, 0.8f}, {J_LC, J_CHEST, 0.6f}, {J_RC, J_CHEST, 0.6f}};

void Ragdoll::start(const Actor &now, const Actor &before, float dt, float size_, int bone, v3 push) {
    on = true;
    asleep = landed = false;
    age = still = 0;
    size = size_;
    born = now;
    for (int i = 0; i < JOINTS; i++) {
        at[i] = p[i] = now.bone[JOINT[i]].p;
        v3 v = dt > 0 ? (p[i] - before.bone[JOINT[i]].p) * (1 / dt) : v3{0, 0, 0};
        if (len(v) > 7) v = unit(v) * 7;
        float near = JOINT[i] == bone ? 1.f : 0.32f;
        if (i == J_CHEST || i == J_NECK || i == J_LS || i == J_RS) near = max(near, 0.55f);
        if (i == J_LC || i == J_RC) v = v - push * 0.12f; // knees give way
        v += push * near + rnd_dir() * 0.35f;
        was[i] = p[i] - v * (1 / 120.f);
    }
}
bool Ragdoll::step(float dt) {
    if (!on || asleep) return false;
    age += dt;
    constexpr float H = 1 / 120.f;
    bool hit = false;
    static float bank;
    (void)bank;
    int steps = clamp((int)(dt / H + 0.5f), 1, 4);
    float moved = 0;
    for (int n = 0; n < steps; n++) {
        for (int i = 0; i < JOINTS; i++) {
            v3 v = (p[i] - was[i]) * 0.994f;
            was[i] = p[i];
            p[i] += v + v3{0, -9.8f * H * H, 0};
        }
        for (int k = 0; k < 6; k++) {
            for (auto &s : STICKS) {
                v3 d = p[s[1]] - p[s[0]];
                float l = len(d), want = len(at[s[1]] - at[s[0]]);
                if (l < 1e-4f) continue;
                v3 c = d * ((l - want) / l * 0.5f);
                p[s[0]] += c;
                p[s[1]] += -c;
            }
            for (const Least &s : LEAST) {
                v3 d = p[s.b] - p[s.a];
                float l = len(d), want = len(at[s.b] - at[s.a]) * s.k;
                if (l >= want || l < 1e-4f) continue;
                v3 c = d * ((l - want) / l * 0.5f);
                p[s.a] += c;
                p[s.b] += -c;
            }
        }
        for (int i = 0; i < JOINTS; i++) {
            v3 free = p[i];
            if (!stage_push(p[i], THICK[i] * size)) continue;
            v3 out = unit(p[i] - free), v = free - was[i], along = v - out * dot(v, out);
            was[i] = p[i] - along * 0.55f; // friction, no bounce
            if (i <= J_NECK) hit = true;
        }
    }
    for (int i = 0; i < JOINTS; i++) moved = max(moved, len(p[i] - was[i]));
    still = moved < 0.0009f ? still + dt : 0;
    if (still > 0.4f || age > 7) asleep = true;
    bool first = hit && !landed;
    landed |= hit;
    return first;
}
static xf frame_of(v3 up, v3 across) {
    v3 y = unit(up), x = unit(across - y * dot(across, y));
    return {x, y, cross(x, y), {0, 0, 0}};
}
/** The rotation taking one orthonormal frame to another, as a matrix. */
static xf from_to(const xf &a, const xf &b) {
    auto row = [&](v3 e) { return b.x * dot(a.x, e) + b.y * dot(a.y, e) + b.z * dot(a.z, e); };
    return {row({1, 0, 0}), row({0, 1, 0}), row({0, 0, 1}), {0, 0, 0}};
}
void Ragdoll::pose(Actor &a) const {
    a = born;
    auto place_ = [&](int first, int last, const xf &turn, v3 pivot, v3 to) {
        for (int i = first; i < last; i++) {
            const xf &b = born.bone[i];
            a.bone[i] = {turn.dir(b.x), turn.dir(b.y), turn.dir(b.z), turn.dir(b.p - pivot) + to};
        }
    };
    xf hips = from_to(frame_of(at[J_CHEST] - at[J_PELVIS], at[J_LT] - at[J_RT]), frame_of(p[J_CHEST] - p[J_PELVIS], p[J_LT] - p[J_RT]));
    xf ribs = from_to(frame_of(at[J_NECK] - at[J_CHEST], at[J_LS] - at[J_RS]), frame_of(p[J_NECK] - p[J_CHEST], p[J_LS] - p[J_RS]));
    place_(PELVIS, SPINE2, hips, at[J_PELVIS], p[J_PELVIS]);
    place_(SPINE2, BONES, ribs, at[J_CHEST], p[J_CHEST]);
    auto follow = [&](const xf &base, int joint, int next, int first, int last) {
        v3 was_dir = base.dir(at[next] - at[joint]), dir = p[next] - p[joint];
        xf t = turned(between(was_dir, dir)) * base;
        t.p = {0, 0, 0};
        place_(first, last, t, at[joint], p[joint]);
        return t;
    };
    follow(ribs, J_NECK, J_HEAD, NECK, NECK + 1);
    xf neck = follow(ribs, J_NECK, J_HEAD, HEAD, HEAD + 1);
    place_(HEAD, HEAD + 1, neck, at[J_HEAD], p[J_HEAD]);
    struct Chain { int root, bone; const xf *base; } chains[4] = {{J_LS, L_ARM, &ribs}, {J_RS, R_ARM, &ribs}, {J_LT, L_THIGH, &hips}, {J_RT, R_THIGH, &hips}};
    for (const Chain &c : chains) {
        xf upper = follow(*c.base, c.root, c.root + 1, c.bone, c.bone + 1);
        xf lower = follow(upper, c.root + 1, c.root + 2, c.bone + 1, c.bone + 2);
        place_(c.bone + 2, K.end[c.bone], lower, at[c.root + 2], p[c.root + 2]);
    }
}

// ================================================================ the player's own arms

void arms_draw(const xf &gun, int weapon, const xf &eye, bool left_handed, float reload, const Look &sleeve, int key) {
    Local l;
    sample(K.idle, 0, l);
    bool pistol = weapon == 0;
    curl(l, left_handed ? L_INDEX : R_INDEX, 0.8f, 1.05f, 0.6f, 0.45f);
    curl(l, left_handed ? R_INDEX : L_INDEX, pistol ? 0.85f : 0.65f, pistol ? 0.95f : 0.8f, 0.5f);
    // Shoulders where they'd be below the eye, facing the way the gun points.
    v3 fwd = unit(gun.z), side = eye.x * (left_handed ? -1.f : 1.f);
    v3 z = unit(v3{fwd.x, 0, fwd.z} * 0.6f - eye.z * 0.4f);
    v3 y = unit(eye.y), x = unit(cross(y, z));
    xf root = {x, cross(z, x), z, {0, 0, 0}};
    root.p = eye.p - root.dir({0, 1.64f, 0.10f}) + side * 0.02f;
    Actor a;
    forward(l, root, a.bone);
    hold(a.bone, gun, weapon, 1, left_handed, reload);
    xf m[BONES];
    for (int i = 0; i < BONES; i++) m[i] = a.bone[i] * K.inverse[i];
    draw_skinned(K.arm[0], m, sleeve, key);
    draw_skinned(K.arm[1], m, sleeve, key + 1);
    Look steel;
    steel.shadow = false;
    draw(K.gun[weapon], gun_mesh(weapon, gun), steel, key + 2);
}
void actor_gun(const Actor &a, Hold h, int key) {
    if (h == HOLD_RIFLE) draw(K.rifle, gun_mesh(1, a.gun), Look(), key);
    else if (h == HOLD_GRENADE) draw(K.grenade, a.gun, Look(), key);
}
