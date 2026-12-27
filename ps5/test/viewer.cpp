// Renders assets in a turntable grid to check them by eye: viewer out.ppm w h mesh...
#include "../src/render.h"
#include "../src/platform.h"
#include "../src/stage.h"
#include "../src/actor.h"
#include <stdarg.h>
void log_line(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
void write_ppm(const char *path, const u32 *p, int w, int h) {
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) fwrite(&p[i], 1, 3, f);
    fclose(f);
}
int main(int n, char **a) {
    if (n > 2 && !strcmp(a[1], "bake")) { // viewer bake out.gi
        double t = clock_ms();
        if (!assets_open("build/coverline.pak") || !render_init(64, 64, 1)) return 1;
        stage_build();
        bool ok = stage_light_bake(a[2]);
        printf("baked in %.1f s\n", (clock_ms() - t) / 1000);
        return !ok;
    }
    if (n > 5 && !strcmp(a[2], "scene")) { // viewer out.ppm scene w h then x y z yaw pitch (degrees) per picture
        int w = atoi(a[3]), h = atoi(a[4]);
        if (!assets_open("build/coverline.pak") || !render_init(w, h, getenv("SCALE") ? atof(getenv("SCALE")) : 1)) return 1;
        stage_build();
        stage_reset();
        stage_light_load("build/coverline.gi");
        u32 *px = (u32 *)malloc(w * h * 4);
        for (int k = 5, shot = 0; k + 4 < n; k += 5, shot++) {
            Camera cam;
            cam.pos = {(float)atof(a[k]), (float)atof(a[k + 1]), (float)atof(a[k + 2])};
            cam.yaw = atof(a[k + 3]) * RAD; cam.pitch = atof(a[k + 4]) * RAD;
            int frames = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 10;
            for (int f = 0; f < frames; f++) { g_eye = cam.pos; frame_begin(cam, 1 / 60.f, f == 0); stage_draw(1 + f / 60.f); frame_end(); }
            render_capture(px, w, h);
            char name[300]; snprintf(name, 300, "%s%d.ppm", a[1], shot);
            write_ppm(name, px, w, h);
            printf("%s: %d draws, %d triangles\n", name, g_stats.draws, g_stats.tris);
        }
        return 0;
    }
    if (n > 4 && !strcmp(a[2], "actors")) { // viewer out actors w h: poses, ragdolls, then the three guns in hand
        int w = atoi(a[3]), h = atoi(a[4]);
        if (!assets_open("build/coverline.pak") || !render_init(w, h, 1)) return 1;
        actor_init();
        stage_build(); stage_reset(); stage_light_load("build/coverline.gi");
        u32 *px = (u32 *)malloc(w * h * 4);
        for (int shot = getenv("SHOT") ? atoi(getenv("SHOT")) : 0; shot < (getenv("SHOT") ? atoi(getenv("SHOT")) + 1 : 5); shot++) {
            Camera cam;
            cam.pos = place(g_stops[0], 0, shot == 1 ? 7.5f : 5.6f, 1.5f); if (shot == 1) cam.pitch = -0.35f; cam.yaw = g_stops[0].yaw; cam.pitch = shot == 1 ? -0.4f : -0.05f;
            const float crouch[6] = {0, 0, 0, 1, 0, 0}, aim[6] = {1, 0.35f, 0, 1, 1, 0}, run[6] = {0, 0, 1, 0, 0, 1};
            Actor act[6];
            static Ragdoll rag[6];
            for (int i = 0; i < 6; i++) {
                v3 at = place(g_stops[0], (i - 2.5f) * 1.25f, 10.5f, 0);
                Stance s = {at, g_stops[0].yaw + (i == 1 ? 0.6f : 0), 1.05f, crouch[i], aim[i], run[i], 0.3f, 1.f + i, 0, i == 5 ? HOLD_NOTHING : i == 4 ? HOLD_GRENADE : HOLD_RIFLE, cam.pos};
                actor_pose(s, act[i]);
                rag[i].start(act[i], act[i], 0, 1.05f, i % 2 ? 5 : 3, place(g_stops[0], (i - 2.5f) * .8f, 9) - place(g_stops[0], 0, 5) + v3{0, 1, 0});
            }
            float t0 = shot == 1 ? 2.5f : 0.35f;
            for (float t = 0; t < t0; t += 1 / 60.f) for (Ragdoll &r : rag) r.step(1 / 60.f);
            if (shot == 1 || shot == 0) for (int i = 0; i < 6; i++) if (shot == 1 || (i == 1)) rag[i].pose(act[i]);
            for (int f = 0; f < 10; f++) {
                g_eye = cam.pos;
                frame_begin(cam, 1 / 60.f, f == 0);
                stage_draw(1);
                Look l; l.colour = {0.10f, 0.12f, 0.16f};
                for (int i = 0; i < 6 && shot < 2; i++) { actor_draw(act[i], i % 3, l, 1 + i); if (shot == 0) actor_gun(act[i], i == 5 ? HOLD_NOTHING : i == 4 ? HOLD_GRENADE : HOLD_RIFLE, 20 + i); }
                if (shot >= 2) {
                    xf eye = cam.basis(); eye.p = cam.origin();
                    v3 at = eye({0.13f, -0.17f, -0.52f}), dir = unit(eye.p + cam.ray(0.45f, 0.4f) * 14 - at), x = unit(cross(v3{0, 1, 0}, dir));
                    Look sl; sl.colour = {0.05f, 0.06f, 0.05f};
                    sl.shadow = false;
                    arms_draw({x, cross(dir, x), dir, at}, shot - 2, eye, false, 0, sl, 50);
                }
                frame_end();
            }
            render_capture(px, w, h);
            char name[300]; snprintf(name, 300, "%s%d.ppm", a[1], shot);
            write_ppm(name, px, w, h);
        }
        return 0;
    }
    if (n > 2 && !strcmp(a[2], "person")) { // viewer out person: 150 frames of somebody moving, as a phone below the TV would see them
        const int w = 640, h = 360;
        if (!assets_open("build/coverline.pak") || !render_init(w, h, 1)) return 1;
        actor_init(); stage_build(); stage_reset(); stage_light_load("build/coverline.gi");
        static u32 px[w * h];
        FILE *f = fopen(a[1], "wb");
        int k0 = n > 3 ? atoi(a[3]) : 0, k1 = n > 4 ? atoi(a[4]) : 150;
        for (int k = k0; k < k1; k++) {
            float t = k / 15.f, x = 0, duck = 0;
            if (t > 2 && t < 6) x = 0.3f * sinf((t - 2) * PI);
            if (t > 7 && t < 9) duck = smooth(min(1.f, min(t - 7, 9 - t) * 2.5f));
            Camera cam;
            cam.pos = {0, 0.9f, 2}; cam.fov = 2 * atanf(tanf(37 * RAD) * 9 / 16); cam.pitch = 0.05f;
            Stance s = {{-x, 0, -0.6f}, 0, 1.05f, duck, 0, 0, 0, t, 0, HOLD_NOTHING, cam.pos + v3{-x, 0.6f, 0}}; // their right is the picture's left
            Actor act;
            actor_pose(s, act);
            g_eye = cam.pos;
            for (int r = 0; r < (k > k0 ? 1 : 8); r++) { frame_begin(cam, 1 / 30.f, k == k0 && r == 0); stage_draw(t); light(cam.pos + v3{0, 1, 0}, {30, 27, 22}, 12); Look l; l.colour = {0.5f, 0.5f, 0.5f}; actor_draw(act, 1, l, 1); frame_end(); }
            int W = w, H = h;
            render_capture(px, W, H);
            for (int i = 0; i < w * h; i++) fwrite(&px[i], 1, 3, f);
            v3 hd = actor_head(act);
            printf("%.3f %.3f %.3f %.3f\n", t, -hd.x, hd.y, 2 - hd.z);
        }
        fclose(f);
        return 0;
    }
    int w = atoi(a[2]), h = atoi(a[3]);
    g_env = {unit({48, 30, 34}), {5.2f, 3.6f, 2.2f}, {0.3f, 0.2f, 0.16f}, 0.004f, 1, 1, 0};
    if (!assets_open("build/coverline.pak") || !render_init(w, h, 1)) return 1;
    int count = n - 4, cols = (int)ceilf(sqrtf(count * 1.6f)), rows = (count + cols - 1) / max(1, cols);
    Look g; g.mat = material("asphalt"); g.tile = 4; g.colour = {1, 1, 1};
    int cube = mesh("cube");
    draw_static(cube, move(0, -0.05f, 0) * scale(200, 0.1f, 200), g);
    for (int i = 0; i < count; i++) {
        char name[32]; float turn_ = 0.6f; snprintf(name, 32, "%s", a[4 + i]);
        if (char *c = strchr(name, '@')) { *c = 0; turn_ = atof(c + 1); }
        int m = mesh(name);
        Bounds b = mesh_bounds(m);
        float s = 2 / max(0.05f, max(b.hi.y - b.lo.y, max(b.hi.x - b.lo.x, b.hi.z - b.lo.z) * 0.8f));
        Look l; l.colour = {0.5f, 0.09f, 0.05f};
        v3 c = (b.lo + b.hi) * 0.5f;
        draw_static(m, move((i % cols - (cols - 1) / 2.f) * 2.7f, 0, (i / cols - (rows - 1) / 2.f) * 3.2f) * roty(turn_) * scale(s, s, s) * move(-c.x, -b.lo.y, -c.z), l);
    }
    Camera cam;
    cam.fov = 36 * RAD;
    float d = max(cols * 2.7f / 1.3f, rows * 3.2f) * 1.25f + 1.5f;
    cam.pitch = -0.42f;
    cam.pos = {0, 0.8f + d * 0.42f, d};
    for (int f = 0; f < 10; f++) { frame_begin(cam, 1 / 60.f, f == 0); frame_end(); }
    u32 *px = (u32 *)malloc(w * h * 4);
    render_capture(px, w, h);
    write_ppm(a[1], px, w, h);
    printf("%d draws, %d triangles\n", g_stats.draws, g_stats.tris);
}
