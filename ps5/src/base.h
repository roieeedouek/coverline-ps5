// Small math and utility layer. No STL, no exceptions, no static constructors.
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

constexpr float PI = 3.14159265f;
constexpr float RAD = PI / 180.f;

template <class T> inline T min(T a, T b) { return a < b ? a : b; }
template <class T> inline T max(T a, T b) { return a > b ? a : b; }
template <class T> inline T clamp(T v, T lo, T hi) { return v < lo ? lo : v > hi ? hi : v; }
template <class T, size_t N> constexpr int countof(const T (&)[N]) { return (int)N; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth(float k) { return k * k * (3 - 2 * k); }
inline float ease(float now, float goal, float rate, float dt) { return now + (goal - now) * (1 - expf(-rate * dt)); }
inline float wrap(float a) { return atan2f(sinf(a), cosf(a)); }
inline float turn(float a, float b, float f) { return a + wrap(b - a) * f; }

struct v3 {
    float x, y, z;
    v3 operator+(v3 b) const { return {x + b.x, y + b.y, z + b.z}; }
    v3 operator-(v3 b) const { return {x - b.x, y - b.y, z - b.z}; }
    v3 operator*(float s) const { return {x * s, y * s, z * s}; }
    v3 operator*(v3 b) const { return {x * b.x, y * b.y, z * b.z}; }
    v3 operator-() const { return {-x, -y, -z}; }
    v3 &operator+=(v3 b) { x += b.x; y += b.y; z += b.z; return *this; }
};
inline float dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline v3 cross(v3 a, v3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(v3 a) { return sqrtf(dot(a, a)); }
inline v3 unit(v3 a) { float l = len(a); return l > 1e-12f ? a * (1 / l) : v3{0, 0, 0}; }
inline v3 mix(v3 a, v3 b, float t) { return a + (b - a) * t; }

/** Affine transform: columns x, y, z and position p. */
struct xf {
    v3 x, y, z, p;
    v3 dir(v3 v) const { return x * v.x + y * v.y + z * v.z; }
    v3 operator()(v3 v) const { return dir(v) + p; }
    xf operator*(const xf &b) const { return {dir(b.x), dir(b.y), dir(b.z), (*this)(b.p)}; }
};
inline xf identity() { return {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}; }
inline xf move(float x, float y, float z) { xf m = identity(); m.p = {x, y, z}; return m; }
inline xf move(v3 p) { return move(p.x, p.y, p.z); }
inline xf scale(float x, float y, float z) { return {{x, 0, 0}, {0, y, 0}, {0, 0, z}, {0, 0, 0}}; }
inline xf rotx(float a) { float s = sinf(a), c = cosf(a); return {{1, 0, 0}, {0, c, s}, {0, -s, c}, {0, 0, 0}}; }
inline xf roty(float a) { float s = sinf(a), c = cosf(a); return {{c, 0, -s}, {0, 1, 0}, {s, 0, c}, {0, 0, 0}}; }
inline xf rotz(float a) { float s = sinf(a), c = cosf(a); return {{c, s, 0}, {-s, c, 0}, {0, 0, 1}, {0, 0, 0}}; }
/** World to local for a rigid transform with uniform scale. */
inline v3 unapply_dir(const xf &m, v3 v) {
    return {dot(v, m.x) / dot(m.x, m.x), dot(v, m.y) / dot(m.y, m.y), dot(v, m.z) / dot(m.z, m.z)};
}
inline v3 unapply(const xf &m, v3 v) { return unapply_dir(m, v - m.p); }

extern u32 g_seed;
inline u32 rnd_u32() { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 17; g_seed ^= g_seed << 5; return g_seed; }
inline float rnd() { return (rnd_u32() >> 8) * (1.f / 16777216.f); }
inline float rnd(float a, float b) { return a + rnd() * (b - a); }
inline v3 rnd_dir() {
    float z = rnd(-1, 1), a = rnd(0, 2 * PI), r = sqrtf(1 - z * z);
    return {r * cosf(a), r * sinf(a), z};
}
/** 0xRRGGBB to linear light (gamma 2.0, matching the renderer's output curve). */
inline v3 rgb(u32 hex) {
    float r = ((hex >> 16) & 255) / 255.f, g = ((hex >> 8) & 255) / 255.f, b = (hex & 255) / 255.f;
    return {r * r, g * g, b * b};
}

/**
 * Zeroed, 64-byte aligned memory taken straight from the system. An installed PS5
 * app's default C heap is too small for the frame buffers and textures.
 */
void *mem_alloc(size_t n);
void *mem_grow(void *p, size_t n);
void mem_free(void *p);
