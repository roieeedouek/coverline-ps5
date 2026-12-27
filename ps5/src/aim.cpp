#include "aim.h"

quat operator*(quat a, quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
quat conj(quat q) { return {-q.x, -q.y, -q.z, q.w}; }
v3 rotate(quat q, v3 v) {
    v3 u = {q.x, q.y, q.z}, t = cross(u, v) * 2;
    return v + t * q.w + cross(u, t);
}
quat from_rotvec(v3 r) {
    float a = len(r), s = a < 1e-9f ? 0.5f : sinf(a / 2) / a;
    return {r.x * s, r.y * s, r.z * s, cosf(a / 2)};
}
static v3 to_rotvec(quat q) {
    v3 u = {q.x, q.y, q.z};
    float s = len(u);
    if (s < 1e-9f) return {0, 0, 0};
    return u * ((q.w < 0 ? -2 : 2) * atan2f(s, fabsf(q.w)) / s);
}

void MotionAim::reset() { float s = sensitivity; *this = MotionAim(); sensitivity = s; }

void MotionAim::update(v3 gyro, v3 accel, float dt) {
    if (!(dt > 0)) return;
    clock += dt;
    track_bias(gyro, accel, dt);
    q = q * from_rotvec((gyro - bias) * dt);
    // Pull pitch and roll toward gravity. The axis is horizontal, so yaw is untouched.
    float g = len(accel);
    if (g > 0.5f && g < 2) {
        v3 error = cross(unit(rotate(q, accel)), {0, 1, 0});
        float trust = max(0.f, 1 - fabsf(g - 1) / 0.12f);
        q = from_rotvec(error * min(1.f, (settled ? 0.6f * trust : 40.f) * dt)) * q;
        if (clock > 0.4f) settled = true;
    }
    float l = 1 / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    q = {q.x * l, q.y * l, q.z * l, q.w * l};
    project(dt);
}

// Learns the gyro's zero offset from half seconds that went nowhere on average.
// In the hand that only works until calibration: once there's a crosshair to
// follow, players steer against drift without noticing, which hides it. After that
// only a controller lying still, without any tremble, counts.
void MotionAim::track_bias(v3 gyro, v3 accel, float dt) {
    rest += dt;
    rest_count++;
    rest_sum += gyro;
    rest_squares += dot(gyro, gyro);
    if (fabsf(len(accel) - 1) > 0.15f) rest = 9; // being waved about: discard
    if (rest < 0.5f) return;
    v3 mean = rest_sum * (1.f / rest_count), drift = mean - bias;
    float tremble = sqrtf(max(0.f, rest_squares / rest_count - dot(mean, mean)));
    bool flat = tremble < 0.5f * RAD;
    if (rest < 9 && len(drift) < 3 * RAD && (flat || (tremble < 7 * RAD && learning))) {
        float k = rest / (learned + rest);
        bias += drift * (flat ? max(0.5f, k) : k);
        learned += rest;
    }
    rest = rest_squares = 0;
    rest_count = 0;
    rest_sum = {0, 0, 0};
}

void MotionAim::angles(quat p, float &yaw, float &pitch) const {
    v3 d = rotate(p, barrel);
    yaw = atan2f(dot(d, right), dot(d, forward));
    pitch = asinf(clamp(d.y, -1.f, 1.f));
}

void MotionAim::project(float dt) {
    float yaw, pitch;
    angles(q, yaw, pitch);
    const float limit = 75 * RAD;
    float tx = 0.5f + tanf(clamp(wrap(yaw - offset[0]), -limit, limit)) * gain[0] * sensitivity;
    // Pushing just past a side edge drags the picture along, slowly, so any drift
    // left over can be shoved back. Further out is pointing away: leave it alone.
    float beyond = max(0.f, max(tx - 1.12f, -0.12f - tx));
    if (beyond > 0 && beyond < 0.5f) {
        float k = (tx > 0.5f) == (gain[0] > 0) ? 1 : -1;
        offset[0] += k * min(12 * RAD * dt, beyond / fabsf(gain[0] * sensitivity));
        tx = 0.5f + tanf(clamp(wrap(yaw - offset[0]), -limit, limit)) * gain[0] * sensitivity;
    }
    float ty = 0.5f - tanf(clamp(pitch - offset[1], -limit, limit)) * gain[1] * sensitivity;
    // Speed-adaptive smoothing: steady when still, no lag when swinging.
    float v = sqrtf((tx - x) * (tx - x) + (ty - y) * (ty - y)) / dt;
    speed += (v - speed) * min(1.f, dt * 30);
    float a = 1 - expf(-2 * PI * (4 + speed * 25) * dt);
    x += (tx - x) * a;
    y += (ty - y) * a;
    past[head] = {clock, x, y, q};
    head = (head + 1) % countof(past);
    count = min(count + 1, countof(past));
}

const MotionAim::Past *MotionAim::before(float seconds) const {
    const Past *found = nullptr;
    for (int i = 1; i <= count; i++) {
        found = &past[(head - i + countof(past)) % countof(past)];
        if (found->t <= clock - seconds) break;
    }
    return found;
}
void MotionAim::steady(float &sx, float &sy) const {
    const Past *p = before(0.035f);
    sx = p ? p->x : x;
    sy = p ? p->y : y;
}
quat MotionAim::steady_pose() const { const Past *p = before(0.05f); return p ? p->q : q; }

const char *MotionAim::calibrate(const quat s[3]) {
    static const char *CLOSE = "Those shots were too close together. Aim at each target and try again.";
    v3 sweep = to_rotvec(s[2] * conj(s[1]));
    // The trigger edge faces the screen in every normal grip: flatten it onto the horizon.
    // Held bolt upright there's nothing to flatten, so use the axis pitched around instead.
    v3 nose = rotate(s[0], {0, 0, -1}), f = {nose.x, 0, nose.z};
    if (len(f) < 0.35f) {
        v3 r = {-sweep.x, 0, -sweep.z};
        if (len(r) < 3 * RAD) return CLOSE;
        f = cross({0, 1, 0}, unit(r));
    }
    MotionAim old = *this;
    forward = unit(f);
    right = cross(forward, {0, 1, 0});
    barrel = rotate(conj(s[0]), forward);
    top = rotate(conj(s[0]), {0, 1, 0});
    float ya, pa, yb, pb;
    angles(s[1], ya, pa);
    angles(s[2], yb, pb);
    // Signed on purpose: if the console reports mirrored axes, a negative gain fixes it.
    float sx = tanf(yb) - tanf(ya), sy = tanf(pa) - tanf(pb);
    const char *problem = fabsf(ya) > 1.2f || fabsf(yb) > 1.2f ? "That swing was too wide. Stand further back and try again."
                        : fabsf(sx) < 0.07f || fabsf(sy) < 0.035f ? CLOSE : nullptr;
    if (problem) { *this = old; return problem; }
    gain[0] = (TARGETS[2][0] - TARGETS[1][0]) / sx;
    gain[1] = (TARGETS[2][1] - TARGETS[1][1]) / sy;
    offset[0] = offset[1] = 0;
    count = 0;
    calibrated = true;
    learning = false;
    return nullptr;
}

float MotionAim::roll() const {
    if (!calibrated) return 0;
    v3 w = rotate(q, barrel), level = v3{0, 1, 0} - w * w.y, u = rotate(q, top);
    if (len(level) < 0.2f) return 0; // pointing straight up or down
    level = unit(level);
    u = unit(u - w * dot(u, w));
    return atan2f(dot(cross(level, u), w), dot(level, u));
}

void MotionAim::recentre() {
    angles(q, offset[0], offset[1]);
    x = y = 0.5f;
    count = 0;
}
