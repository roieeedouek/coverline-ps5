// What the game needs from the machine it runs on.
#pragma once
#include "base.h"

constexpr int PLAYERS = 4;

enum Button : u32 {
    BTN_L3 = 0x2, BTN_R3 = 0x4, BTN_OPTIONS = 0x8, BTN_UP = 0x10, BTN_RIGHT = 0x20, BTN_DOWN = 0x40, BTN_LEFT = 0x80,
    BTN_L1 = 0x400, BTN_R1 = 0x800, BTN_TRIANGLE = 0x1000, BTN_CIRCLE = 0x2000, BTN_CROSS = 0x4000, BTN_SQUARE = 0x8000,
    BTN_TOUCHPAD = 0x100000,
};
struct MotionSample { v3 gyro, accel; float dt; }; // rad/s, g, seconds
struct PadState {
    bool connected;
    bool motion; // false when the sensors report nothing
    u32 buttons;
    float l2, r2;       // 0..1
    float sx, sy;       // either stick, -1..1
    int fingers;        // on the touchpad
    float tx, ty;       // where the first one is, 0..1
    MotionSample samples[64];
    int count;
};
enum TriggerMode : u8 { TRIG_OFF, TRIG_RESIST, TRIG_WEAPON, TRIG_VIBRATE };
struct TriggerFx {
    TriggerMode mode = TRIG_OFF;
    u8 a = 0, b = 0, c = 0; // resist: position, strength; weapon: start, end, strength; vibrate: position, amplitude, Hz
    bool operator==(const TriggerFx &o) const { return mode == o.mode && a == o.a && b == o.b && c == o.c; }
};
struct PadOutput {
    float strong = 0, weak = 0; // 0..1
    v3 light = {0, 0, 0};       // 0..1
    TriggerFx left, right;
};

void game_init();
/** One frame: input in, picture queued and rendered, controller output back. */
void game_frame(float dt, const PadState pads[PLAYERS], PadOutput out[PLAYERS]);
bool game_wants_exit();
/** Full path for a file the game may write. Valid until the next call. */
const char *data_path(const char *name);
/** Full path of a file that came with the game. */
const char *asset_path(const char *name);
bool thread_start(void *(*run)(void *), void *arg);
void log_line(const char *format, ...) __attribute__((format(printf, 1, 2)));
