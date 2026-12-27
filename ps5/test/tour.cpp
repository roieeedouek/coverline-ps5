// Stands in for game.cpp to try the renderer, pads and sound on a console: flies
// through the five areas for a minute and a half, logging frame times, then leaves.
#include "../src/audio.h"
#include "../src/platform.h"
#include "../src/stage.h"
#include "../src/render.h"
static float g_t;
static bool g_exit;
void game_init() { stage_build(); stage_reset(); stage_light_load(asset_path("coverline.gi")); audio_music(true); }
bool game_wants_exit() { return g_exit; }
void game_frame(float dt, const PadState pads[PLAYERS], PadOutput out[PLAYERS]) {
    static int shown = -1;
    g_t += dt;
    int s = (int)(g_t / 18);
    if (s >= STOPS || (pads[0].buttons & BTN_CIRCLE)) { g_exit = true; return; }
    float k = fmodf(g_t, 18) / 18;
    Camera cam;
    cam.pos = place(g_stops[s], sinf(k * 6) * 2.5f, k * 5 - 2, 1.62f);
    cam.yaw = g_stops[s].yaw + sinf(k * 9) * 0.35f;
    cam.eye = {sinf(g_t * 1.3f) * 0.5f, sinf(g_t * 0.9f) * 0.2f, 0};
    g_eye = cam.origin();
    if (s != shown) { log_line("area %s: %.1f ms GPU at %dx%d", g_stops[s].name, g_stats.gpu_ms, g_stats.width, g_stats.height); audio_mood(s == 4 ? MOOD_BOSS : MOOD_FIGHT); }
    frame_begin(cam, dt, s != shown);
    shown = s;
    xf ear = cam.basis(); ear.p = g_eye;
    audio_listener(ear, stage_indoors(g_eye));
    stage_draw(g_t);
    char t[96];
    snprintf(t, sizeof t, "%s  %.1f ms GPU  %.1f ms CPU  %dx%d", g_stops[s].name, g_stats.gpu_ms, g_stats.cpu_ms, g_stats.width, g_stats.height);
    ui_text(FONT_M, 60, 90, t, 0xfffff0da);
    frame_end();
    out[0].light = {0.2f, 0.6f, 1};
}
