// People: animation blending, two-handed aiming, hits against the skeleton, ragdolls,
// and the players' own arms and guns.
#pragma once
#include "aim.h"
#include "render.h"

enum Hold : u8 { HOLD_NOTHING, HOLD_RIFLE, HOLD_GRENADE };
struct Stance {
    v3 pos;
    float yaw, size;
    float crouch, aim, run; // 0..1
    float stride;           // running cycles
    float time;
    float flinch;
    Hold hold;
    v3 target; // what they aim at
};
struct Actor { xf bone[BONES], gun; v3 muzzle; };
enum Part : u8 { PART_BODY, PART_HEAD, PART_LIMB };

void actor_init();
void actor_pose(const Stance &s, Actor &a);
void actor_draw(const Actor &a, int body, const Look &look, int key);
/** What they hold, with its own key. */
void actor_gun(const Actor &a, Hold h, int key);
v3 actor_chest(const Actor &a);
v3 actor_head(const Actor &a);
/** Distance along the ray, or negative. `bone` is the one hit. */
float actor_hit(const Actor &a, float size, v3 from, v3 dir, float near, Part &part, int &bone);

constexpr int JOINTS = 16;
struct Ragdoll {
    bool on, asleep;
    Actor born; // the pose it fell from
    v3 p[JOINTS], was[JOINTS], at[JOINTS];
    float age, still, size;
    bool landed;
    void start(const Actor &now, const Actor &before, float dt, float size, int bone, v3 push);
    /** True on the frame the body first hits the ground. */
    bool step(float dt);
    void pose(Actor &a) const;
};

/** Both arms on a gun held in front of the eye. `gun` has its muzzle along +z, up +y. */
void arms_draw(const xf &gun, int weapon, const xf &eye, bool left_handed, float reload, const Look &sleeve, int key);
/** Where shots leave each weapon, in the gun's frame. */
v3 gun_muzzle(int weapon);
