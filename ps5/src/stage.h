// Pier 9: container yard, crane yard, warehouse, loading dock, pier.
// Every stop has a local frame: r = metres right, f = metres forward, y = up.
#pragma once
#include "platform.h"
#include "render.h"

enum EnemyType : u8 { GRUNT, ELITE, HEAVY, BOMBER, RUNNER };
enum : u8 { DUCK = 1, RISE = 2 };
struct Spec {
    EnemyType type;
    float r, f, y;    // where they fight from
    float fr, ff, fy; // where they come in
    float delay;
    u8 flags;
};
struct Wave { const Spec *spec; int count; };
struct Stop {
    const char *name;
    float x, z, yaw;
    int side; // which side the player's cover is on
    float time;
    bool boss;
    int vias;
    float via[2][2];
    Wave waves[3];
};
constexpr int STOPS = 5;
extern const Stop g_stops[STOPS];
v3 place(const Stop &s, float r, float f, float y = 0);

struct Barrel { v3 p; int stop; bool live; };
enum PickupKind : u8 { PICK_SMG = 1, PICK_SHOTGUN = 2 };
struct Pickup { v3 p; int stop; PickupKind kind; bool live; };
extern Barrel g_barrels[32];
extern int g_barrel_count;
extern Pickup g_pickups[12];
extern int g_pickup_count;

void stage_build();
void stage_reset();
/** The camera, set before stage_draw: lamps near it are lit. */
extern v3 g_eye;
void stage_draw(float time);
/** Distance along the ray to scenery, or `far` if nothing is hit. */
float stage_trace(v3 from, v3 dir, float near, float far, v3 *normal = nullptr);
/** Ray against a box given by a transform and half extents. Negative if missed. */
float ray_box(const xf &m, v3 half, v3 from, v3 dir, float near, v3 *normal = nullptr);
/** Pushes a small ball out of the ground and scenery; for ragdolls and shell cases. */
bool stage_push(v3 &p, float radius);
/** 0 outdoors, 1 inside the warehouse; for sound and dust. */
float stage_indoors(v3 p);
/** Bounce light, computed on a PC by build.sh and shipped with the game. */
bool stage_light_load(const char *path);
bool stage_light_bake(const char *path);
