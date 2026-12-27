// Included at the end of game.cpp in test builds: a bot that plays through the
// controller, plus a window on the state for the checks in fake_sce.cpp.
#include "probe_api.h"

static bool behind_wall(v3 p) { v3 d = p - G.eye; float l = len(d); return stage_trace(G.eye, d * (1 / l), NEAR, 400) < l - 0.6f; }

void bot(int i, bool reckless, Want &w) {
    Player &p = G.p[i];
    w = {0.5f, 0.5f, false, false, false};
    if (G.cal_player >= 0) {
        if (G.cal_player == i) w = {TARGETS[G.cal_shot][0], TARGETS[G.cal_shot][1], true, false, true};
        return;
    }
    if (!p.joined) { w.fire = true; return; }
    if (G.screen != NONE) {
        int front = 0;
        while (front < PLAYERS - 1 && !(G.p[front].joined && G.pads[front].connected)) front++;
        float y = 36 + (G.screen == TITLE ? 420 : G.screen == GAMEOVER ? 540 : G.screen == PAUSE ? 340 : 810);
        w = {300.f / OUT_W, y / OUT_H, i == front && G.screen != RESULTS, false, false};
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
        cost += fabsf(x - (joined() > 1 ? 0.15f + 0.7f * seat(i) / (joined() - 1) : 0.25f)) * 0.5f;
        if (cost < best) { best = cost; w.x = x; w.y = y; w.fire = true; }
    };
    if (G.kit.on) consider(G.kit.p, -9);
    for (Shell &s : G.shell) if (s.on && s.t > 0.3f) consider(s.pos, -5);
    for (int k = 0; k < g_pickup_count; k++) if (g_pickups[k].live && g_pickups[k].stop == G.stop && p.weapon == 0) consider(g_pickups[k].p, -3);
    for (Enemy &e : G.e) if (e.alive() && e.visible()) {
        if (!e.posed) continue;
        consider(actor_head(e.now), e.type == RUNNER ? -2 : 0.2f);
        consider(actor_chest(e.now), 0);
    }
    for (int k = 0; k < g_barrel_count; k++) if (g_barrels[k].live && g_barrels[k].stop == G.stop) consider(g_barrels[k].p, 4);
    if (G.boss.on && G.boss.alive) { consider(boss_pose()({0, -1.2f, 6.4f}), 2); consider(boss_pose()({0, 0, 3}), 3); }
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
bool show_menu(int k) {
    static int last = -1;
    static const int many = getenv("MANY") ? atoi(getenv("MANY")) : 2;
    v3 two[4] = {{1.1f, 0.55f, 2.6f}, {0.4f, 0.75f, 2.7f}, {-0.3f, 0.6f, 2.6f}, {-1.0f, 0.7f, 2.7f}};
    if (k >= 4 && k <= 6) {
        if (k == 6) two[1].y -= 0.45f, two[1].x -= 0.2f;
        track_sample(two, many, clock_ms() * 1e-3 - 0.05);
        if (k == 5 || (k == 4 && last != 4)) track_recentre();
    }
    bool fresh_ = k != last;
    last = k;
    G.cal_player = -1;
    if (k == 0) go(NONE), G.screen = TITLE;
    if (k == 1) for (int i = 0; i < many; i++) G.p[i].joined = true;
    if (k <= 1) G.screen = TITLE;
    if (k == 2) { G.back = TITLE; G.screen = SETTINGS; }
    if (k >= 3 && k <= 6) { G.back2 = TITLE; G.screen = PHONE; }
    if (k == 7) { if (fresh_) start_mission(); G.screen = PAUSE; }
    if (k == 8) { G.screen = GAMEOVER; G.over_reason = "Out of time"; G.countdown = 8; }
    if (k == 9) { G.screen = RESULTS; for (Player &p : G.p) { p.score = 48210; p.shots = 200; p.hits = 163; p.heads = 21; p.best_combo = 34; p.lives = 4; } }
    if (k == 10) { G.screen = NONE; if (fresh_) begin_calibration(0); G.cal_player = 0; }
    if (k == 11) { G.screen = NONE; G.cal_player = -1; if (fresh_) { G.phase = FIGHT; G.clock = 44; G.banner_age = 9; for (Player &p : G.p) p.lives = 4; equip(G.p[1], 1); equip(G.p[many - 1], 2); G.boss.on = G.boss.alive = true; G.boss.hp = 60; G.boss.max = 100; } }
    return k <= 11;
}
