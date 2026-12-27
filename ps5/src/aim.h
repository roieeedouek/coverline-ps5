// Gyro + accelerometer to a light-gun style screen position. Port of the web
// version's src/aim.js, plus tolerance for unknown axis conventions on the console.
#pragma once
#include "base.h"

struct quat { float x, y, z, w; };
quat operator*(quat a, quat b);
quat conj(quat q);
v3 rotate(quat q, v3 v);
quat from_rotvec(v3 r);

constexpr float TARGETS[3][2] = {{0.5f, 0.5f}, {0.12f, 0.16f}, {0.88f, 0.84f}};

class MotionAim {
public:
    float x = 0.5f, y = 0.5f; // screen fractions
    float sensitivity = 1;
    bool calibrated = false;
    bool learning = true; // measuring the gyro's zero; ends with calibration

    void reset();
    /** gyro in rad/s, accel in g, both in controller space; dt in seconds. */
    void update(v3 gyro, v3 accel, float dt);
    /** Aim from just before the trigger broke, so the squeeze can't drag the shot. */
    void steady(float &sx, float &sy) const;
    quat steady_pose() const;
    /** Null on success, else a message for the player. */
    const char *calibrate(const quat shots[3]);
    void recentre();
    /** Twist of the gun about its barrel since calibration; clockwise, seen by the player, is positive. */
    float roll() const;
    void relearn() { learning = true; learned = 0; }
    /** 0..1: how well the gyro's zero is known. */
    float steadiness() const { return min(1.f, learned / 1.5f); }

private:
    struct Past { float t, x, y; quat q; };
    quat q = {0, 0, 0, 1};
    v3 bias = {0, 0, 0}, rest_sum = {0, 0, 0};
    float rest = 0, rest_squares = 0, clock = 0, speed = 0;
    float learned = 0; // seconds of evidence behind the bias
    int rest_count = 0;
    bool settled = false;
    v3 barrel = {0, 0, -1}, forward = {0, 0, -1}, right = {1, 0, 0}, top = {0, 1, 0};
    float gain[2] = {1.4f, 2.4f}, offset[2] = {0, 0};
    Past past[64];
    int head = 0, count = 0;
    void track_bias(v3 gyro, v3 accel, float dt);
    void angles(quat p, float &yaw, float &pitch) const;
    void project(float dt);
    const Past *before(float seconds) const;
};
