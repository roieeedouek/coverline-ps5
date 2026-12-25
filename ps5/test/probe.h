// Included at the end of game.cpp in test builds: a bot that plays through the
// controller, plus a window on the state for the checks in fake_sce.cpp.
#include "probe_api.h"

static bool behind_wall(v3 p) { v3 d = p - G.cam.pos; float l = len(d); return stage_trace(G.cam.pos, d * (1 / l), NEAR, 400) < l - 0.6f; }

void bot(int i, bool reckless, Want &w) {
    Player &p = G.p[i];
    w = {0.5f, 0.5f, false, false, false};
    if (G.cal_player >= 0) {
        if (G.cal_player == i) w = {TARGETS[G.cal_shot][0], TARGETS[G.cal_shot][1], true, false, true};
        return;
    }
    if (!p.joined) { w.fire = true; return; }
    if (G.screen != NONE) {
        float y = G.screen == TITLE ? 440 + 39 : G.screen == GAMEOVER ? 540 + 39 : G.screen == PAUSE ? 340 + 39 : 810 + 39;
        w = {300.f / OUT_W, y / OUT_H, i == 0 && G.screen != RESULTS, false, false};
        return;
    }
    if (G.phase != FIGHT || p.down) return;
    bool danger = false;
    for (Mark &m : G.mark) danger |= m.on && m.target == i && m.time - m.age < 0.5f;
    for (Shell &s : G.shell) danger |= s.on && s.t > s.time * 0.88f;
    w.pedal = reckless || (!danger && !(p.ammo <= 0 || (p.out < 0.3f && p.ammo < WEAPONS[p.weapon].mag && p.weapon == 0)));
    float best = 1e9f;
    auto consider = [&](v3 at, float cost) {
        float x, y;
        if (!G.cam.project(at, x, y) || x < 0.01f || x > 0.99f || y < 0.01f || y > 0.99f || behind_wall(at)) return;
        cost += fabsf(x - (i ? 0.75f : 0.25f)) * 0.5f;
        if (cost < best) { best = cost; w.x = x; w.y = y; w.fire = true; }
    };
    if (G.kit.on) consider(G.kit.p, -9);
    for (Shell &s : G.shell) if (s.on && s.t > 0.3f) consider(s.pos, -5);
    for (int k = 0; k < g_pickup_count; k++) if (g_pickups[k].live && g_pickups[k].stop == G.stop && p.weapon == 0) consider(g_pickups[k].p, -3);
    for (Enemy &e : G.e) if (e.alive() && e.visible()) {
        xf r, u, h;
        enemy_pose(e, r, u, h);
        consider(h({0, 0.03f, 0}), e.type == RUNNER ? -2 : 0.2f);
        consider(u({0, 0.24f, 0}), 0);
    }
    for (int k = 0; k < g_barrel_count; k++) if (g_barrels[k].live && g_barrels[k].stop == G.stop) consider(g_barrels[k].p, 4);
    if (G.boss.on && G.boss.alive) { consider(boss_pose()({0, 0.25f, 2.2f}), 2); consider(boss_pose()({0, 0.3f, 0}), 3); }
    w.automatic = WEAPONS[p.weapon].automatic;
}
Probe probe() {
    Probe r = {G.phase, G.screen, G.stop, G.wave, G.cal_player, G.clock, G.continues, 0, {}};
    for (Enemy &e : G.e) r.enemies += e.alive();
    for (int i = 0; i < PLAYERS; i++) {
        Player &p = G.p[i];
        r.p[i] = {p.joined, p.down, p.x, p.y, p.lives, p.score, p.shots, p.hits, p.heads, p.assists, p.weapon, p.ammo};
    }
    return r;
}
