// Head and body tracking through a phone's camera. The game serves a small web page on
// the home network; the phone finds faces and bodies itself and sends back positions only.
#pragma once
#include "base.h"

struct Body {
    bool seen;
    v3 head;     // metres from where they were when centred: their right, up, back from the TV
    float duck;  // 0 standing, 1 well down
    float jog;   // 0..1: running on the spot
    float slide; // sideways speed, metres per second
};

/** Starts the web server on its own thread. */
void track_start();
constexpr int PEOPLE = 4;
/** Once per frame, on the game's thread. `players` 1 to 4, and seats go to them from left to right. */
void track_update(float dt, int players);
/** `seat` 0 is whoever stands furthest left. */
const Body &body(int seat);
/** The phone has sent something within the last second and a half. */
bool track_linked();
/** The current position becomes the middle, for one seat or for everyone. */
void track_recentre(int seat = -1);
/** "https://192.168.1.50:8443", or null while there's no network. */
const char *track_url();
/** QR code of the address: `size` x `size` bytes, 1 = dark. Null until there is one. */
const u8 *track_qr(int &size);
/** One set of positions as the phone sends it: camera space metres, x to the picture's right, y up, z away from the phone. */
void track_sample(const v3 *heads, int count, double when);
