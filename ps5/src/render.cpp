#include "render.h"
#include "platform.h"
#include <immintrin.h>
#include <pthread.h>
#include <sys/mman.h>
#include <time.h>

u32 g_seed = 0x1234567;
Environment g_env;
RenderStats g_stats;

double clock_ms() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec * 1e-6;
}

// ---------------------------------------------------------------- jobs

static struct {
    pthread_mutex_t lock;
    pthread_cond_t wake, done;
    void (*fn)(void *, int, int);
    void *arg;
    int count, next, busy, epoch, threads;
} J;

static void work(int thread) {
    for (int i; (i = __atomic_fetch_add(&J.next, 1, __ATOMIC_RELAXED)) < J.count;) J.fn(J.arg, i, thread);
}
static void *worker(void *p) {
    int me = (int)(intptr_t)p, seen = 0;
    for (;;) {
        pthread_mutex_lock(&J.lock);
        while (J.epoch == seen) pthread_cond_wait(&J.wake, &J.lock);
        seen = J.epoch;
        pthread_mutex_unlock(&J.lock);
        work(me);
        pthread_mutex_lock(&J.lock);
        if (--J.busy == 0) pthread_cond_signal(&J.done);
        pthread_mutex_unlock(&J.lock);
    }
    return nullptr;
}
bool thread_start(void *(*fn)(void *), void *arg) {
    pthread_attr_t a;
    pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 20);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    bool ok = !pthread_create(&t, &a, fn, arg);
    pthread_attr_destroy(&a);
    return ok;
}
void jobs_start(int threads) {
    pthread_mutex_init(&J.lock, nullptr);
    pthread_cond_init(&J.wake, nullptr);
    pthread_cond_init(&J.done, nullptr);
    J.threads = 1;
    for (int i = 1; i < min(threads, MAX_THREADS); i++) {
        if (!thread_start(worker, (void *)(intptr_t)J.threads)) break;
        J.threads++;
    }
}
int jobs_threads() { return J.threads; }
void jobs_run(void (*fn)(void *, int, int), void *arg, int count) {
    pthread_mutex_lock(&J.lock);
    J.fn = fn;
    J.arg = arg;
    J.count = count;
    J.next = 0;
    J.busy = J.threads - 1;
    J.epoch++;
    pthread_cond_broadcast(&J.wake);
    pthread_mutex_unlock(&J.lock);
    work(0);
    pthread_mutex_lock(&J.lock);
    while (J.busy) pthread_cond_wait(&J.done, &J.lock);
    pthread_mutex_unlock(&J.lock);
}

struct MemHead { size_t size, mapped; u8 pad[48]; }; // sits just before each block
static_assert(sizeof(MemHead) == 64, "keeps blocks aligned");
static pthread_mutex_t g_mem_lock = PTHREAD_MUTEX_INITIALIZER;

static u8 *map_pages(size_t n) {
    void *p = mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) { log_line("out of memory: %zu bytes", n); abort(); }
    return (u8 *)p;
}
void *mem_alloc(size_t n) {
    constexpr size_t PAGE = 0x4000, CHUNK = 0x100000;
    static u8 *chunk;
    static size_t left;
    const size_t need = ((n + 63) & ~(size_t)63) + sizeof(MemHead);
    MemHead *h;
    if (need > CHUNK / 8) {
        const size_t mapped = (need + PAGE - 1) & ~(PAGE - 1);
        h = (MemHead *)map_pages(mapped);
        h->mapped = mapped;
    } else {
        // Small blocks are carved off shared chunks and never handed back: they live as long as the game.
        pthread_mutex_lock(&g_mem_lock);
        if (left < need) { chunk = map_pages(CHUNK); left = CHUNK; }
        h = (MemHead *)chunk;
        chunk += need;
        left -= need;
        pthread_mutex_unlock(&g_mem_lock);
    }
    h->size = n;
    return h + 1;
}
void mem_free(void *p) {
    if (!p) return;
    MemHead *h = (MemHead *)p - 1;
    if (h->mapped) munmap(h, h->mapped);
}
void *mem_grow(void *p, size_t n) {
    void *q = mem_alloc(n);
    if (p) { memcpy(q, p, min(n, ((MemHead *)p - 1)->size)); mem_free(p); }
    return q;
}

// ---------------------------------------------------------------- resources

Tex *tex_make(int w, int h, const u32 *px) {
    Tex *t = (Tex *)mem_alloc(sizeof(Tex));
    t->w = w;
    t->h = h;
    t->mip[0] = (u32 *)mem_alloc(w * h * 4);
    memcpy(t->mip[0], px, w * h * 4);
    t->levels = 1;
    while ((w > 1 || h > 1) && t->levels < 11) {
        const u32 *s = t->mip[t->levels - 1];
        int nw = max(1, w / 2), nh = max(1, h / 2);
        u32 *d = t->mip[t->levels++] = (u32 *)mem_alloc(max(32, nw * nh * 4));
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int x1 = min(w - 1, x * 2 + 1), y1 = min(h - 1, y * 2 + 1), x0 = min(x1, x * 2), y0 = min(y1, y * 2);
                u32 a = s[y0 * w + x0], b = s[y0 * w + x1], c = s[y1 * w + x0], e = s[y1 * w + x1], out = 0;
                for (int k = 0; k < 32; k += 8)
                    out |= ((((a >> k) & 255) + ((b >> k) & 255) + ((c >> k) & 255) + ((e >> k) & 255) + 2) / 4) << k;
                d[y * nw + x] = out;
            }
        w = nw;
        h = nh;
    }
    return t;
}

int Builder::vert(v3 p, v3 n, float a, float b) {
    if (nv == cv) v = (Vert *)mem_grow(v, (cv = cv ? cv * 2 : 64) * sizeof(Vert));
    v[nv] = {p, n, a, b, {0, 0, 0}};
    return nv++;
}
void Builder::tri(int a, int b, int c) {
    if (ni + 3 > ci) idx = (u16 *)mem_grow(idx, (ci = ci ? ci * 2 : 96) * sizeof(u16));
    idx[ni++] = a;
    idx[ni++] = b;
    idx[ni++] = c;
}
void Builder::quad(v3 o, v3 du, v3 dv, v3 n, float u0, float v0, float u1, float v1, int su, int sv) {
    int base = nv;
    for (int j = 0; j <= sv; j++)
        for (int i = 0; i <= su; i++) {
            float a = (float)i / su, b = (float)j / sv;
            vert(o + du * a + dv * b, n, lerp(u0, u1, a), lerp(v0, v1, b));
        }
    bool flip = dot(cross(du, dv), n) < 0;
    for (int j = 0; j < sv; j++)
        for (int i = 0; i < su; i++) {
            int a = base + j * (su + 1) + i, b = a + 1, c = a + su + 1, d = c + 1;
            if (flip) { tri(a, c, b); tri(b, c, d); }
            else { tri(a, b, c); tri(b, d, c); }
        }
}
Mesh *Builder::finish() {
    Mesh *m = (Mesh *)mem_alloc(sizeof(Mesh));
    m->v = v;
    m->idx = idx;
    m->nv = nv;
    m->nt = ni / 3;
    v3 lo = v[0].p, hi = v[0].p;
    for (int i = 1; i < nv; i++) {
        lo = {min(lo.x, v[i].p.x), min(lo.y, v[i].p.y), min(lo.z, v[i].p.z)};
        hi = {max(hi.x, v[i].p.x), max(hi.y, v[i].p.y), max(hi.z, v[i].p.z)};
    }
    m->centre = (lo + hi) * 0.5f;
    for (int i = 0; i < nv; i++) m->radius = max(m->radius, len(v[i].p - m->centre));
    return m;
}

Mesh *mesh_box() {
    Builder b;
    const v3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (v3 k : n) {
        v3 up = k.y ? v3{0, 0, -k.y} : v3{0, 1, 0};
        v3 right = cross(up, k);
        b.quad(k * 0.5f - right * 0.5f + up * 0.5f, right, -up, k, 0, 0, 1, 1);
    }
    return b.finish();
}
/** Surface of revolution from a (radius, y, normal radius, normal y) profile. */
static Mesh *lathe(const float (*pr)[4], int rows, int sides) {
    Builder b;
    for (int j = 0; j < rows; j++)
        for (int i = 0; i <= sides; i++) {
            float a = 2 * PI * i / sides, s = sinf(a), c = cosf(a);
            b.vert({s * pr[j][0], pr[j][1], c * pr[j][0]}, unit({s * pr[j][2], pr[j][3], c * pr[j][2]}), (float)i / sides, (float)j / (rows - 1));
        }
    for (int j = 0; j + 1 < rows; j++)
        for (int i = 0; i < sides; i++) {
            int p = j * (sides + 1) + i, q = p + sides + 1;
            if (pr[j][0] > 1e-5f) b.tri(p, q, p + 1);
            if (pr[j + 1][0] > 1e-5f) b.tri(p + 1, q, q + 1);
        }
    return b.finish();
}
static Mesh *ball(float from, float to, float stretch, int rows, int sides) {
    float pr[24][4];
    for (int j = 0; j < rows; j++) {
        float a = lerp(from, to, (float)j / (rows - 1)), s = max(0.f, sinf(a)), c = cosf(a);
        pr[j][0] = s < 1e-4f ? 0 : s;
        pr[j][1] = c + (j < rows / 2 ? stretch : -stretch);
        pr[j][2] = s;
        pr[j][3] = c;
    }
    return lathe(pr, rows, sides);
}
Mesh *mesh_sphere() { return ball(0, PI, 0, 9, 14); }
Mesh *mesh_dome() { return ball(0, 1.75f, 0, 6, 14); }
Mesh *mesh_capsule(float l) { return ball(0, PI, l / 2, 8, 10); }
Mesh *mesh_cylinder() {
    const float pr[6][4] = {{0, .5f, 0, 1}, {1, .5f, 0, 1}, {1, .5f, 1, 0}, {1, -.5f, 1, 0}, {1, -.5f, 0, -1}, {0, -.5f, 0, -1}};
    return lathe(pr, 6, 14);
}
Mesh *mesh_cone() {
    const float pr[4][4] = {{0, .5f, 1, .5f}, {1, -.5f, 1, .5f}, {1, -.5f, 0, -1}, {0, -.5f, 0, -1}};
    return lathe(pr, 4, 12);
}

// ---------------------------------------------------------------- camera

xf Camera::basis() const { return roty(yaw) * rotx(pitch) * rotz(roll); }
v3 Camera::ray(float sx, float sy) const {
    float t = tanf(fov / 2);
    return unit(basis().dir({(sx * 2 - 1) * t * OUT_W / OUT_H, (1 - sy * 2) * t, -1}));
}
bool Camera::project(v3 p, float &sx, float &sy) const {
    v3 q = unapply_dir(basis(), p - pos);
    if (q.z > -0.05f) return false;
    float t = tanf(fov / 2);
    sx = 0.5f + q.x / -q.z / (t * OUT_W / OUT_H) / 2;
    sy = 0.5f - q.y / -q.z / t / 2;
    return true;
}

v3 ambient_at(v3 p, v3 n) {
    v3 a = mix(g_env.ground, g_env.sky, n.y * 0.5f + 0.5f);
    for (int i = 0; i < g_env.point_count; i++) {
        v3 d = g_env.point[i].p - p;
        float r = len(d), k = max(0.f, 1 - r / g_env.point[i].range);
        a += g_env.point[i].c * (max(0.f, 0.25f + 0.75f * dot(d, n) / max(r, 0.01f)) * k * k);
    }
    return a;
}

// ---------------------------------------------------------------- frame state

constexpr int MAX_DRAWS = 6000, MAX_SPRITES = 1200, MAX_UI = 700;
constexpr int BANDS = 45, SHADOW = 1024, SHADOW_BANDS = 16;
constexpr int NVAR = 7; // u/w, v/w, ambient rgb/w, sun/w, and 1/w itself

struct DrawCmd {
    const Mesh *mesh;
    xf t;
    Look look;
    bool baked, shadow;
    float key;
};
struct Tri {
    int a[3], b[3], c[3]; // edge functions in 1/16 pixel units, sampled at pixel centres
    int x0, x1, y0, y1;
    float base[NVAR], dx[NVAR], dy[NVAR];
    const Look *look;
};
struct ShadowTri { int a[3], b[3], c[3]; int x0, x1, y0, y1; float z, zx, zy; };
struct Refs { u32 *r; int n, cap; };
struct Local {
    Tri *tri;
    int nt, ct;
    ShadowTri *st;
    int ns, cs;
    Refs band[BANDS], sband[SHADOW_BANDS];
};
struct UiCmd {
    enum : u8 { RECT, RING, DISC, VIGNETTE, SHADE, GLYPH } kind;
    u8 font;
    u8 glyph;
    float x, y, w, h, k;
    u32 colour;
};

static struct {
    Camera cam;
    xf inv;
    int W, H, bandh, level;
    float fx, fy; // focal lengths in pixels
    u32 *colour;
    float *depth;
    u32 *out;
    float *shadow;
    v3 su, sv, sd, so; // shadow basis
    DrawCmd *draws;
    int nd;
    int *order;
    Sprite *sprites;
    int nsp;
    UiCmd *ui;
    int nui;
    Local local[MAX_THREADS];
    void (*present)(const u32 *, int, int);
} F;

void render_quality(int level) {
    static const int size[3][2] = {{1920, 1080}, {1600, 900}, {1280, 720}};
    F.level = clamp(level, 0, 2);
    F.W = size[F.level][0];
    F.H = size[F.level][1];
    F.bandh = F.H / BANDS;
}
int render_quality() { return F.level; }

void render_init() {
    F.colour = (u32 *)mem_alloc((OUT_W + 16) * (OUT_H + 2) * 4);
    F.depth = (float *)mem_alloc((OUT_W + 16) * (OUT_H + 2) * 4);
    F.out = (u32 *)mem_alloc((OUT_W + 16) * OUT_H * 4);
    F.shadow = (float *)mem_alloc((SHADOW + 8) * (SHADOW + 1) * 4);
    F.draws = (DrawCmd *)mem_alloc(MAX_DRAWS * sizeof(DrawCmd));
    F.order = (int *)mem_alloc(MAX_DRAWS * sizeof(int));
    F.sprites = (Sprite *)mem_alloc(MAX_SPRITES * sizeof(Sprite));
    F.ui = (UiCmd *)mem_alloc(MAX_UI * sizeof(UiCmd));
    render_quality(0);
}

void frame_begin(const Camera &cam) {
    F.cam = cam;
    F.inv = cam.basis();
    F.fy = F.H / 2 / tanf(cam.fov / 2);
    F.fx = F.fy;
    F.nd = F.nsp = F.nui = 0;
    // Shadow box: 60 m across, centred a little ahead of the player, snapped to texels.
    F.sd = g_env.sun_dir;
    F.su = unit(cross({0, 1, 0}, F.sd));
    F.sv = cross(F.sd, F.su);
    v3 ahead = F.inv.z * -1;
    v3 c = cam.pos + unit({ahead.x, 0, ahead.z}) * 18;
    float texel = 60.f / SHADOW;
    float cu = floorf(dot(c, F.su) / texel) * texel, cv = floorf(dot(c, F.sv) / texel) * texel;
    F.so = {SHADOW / 2 - cu / texel, SHADOW / 2 - cv / texel, dot(c, F.sd)};
    F.su = F.su * (1 / texel);
    F.sv = F.sv * (1 / texel);
}
static void push_draw(const Mesh *m, const xf &t, const Look &l, bool baked, bool shadow) {
    if (F.nd >= MAX_DRAWS) return;
    DrawCmd &d = F.draws[F.nd];
    d = {m, t, l, baked, shadow, 0};
    float r = m->radius;
    if (!baked) r *= sqrtf(max(dot(t.x, t.x), max(dot(t.y, t.y), dot(t.z, t.z))));
    d.key = len(t(m->centre) - F.cam.pos) - r;
    F.nd++;
}
void draw(const Mesh *m, const xf &t, const Look &l, bool shadow) { push_draw(m, t, l, false, shadow); }
void draw_static(const Mesh *m, const Look &l, bool shadow) { push_draw(m, identity(), l, true, shadow); }
void sprite(const Sprite &s) { if (F.nsp < MAX_SPRITES) F.sprites[F.nsp++] = s; }

// ---------------------------------------------------------------- geometry

template <class T> static T *grow(T *&p, int &n, int &cap, int first) {
    if (n == cap) p = (T *)mem_grow(p, (cap = cap ? cap * 2 : first) * sizeof(T));
    return &p[n++];
}
static void refer(Refs &r, u32 id) { *grow(r.r, r.n, r.cap, 512) = id; }

struct ClipV { float x, y, w, a[NVAR - 1]; }; // x, y in units of w: inside when |x| <= w

static void setup_tri(Local &L, int thread, const ClipV *p, const Look *look) {
    float sx[3], sy[3], iw[3];
    int X[3], Y[3];
    for (int i = 0; i < 3; i++) {
        iw[i] = 1 / p[i].w;
        sx[i] = (p[i].x * iw[i] * 0.5f + 0.5f) * F.W;
        sy[i] = (0.5f - p[i].y * iw[i] * 0.5f) * F.H;
        X[i] = clamp((int)lrintf(sx[i] * 16), 0, F.W * 16);
        Y[i] = clamp((int)lrintf(sy[i] * 16), 0, F.H * 16);
    }
    int area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (area >= 0) return; // back face or empty (y is flipped)
    int x0 = min(X[0], min(X[1], X[2])) >> 4, x1 = max(X[0], max(X[1], X[2])) >> 4;
    int y0 = min(Y[0], min(Y[1], Y[2])) >> 4, y1 = max(Y[0], max(Y[1], Y[2])) >> 4;
    x1 = min(x1, F.W - 1);
    y1 = min(y1, F.H - 1);
    if (x0 > x1 || y0 > y1) return;
    int id = L.nt;
    Tri &t = *grow(L.tri, L.nt, L.ct, 4096);
    t.x0 = x0; t.x1 = x1; t.y0 = y0; t.y1 = y1;
    t.look = look;
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3;
        int a = Y[j] - Y[i], b = X[i] - X[j]; // inside is >= 0 for this winding
        bool top_left = a > 0 || (a == 0 && b > 0);
        t.a[i] = a * 16;
        t.b[i] = b * 16;
        t.c[i] = a * (8 - X[i]) + b * (8 - Y[i]) - (top_left ? 0 : 1);
    }
    // Attribute planes from the snapped positions, relative to pixel (0, 0)'s centre.
    float ax = (X[1] - X[0]) / 16.f, ay = (Y[1] - Y[0]) / 16.f, bx = (X[2] - X[0]) / 16.f, by = (Y[2] - Y[0]) / 16.f;
    float inv = 256.f / area, ox = 0.5f - X[0] / 16.f, oy = 0.5f - Y[0] / 16.f;
    for (int k = 0; k < NVAR; k++) {
        float v0 = k ? p[0].a[k - 1] * iw[0] : iw[0], v1 = k ? p[1].a[k - 1] * iw[1] : iw[1], v2 = k ? p[2].a[k - 1] * iw[2] : iw[2];
        float d1 = v1 - v0, d2 = v2 - v0;
        t.dx[k] = (d1 * by - d2 * ay) * inv;
        t.dy[k] = (d2 * ax - d1 * bx) * inv;
        t.base[k] = v0 + t.dx[k] * ox + t.dy[k] * oy;
    }
    for (int b = y0 / F.bandh; b <= y1 / F.bandh; b++) refer(L.band[b], (u32)thread << 24 | id);
}

static int clip(ClipV *in, int n, ClipV *out, int plane) {
    auto side = [&](const ClipV &v) {
        switch (plane) {
        case 0: return v.w - 0.08f;
        case 1: return v.w - v.x;
        case 2: return v.w + v.x;
        case 3: return v.w - v.y;
        default: return v.w + v.y;
        }
    };
    int m = 0;
    for (int i = 0; i < n; i++) {
        const ClipV &a = in[i], &b = in[(i + 1) % n];
        float da = side(a), db = side(b);
        if (da >= 0) out[m++] = a;
        if ((da >= 0) != (db >= 0)) {
            float t = da / (da - db);
            ClipV &o = out[m++];
            o.x = lerp(a.x, b.x, t);
            o.y = lerp(a.y, b.y, t);
            o.w = lerp(a.w, b.w, t);
            for (int k = 0; k < NVAR - 1; k++) o.a[k] = lerp(a.a[k], b.a[k], t);
        }
    }
    return m;
}

static void setup_shadow(Local &L, int thread, const v3 *q) {
    int X[3], Y[3];
    for (int i = 0; i < 3; i++) {
        if (q[i].x < -900 || q[i].x > 2 * SHADOW || q[i].y < -900 || q[i].y > 2 * SHADOW) return;
        X[i] = (int)lrintf(q[i].x * 8);
        Y[i] = (int)lrintf(q[i].y * 8);
    }
    int area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (area <= 0) return; // faces away from the sun
    int x0 = max(0, min(X[0], min(X[1], X[2])) >> 3), x1 = min(SHADOW - 1, max(X[0], max(X[1], X[2])) >> 3);
    int y0 = max(0, min(Y[0], min(Y[1], Y[2])) >> 3), y1 = min(SHADOW - 1, max(Y[0], max(Y[1], Y[2])) >> 3);
    if (x0 > x1 || y0 > y1) return;
    int id = L.ns;
    ShadowTri &t = *grow(L.st, L.ns, L.cs, 4096);
    t.x0 = x0; t.x1 = x1; t.y0 = y0; t.y1 = y1;
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3, a = Y[i] - Y[j], b = X[j] - X[i];
        t.a[i] = a * 8;
        t.b[i] = b * 8;
        t.c[i] = a * (4 - X[i]) + b * (4 - Y[i]);
    }
    float ax = (X[1] - X[0]) / 8.f, ay = (Y[1] - Y[0]) / 8.f, bx = (X[2] - X[0]) / 8.f, by = (Y[2] - Y[0]) / 8.f;
    float inv = 64.f / area, d1 = q[1].z - q[0].z, d2 = q[2].z - q[0].z;
    t.zx = (d1 * by - d2 * ay) * inv;
    t.zy = (d2 * ax - d1 * bx) * inv;
    t.z = q[0].z + t.zx * (0.5f - X[0] / 8.f) + t.zy * (0.5f - Y[0] / 8.f);
    for (int b = y0 / (SHADOW / SHADOW_BANDS); b <= y1 / (SHADOW / SHADOW_BANDS); b++) refer(L.sband[b], (u32)thread << 24 | id);
}

constexpr int GEO_BATCH = 24;
static void geometry_job(void *, int batch, int thread) {
    Local &L = F.local[thread];
    ClipV cv[4096];
    v3 sv[4096];
    float ty = tanf(F.cam.fov / 2), tx = ty * OUT_W / OUT_H;
    float nx = 1 / sqrtf(1 + tx * tx), ny = 1 / sqrtf(1 + ty * ty);
    for (int o = batch * GEO_BATCH; o < min(F.nd, (batch + 1) * GEO_BATCH); o++) {
        const DrawCmd &d = F.draws[F.order[o]];
        const Mesh &m = *d.mesh;
        float s = d.baked ? 1 : sqrtf(max(dot(d.t.x, d.t.x), max(dot(d.t.y, d.t.y), dot(d.t.z, d.t.z))));
        v3 c = d.t(m.centre), rel = c - F.cam.pos;
        float r = m.radius * s;
        v3 q = {dot(rel, F.inv.x), dot(rel, F.inv.y), -dot(rel, F.inv.z)};
        bool visible = q.z > -r && (fabsf(q.x) - q.z * tx) * nx < r && (fabsf(q.y) - q.z * ty) * ny < r && m.nv <= 4096;
        float smx = dot(c, F.su) + F.so.x, smy = dot(c, F.sv) + F.so.y, sr = r * SHADOW / 60;
        bool shade = d.shadow && smx > -sr && smx < SHADOW + sr && smy > -sr && smy < SHADOW + sr && m.nv <= 4096;

        if (shade) {
            for (int i = 0; i < m.nv; i++) {
                v3 p = d.baked ? m.v[i].p : d.t(m.v[i].p);
                sv[i] = {dot(p, F.su) + F.so.x, dot(p, F.sv) + F.so.y, dot(p, F.sd) - F.so.z};
            }
            for (int i = 0; i < m.nt; i++) {
                v3 t[3] = {sv[m.idx[i * 3]], sv[m.idx[i * 3 + 1]], sv[m.idx[i * 3 + 2]]};
                setup_shadow(L, thread, t);
            }
        }
        if (!visible) continue;
        // Normals need the cofactor matrix when parts are squashed.
        v3 cx = cross(d.t.y, d.t.z), cy = cross(d.t.z, d.t.x), cz = cross(d.t.x, d.t.y);
        v3 view_x = F.inv.x * (1 / tx), view_y = F.inv.y * (1 / ty);
        for (int i = 0; i < m.nv; i++) {
            const Vert &v = m.v[i];
            v3 p = d.baked ? v.p : d.t(v.p);
            v3 n = d.baked ? v.n : unit(cx * v.n.x + cy * v.n.y + cz * v.n.z);
            v3 e = p - F.cam.pos;
            ClipV &k = cv[i];
            k.x = dot(e, view_x);
            k.y = dot(e, view_y);
            k.w = -dot(e, F.inv.z);
            k.a[0] = v.u;
            k.a[1] = v.v;
            v3 a = d.baked ? v.amb : ambient_at(c, n);
            k.a[2] = a.x;
            k.a[3] = a.y;
            k.a[4] = a.z;
            k.a[5] = max(0.f, dot(n, F.sd));
        }
        for (int i = 0; i < m.nt; i++) {
            const ClipV *t[3] = {&cv[m.idx[i * 3]], &cv[m.idx[i * 3 + 1]], &cv[m.idx[i * 3 + 2]]};
            int all = 31, any = 0;
            for (const ClipV *v : t) {
                int code = (v->w < 0.08f) | (v->x > v->w) << 1 | (v->x < -v->w) << 2 | (v->y > v->w) << 3 | (v->y < -v->w) << 4;
                all &= code;
                any |= code;
            }
            if (all) continue;
            ClipV poly[2][10] = {{*t[0], *t[1], *t[2]}};
            int n = 3, cur = 0;
            for (int p = 0; p < 5 && n >= 3; p++)
                if (any >> p & 1) { n = clip(poly[cur], n, poly[!cur], p); cur = !cur; }
            for (int j = 2; j < n; j++) {
                ClipV f[3] = {poly[cur][0], poly[cur][j - 1], poly[cur][j]};
                setup_tri(L, thread, f, &d.look);
            }
        }
    }
}

// ---------------------------------------------------------------- shadow map

static const __m256i LANES = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);

static void shadow_job(void *, int band, int) {
    const int h = SHADOW / SHADOW_BANDS, y0 = band * h, y1 = y0 + h;
    __m256 far_ = _mm256_set1_ps(-1e9f);
    for (int y = y0; y < y1; y++) for (int x = 0; x < SHADOW; x += 8) _mm256_storeu_ps(F.shadow + y * SHADOW + x, far_);
    for (int l = 0; l < J.threads; l++) {
        const Refs &R = F.local[l].sband[band];
        for (int i = 0; i < R.n; i++) {
            const ShadowTri &t = F.local[R.r[i] >> 24].st[R.r[i] & 0xffffff];
            int xs = t.x0 & ~7;
            __m256i step[3];
            for (int k = 0; k < 3; k++) step[k] = _mm256_mullo_epi32(_mm256_set1_epi32(t.a[k]), LANES);
            __m256 zs = _mm256_mul_ps(_mm256_set1_ps(t.zx), _mm256_cvtepi32_ps(LANES));
            for (int y = max(y0, t.y0); y <= min(y1 - 1, t.y1); y++) {
                float *row = F.shadow + y * SHADOW;
                for (int x = xs; x <= t.x1; x += 8) {
                    __m256i e = _mm256_or_si256(_mm256_or_si256(
                        _mm256_add_epi32(_mm256_set1_epi32(t.c[0] + t.a[0] * x + t.b[0] * y), step[0]),
                        _mm256_add_epi32(_mm256_set1_epi32(t.c[1] + t.a[1] * x + t.b[1] * y), step[1])),
                        _mm256_add_epi32(_mm256_set1_epi32(t.c[2] + t.a[2] * x + t.b[2] * y), step[2]));
                    __m256 in = _mm256_castsi256_ps(_mm256_cmpgt_epi32(e, _mm256_set1_epi32(-1)));
                    if (!_mm256_movemask_ps(in)) continue;
                    __m256 z = _mm256_add_ps(_mm256_set1_ps(t.z + t.zx * x + t.zy * y), zs);
                    __m256 old = _mm256_loadu_ps(row + x);
                    _mm256_storeu_ps(row + x, _mm256_blendv_ps(old, _mm256_max_ps(old, z), in));
                }
            }
        }
    }
}

// ---------------------------------------------------------------- colour

typedef __m256 F8;
typedef __m256i I8;
static inline F8 f8(float v) { return _mm256_set1_ps(v); }
static inline I8 i8(int v) { return _mm256_set1_epi32(v); }
static inline F8 mad(F8 a, F8 b, F8 c) { return _mm256_fmadd_ps(a, b, c); }

/** Linear light to display: filmic curve, then gamma 2.0. Returns packed RGBA. */
static inline I8 tonemap(F8 r, F8 g, F8 b) {
    auto one = [](F8 x) {
        x = _mm256_max_ps(x, _mm256_setzero_ps());
        F8 n = _mm256_mul_ps(x, mad(x, f8(2.51f), f8(0.03f)));
        F8 d = mad(x, mad(x, f8(2.43f), f8(0.59f)), f8(0.14f));
        return _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_sqrt_ps(_mm256_min_ps(_mm256_div_ps(n, d), f8(1))), f8(255)));
    };
    return _mm256_or_si256(_mm256_or_si256(one(r), _mm256_slli_epi32(one(g), 8)),
                           _mm256_or_si256(_mm256_slli_epi32(one(b), 16), i8((int)0xff000000)));
}

static inline void sample(const Tex *t, int level, F8 u, F8 v, F8 &r, F8 &g, F8 &b) {
    int w = max(1, t->w >> level), h = max(1, t->h >> level);
    const int *px = (const int *)t->mip[level];
    F8 x = mad(u, f8((float)w), f8(-0.5f)), y = mad(v, f8((float)h), f8(-0.5f));
    F8 fx = _mm256_floor_ps(x), fy = _mm256_floor_ps(y);
    I8 x0 = _mm256_and_si256(_mm256_cvtps_epi32(fx), i8(w - 1)), y0 = _mm256_and_si256(_mm256_cvtps_epi32(fy), i8(h - 1));
    I8 x1 = _mm256_and_si256(_mm256_add_epi32(x0, i8(1)), i8(w - 1)), y1 = _mm256_and_si256(_mm256_add_epi32(y0, i8(1)), i8(h - 1));
    I8 r0 = _mm256_mullo_epi32(y0, i8(w)), r1 = _mm256_mullo_epi32(y1, i8(w));
    I8 c[4] = {_mm256_i32gather_epi32(px, _mm256_add_epi32(r0, x0), 4), _mm256_i32gather_epi32(px, _mm256_add_epi32(r0, x1), 4),
               _mm256_i32gather_epi32(px, _mm256_add_epi32(r1, x0), 4), _mm256_i32gather_epi32(px, _mm256_add_epi32(r1, x1), 4)};
    fx = _mm256_sub_ps(x, fx);
    fy = _mm256_sub_ps(y, fy);
    auto channel = [&](int shift) {
        F8 k[4];
        for (int i = 0; i < 4; i++) k[i] = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(c[i], shift), i8(255)));
        F8 a = mad(_mm256_sub_ps(k[1], k[0]), fx, k[0]), e = mad(_mm256_sub_ps(k[3], k[2]), fx, k[2]);
        F8 o = _mm256_mul_ps(mad(_mm256_sub_ps(e, a), fy, a), f8(1 / 255.f));
        return _mm256_mul_ps(o, o);
    };
    r = channel(0);
    g = channel(8);
    b = channel(16);
}

/** Fraction of sunlight reaching each point, 2x2 filtered. */
static inline F8 sunlit(F8 px, F8 py, F8 w) {
    // World position is camera + ray * w; fold that straight into shadow space.
    const v3 R = F.inv.x * (1 / F.fx), U = F.inv.y * (-1 / F.fy), B = F.inv.z * -1;
    auto axis = [&](v3 k, float o) {
        F8 d = mad(px, f8(dot(R, k)), mad(py, f8(dot(U, k)), f8(dot(B, k))));
        return mad(d, w, f8(dot(F.cam.pos, k) + o));
    };
    F8 x = _mm256_sub_ps(axis(F.su, F.so.x), f8(0.5f)), y = _mm256_sub_ps(axis(F.sv, F.so.y), f8(0.5f));
    F8 z = _mm256_add_ps(axis(F.sd, -F.so.z), f8(0.09f));
    F8 fx = _mm256_floor_ps(x), fy = _mm256_floor_ps(y);
    F8 inside = _mm256_and_ps(_mm256_and_ps(_mm256_cmp_ps(fx, f8(0), _CMP_GE_OQ), _mm256_cmp_ps(fx, f8(SHADOW - 2), _CMP_LE_OQ)),
                              _mm256_and_ps(_mm256_cmp_ps(fy, f8(0), _CMP_GE_OQ), _mm256_cmp_ps(fy, f8(SHADOW - 2), _CMP_LE_OQ)));
    if (!_mm256_movemask_ps(inside)) return f8(1);
    I8 at = _mm256_add_epi32(_mm256_mullo_epi32(_mm256_cvtps_epi32(fy), i8(SHADOW)), _mm256_cvtps_epi32(fx));
    at = _mm256_and_si256(at, _mm256_castps_si256(inside));
    auto tap = [&](int o) {
        F8 s = _mm256_i32gather_ps(F.shadow, _mm256_add_epi32(at, i8(o)), 4);
        return _mm256_and_ps(_mm256_cmp_ps(s, z, _CMP_LE_OQ), f8(1));
    };
    F8 a = tap(0), b = tap(1), c = tap(SHADOW), d = tap(SHADOW + 1);
    fx = _mm256_sub_ps(x, fx);
    fy = _mm256_sub_ps(y, fy);
    a = mad(_mm256_sub_ps(b, a), fx, a);
    c = mad(_mm256_sub_ps(d, c), fx, c);
    return _mm256_blendv_ps(f8(1), mad(_mm256_sub_ps(c, a), fy, a), inside);
}

static void fill_tri(const Tri &t, int band0, int band1) {
    const Look &L = *t.look;
    const Tex *tex = L.tex;
    const v3 col = L.colour, sun = g_env.sun, fog = g_env.fog;
    const float fog_k = 1 / (g_env.fog_far - g_env.fog_near);
    I8 step[3];
    for (int k = 0; k < 3; k++) step[k] = _mm256_mullo_epi32(i8(t.a[k]), LANES);
    F8 lanes = _mm256_cvtepi32_ps(LANES), vs[NVAR];
    for (int k = 0; k < NVAR; k++) vs[k] = _mm256_mul_ps(f8(t.dx[k]), lanes);
    bool unlit = L.glow >= 1;

    for (int y = max(band0, t.y0); y <= min(band1 - 1, t.y1); y++) {
        // Solve the span so large triangles don't walk their whole bounding box.
        float lo = (float)t.x0, hi = (float)t.x1;
        for (int k = 0; k < 3; k++) {
            float e = (float)t.c[k] + (float)t.b[k] * y;
            if (t.a[k] > 0) lo = max(lo, -e / t.a[k] - 1);
            else if (t.a[k] < 0) hi = min(hi, -e / t.a[k] + 1);
            else if (e < 0) hi = -1;
        }
        if (lo > hi) continue;
        u32 *crow = F.colour + y * OUT_W;
        float *zrow = F.depth + y * OUT_W;
        for (int x = (int)lo & ~7; x <= (int)hi; x += 8) {
            I8 e = _mm256_or_si256(_mm256_or_si256(
                _mm256_add_epi32(i8(t.c[0] + t.a[0] * x + t.b[0] * y), step[0]),
                _mm256_add_epi32(i8(t.c[1] + t.a[1] * x + t.b[1] * y), step[1])),
                _mm256_add_epi32(i8(t.c[2] + t.a[2] * x + t.b[2] * y), step[2]));
            F8 in = _mm256_castsi256_ps(_mm256_cmpgt_epi32(e, i8(-1)));
            F8 iw = _mm256_add_ps(f8(t.base[0] + t.dx[0] * x + t.dy[0] * y), vs[0]);
            F8 old = _mm256_loadu_ps(zrow + x);
            in = _mm256_and_ps(in, _mm256_cmp_ps(iw, old, _CMP_GT_OQ));
            int live = _mm256_movemask_ps(in);
            if (!live) continue;
            _mm256_storeu_ps(zrow + x, _mm256_blendv_ps(old, iw, in));
            F8 w = _mm256_div_ps(f8(1), iw);
            auto var = [&](int k) { return _mm256_mul_ps(_mm256_add_ps(f8(t.base[k] + t.dx[k] * x + t.dy[k] * y), vs[k]), w); };
            F8 r = f8(col.x), g = f8(col.y), b = f8(col.z);
            if (tex) {
                F8 u = var(1), v = var(2), tr, tg, tb;
                int mid = __builtin_ctz(live);
                float wm = ((float *)&w)[mid], um = ((float *)&u)[mid], vm = ((float *)&v)[mid];
                float ux = (t.dx[1] - um * t.dx[0]) * wm * tex->w, vx = (t.dx[2] - vm * t.dx[0]) * wm * tex->h;
                float uy = (t.dy[1] - um * t.dy[0]) * wm * tex->w, vy = (t.dy[2] - vm * t.dy[0]) * wm * tex->h;
                float a = ux * ux + vx * vx, c = uy * uy + vy * vy;
                float area = sqrtf(a * c) * 0.7f + max(a, c) * 0.08f; // between sharp and shimmering
                union { float f; int i; } bits = {max(area, 1.f)};
                int level = min((((bits.i >> 23) - 127) + 1) / 2, tex->levels - 1);
                sample(tex, level, u, v, tr, tg, tb);
                r = _mm256_mul_ps(r, tr);
                g = _mm256_mul_ps(g, tg);
                b = _mm256_mul_ps(b, tb);
            }
            if (!unlit) {
                F8 s = var(6);
                if (_mm256_movemask_ps(_mm256_and_ps(in, _mm256_cmp_ps(s, f8(0.004f), _CMP_GT_OQ)))) {
                    F8 px = _mm256_add_ps(f8(x + 0.5f - F.W * 0.5f), lanes), py = f8(y + 0.5f - F.H * 0.5f);
                    s = _mm256_mul_ps(s, sunlit(px, py, w));
                }
                r = _mm256_mul_ps(r, mad(s, f8(sun.x), _mm256_add_ps(var(3), f8(L.glow))));
                g = _mm256_mul_ps(g, mad(s, f8(sun.y), _mm256_add_ps(var(4), f8(L.glow))));
                b = _mm256_mul_ps(b, mad(s, f8(sun.z), _mm256_add_ps(var(5), f8(L.glow))));
                F8 f = _mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(_mm256_sub_ps(w, f8(g_env.fog_near)), f8(fog_k)), f8(0)), f8(0.92f));
                r = mad(_mm256_sub_ps(f8(fog.x), r), f, r);
                g = mad(_mm256_sub_ps(f8(fog.y), g), f, g);
                b = mad(_mm256_sub_ps(f8(fog.z), b), f, b);
            }
            _mm256_maskstore_epi32((int *)crow + x, _mm256_castps_si256(in), tonemap(r, g, b));
        }
    }
}

static v3 sky_colour(v3 n) {
    auto step = [](float a, float b, float x) { return smooth(clamp((x - a) / (b - a), 0.f, 1.f)); };
    float h = max(n.y, 0.f);
    v3 c = mix({0.92f, 0.33f, 0.12f}, {0.52f, 0.13f, 0.16f}, step(0, 0.16f, h));
    c = mix(c, {0.045f, 0.04f, 0.16f}, step(0.1f, 0.55f, h));
    float s = max(0.f, dot(n, g_env.sun_dir * 0 + unit({0.93f, 0.13f, 0.34f})));
    float s2 = s * s, s4 = s2 * s2, s16 = s4 * s4 * s4 * s4;
    c += v3{0.9f, 0.36f, 0.1f} * (s16 * 0.7f);
    float band = sinf(n.y * 70 + sinf(n.x * 5 + n.z * 3) * 2) * step(0.02f, 0.1f, h) * step(0.42f, 0.16f, h);
    return c + v3{0.12f, 0.035f, 0.015f} * step(0.4f, 1, band);
}

static void fill_sky(int y0, int y1) {
    constexpr int CELL = 32;
    const int rows = 4;
    float r[2][OUT_W / CELL + 2], g[2][OUT_W / CELL + 2], b[2][OUT_W / CELL + 2];
    for (int y = y0; y < y1; y += rows) {
        bool any = false;
        for (int q = y; q < min(y + rows, y1) && !any; q++)
            for (int x = 0; x < F.W && !any; x += 8)
                any = _mm256_movemask_ps(_mm256_cmp_ps(_mm256_loadu_ps(F.depth + q * OUT_W + x), _mm256_setzero_ps(), _CMP_EQ_OQ));
        if (!any) continue;
        for (int e = 0; e < 2; e++)
            for (int i = 0; i <= F.W / CELL + 1; i++) {
                v3 d = unit(F.inv.x * ((i * CELL - F.W * 0.5f) / F.fx) + F.inv.y * ((F.H * 0.5f - (y + e * rows)) / F.fy) - F.inv.z);
                v3 c = sky_colour(d);
                r[e][i] = c.x; g[e][i] = c.y; b[e][i] = c.z;
            }
        for (int q = y; q < min(y + rows, y1); q++) {
            float k = (float)(q - y) / rows;
            for (int x = 0; x < F.W; x += 8) {
                I8 mask = _mm256_castps_si256(_mm256_cmp_ps(_mm256_loadu_ps(F.depth + q * OUT_W + x), _mm256_setzero_ps(), _CMP_EQ_OQ));
                if (_mm256_testz_si256(mask, mask)) continue;
                int i = x / CELL;
                F8 t = _mm256_mul_ps(_mm256_add_ps(f8((float)(x % CELL)), _mm256_cvtepi32_ps(LANES)), f8(1.f / CELL));
                auto ch = [&](float (*c)[OUT_W / CELL + 2]) {
                    float a = lerp(c[0][i], c[1][i], k), e = lerp(c[0][i + 1], c[1][i + 1], k);
                    return mad(f8(e - a), t, f8(a));
                };
                _mm256_maskstore_epi32((int *)F.colour + q * OUT_W + x, mask, tonemap(ch(r), ch(g), ch(b)));
            }
        }
    }
}

static inline I8 blend(I8 dst, F8 r, F8 g, F8 b, F8 a) {
    // r, g, b premultiplied 0..255; a is coverage 0..1
    F8 keep = _mm256_sub_ps(f8(1), a);
    auto ch = [&](int s, F8 c) {
        F8 d = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(dst, s), i8(255)));
        return _mm256_slli_epi32(_mm256_cvtps_epi32(_mm256_min_ps(mad(d, keep, c), f8(255))), s);
    };
    return _mm256_or_si256(_mm256_or_si256(ch(0, r), ch(8, g)), _mm256_or_si256(ch(16, b), i8((int)0xff000000)));
}

static void fill_sprite(const Sprite &s, int y0, int y1) {
    v3 e = s.p - F.cam.pos;
    float w = -dot(e, F.inv.z);
    if (w < 0.15f) return;
    float cx = F.W * 0.5f + dot(e, F.inv.x) / w * F.fx, cy = F.H * 0.5f - dot(e, F.inv.y) / w * F.fy;
    float r = s.size * 0.5f / w * F.fx;
    if (r < 0.6f) r = 0.6f;
    int ya = max(y0, (int)ceilf(cy - r)), yb = min(y1 - 1, (int)floorf(cy + r));
    int xa = max(0, (int)floorf(cx - r)), xb = min(F.W - 1, (int)ceilf(cx + r));
    if (ya > yb || xa > xb) return;
    F8 z = f8(1 / w * 1.01f), inv = f8(1 / r);
    v3 c = s.colour * 255.f;
    for (int y = ya; y <= yb; y++) {
        F8 dy = f8((y + 0.5f - cy) / r);
        dy = _mm256_mul_ps(dy, dy);
        for (int x = xa & ~7; x <= xb; x += 8) {
            F8 dx = _mm256_mul_ps(_mm256_add_ps(f8(x + 0.5f - cx), _mm256_cvtepi32_ps(LANES)), inv);
            F8 k = _mm256_max_ps(_mm256_sub_ps(f8(1), mad(dx, dx, dy)), _mm256_setzero_ps());
            F8 on = _mm256_and_ps(_mm256_cmp_ps(k, _mm256_setzero_ps(), _CMP_GT_OQ), _mm256_cmp_ps(_mm256_loadu_ps(F.depth + y * OUT_W + x), z, _CMP_LT_OQ));
            if (!_mm256_movemask_ps(on)) continue;
            F8 a = _mm256_mul_ps(_mm256_mul_ps(k, k), f8(s.alpha));
            I8 *at = (I8 *)(F.colour + y * OUT_W + x), old = _mm256_loadu_si256(at), now;
            if (s.kind == SPR_SMOKE) now = blend(old, _mm256_mul_ps(a, f8(c.x)), _mm256_mul_ps(a, f8(c.y)), _mm256_mul_ps(a, f8(c.z)), a);
            else {
                F8 k4 = _mm256_mul_ps(_mm256_mul_ps(k, k), _mm256_mul_ps(k, k));
                F8 core = _mm256_mul_ps(_mm256_mul_ps(k4, f8(s.kind == SPR_FIRE ? 230.f : 150.f)), f8(s.alpha));
                now = blend(old, mad(a, f8(c.x), core), mad(a, f8(c.y), core), mad(a, f8(c.z), _mm256_mul_ps(core, f8(0.8f))), _mm256_setzero_ps());
            }
            _mm256_maskstore_epi32((int *)at, _mm256_castps_si256(on), now);
        }
    }
}

static void colour_job(void *, int band, int) {
    int y0 = band * F.bandh, y1 = y0 + F.bandh;
    memset(F.depth + y0 * OUT_W, 0, (size_t)(y1 - y0) * OUT_W * 4);
    // Batches were taken in near-to-far order, so interleaving threads keeps that roughly true.
    int at[MAX_THREADS] = {};
    for (bool more = true; more;) {
        more = false;
        for (int l = 0; l < J.threads; l++) {
            const Refs &R = F.local[l].band[band];
            for (int n = 0; n < 64 && at[l] < R.n; n++, at[l]++) fill_tri(F.local[R.r[at[l]] >> 24].tri[R.r[at[l]] & 0xffffff], y0, y1);
            more |= at[l] < R.n;
        }
    }
    fill_sky(y0, y1);
    for (int i = 0; i < F.nsp; i++) fill_sprite(F.sprites[i], y0, y1);
}

// ---------------------------------------------------------------- fonts
// font.bin: for each font { u16 line, ascent } then 95 { u16 x, y, w, h; s16 left, top; u16 advance, pad },
// then an 8-bit coverage atlas. Built by tools/bake-font.mjs.

extern "C" const u8 font_data[];
extern "C" const u8 font_data_end[];
struct Glyph { u16 x, y, w, h; int16_t left, top; u16 advance, pad; };
constexpr int ATLAS_W = 2048;
static const Glyph *glyphs(int f) { return (const Glyph *)(font_data + f * 95 * sizeof(Glyph)); }
static const u8 *atlas() { return font_data + FONT_COUNT * 95 * sizeof(Glyph); }

float ui_width(Font f, const char *s) {
    float w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += glyphs(f)[*s - 32].advance / 16.f;
    return w;
}
void font_blit(Font f, u32 *dst, int w, int h, int x, int baseline, const char *s, u32 colour) {
    float pen = (float)x, alpha = (colour >> 24) / 255.f;
    for (; *s; s++) {
        const Glyph &g = glyphs(f)[*s - 32];
        for (int j = 0; j < g.h; j++)
            for (int i = 0; i < g.w; i++) {
                int px = (int)pen + g.left + i, py = baseline - g.top + j;
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                float a = atlas()[(g.y + j) * ATLAS_W + g.x + i] / 255.f * alpha;
                u32 d = dst[py * w + px], o = 0xff000000;
                const int src[3] = {(int)(colour >> 16 & 255), (int)(colour >> 8 & 255), (int)(colour & 255)};
                for (int c = 0; c < 3; c++) o |= (u32)lerp((float)(d >> (c * 8) & 255), (float)src[c], a) << (c * 8);
                dst[py * w + px] = o;
            }
        pen += g.advance / 16.f;
    }
}

// ---------------------------------------------------------------- overlay

static void push_ui(const UiCmd &c) { if (F.nui < MAX_UI) F.ui[F.nui++] = c; }
void ui_rect(float x, float y, float w, float h, u32 c, float skew) { push_ui({UiCmd::RECT, 0, 0, x, y, w, h, skew, c}); }
void ui_ring(float x, float y, float r, float t, u32 c) { push_ui({UiCmd::RING, 0, 0, x, y, r, t, 0, c}); }
void ui_disc(float x, float y, float r, u32 c) { push_ui({UiCmd::DISC, 0, 0, x, y, r, 0, 0, c}); }
void ui_vignette(u32 c) { push_ui({UiCmd::VIGNETTE, 0, 0, 0, 0, 0, 0, 0, c}); }
void ui_shade(u32 c, float reach) { push_ui({UiCmd::SHADE, 0, 0, 0, 0, reach, 0, 0, c}); }
float ui_text(Font f, float x, float baseline, const char *s, u32 colour, Align a, bool shadow) {
    float w = ui_width(f, s);
    if (a == CENTRE) x -= w / 2;
    else if (a == RIGHT) x -= w;
    float drop = f == FONT_S ? 2 : f == FONT_M ? 3 : f == FONT_L ? 4 : 8;
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        float pen = floorf(x);
        for (const char *p = s; *p; p++) {
            if (*p < 32 || *p > 126) continue;
            const Glyph &g = glyphs(f)[*p - 32];
            if (g.w) {
                u32 c = pass ? colour : (((colour >> 24) * 200 / 255) << 24 | 0x1a1020);
                push_ui({UiCmd::GLYPH, (u8)f, (u8)(*p - 32), floorf(pen) + g.left, baseline - g.top + (pass ? 0 : drop), 0, 0, 0, c});
            }
            pen += g.advance / 16.f;
        }
    }
    return w;
}

static inline void put(u32 *d, int r, int g, int b, int a) { // a 0..256
    u32 o = *d;
    int k = 256 - a;
    *d = 0xff000000u | (((o & 255) * k + r * a) >> 8) | ((((o >> 8) & 255) * k + g * a) >> 8) << 8 | ((((o >> 16) & 255) * k + b * a) >> 8) << 16;
}

static void run_ui(const UiCmd &c, int y0, int y1) {
    int A = c.colour >> 24, R = c.colour >> 16 & 255, G = c.colour >> 8 & 255, B = c.colour & 255;
    A += A >> 7;
    switch (c.kind) {
    case UiCmd::RECT:
        for (int y = max(y0, (int)c.y); y < min(y1, (int)(c.y + c.h)); y++) {
            float off = c.k * (c.y + c.h - y - 0.5f), a = c.x + off, b = c.x + c.w + off;
            for (int x = max(0, (int)floorf(a)); x < min(OUT_W, (int)ceilf(b)); x++) {
                float cover = min(1.f, min(x + 1 - a, b - x));
                if (cover > 0) put(F.out + y * OUT_W + x, R, G, B, (int)(A * cover));
            }
        }
        break;
    case UiCmd::RING:
    case UiCmd::DISC: {
        float outer = c.w + (c.kind == UiCmd::RING ? c.h * 0.5f : 0) + 1;
        for (int y = max(y0, (int)(c.y - outer)); y < min(y1, (int)(c.y + outer) + 2); y++) {
            float dy = y + 0.5f - c.y;
            for (int x = max(0, (int)(c.x - outer)); x < min(OUT_W, (int)(c.x + outer) + 2); x++) {
                float d = sqrtf(dy * dy + (x + 0.5f - c.x) * (x + 0.5f - c.x));
                float cover = c.kind == UiCmd::DISC ? c.w - d + 0.5f : c.h * 0.5f - fabsf(d - c.w) + 0.5f;
                if (cover > 0) put(F.out + y * OUT_W + x, R, G, B, (int)(A * min(1.f, cover)));
            }
        }
        break;
    }
    case UiCmd::VIGNETTE:
    case UiCmd::SHADE:
        for (int y = y0; y < y1; y++) {
            float dy = (y - OUT_H * 0.5f) / (OUT_H * 0.5f);
            F8 vy = f8(dy * dy * 0.5f);
            for (int x = 0; x < OUT_W; x += 8) {
                F8 px = _mm256_add_ps(f8((float)x), _mm256_cvtepi32_ps(LANES)), a;
                if (c.kind == UiCmd::SHADE) a = _mm256_mul_ps(_mm256_sub_ps(f8(1), _mm256_mul_ps(px, f8(1 / c.w))), f8(1.7f));
                else {
                    F8 dx = _mm256_mul_ps(_mm256_sub_ps(px, f8(OUT_W * 0.5f)), f8(2.f / OUT_W));
                    a = mad(_mm256_mul_ps(dx, dx), f8(0.5f), _mm256_sub_ps(vy, f8(0.12f)));
                    a = _mm256_mul_ps(a, f8(1.35f));
                }
                a = _mm256_mul_ps(_mm256_min_ps(_mm256_max_ps(a, _mm256_setzero_ps()), f8(1)), f8(A / 256.f));
                I8 *at = (I8 *)(F.out + y * OUT_W + x);
                _mm256_storeu_si256(at, blend(_mm256_loadu_si256(at), _mm256_mul_ps(a, f8((float)R)), _mm256_mul_ps(a, f8((float)G)), _mm256_mul_ps(a, f8((float)B)), a));
            }
        }
        break;
    case UiCmd::GLYPH: {
        const Glyph &g = glyphs(c.font)[c.glyph];
        int gx = (int)c.x, gy = (int)c.y;
        for (int y = max(y0, gy); y < min(y1, gy + g.h); y++) {
            const u8 *src = atlas() + (g.y + y - gy) * ATLAS_W + g.x - gx;
            for (int x = max(0, gx); x < min(OUT_W, gx + g.w); x++)
                if (src[x]) put(F.out + y * OUT_W + x, R, G, B, (src[x] + 1) * A >> 8);
        }
        break;
    }
    }
}

// ---------------------------------------------------------------- resolve

/** Softens stair-steps: where neighbours differ sharply, average across the edge. */
static void resolve_native(int y0, int y1) {
    const I8 m = i8(0x00ff00ff), g = i8(0x0000ff00);
    for (int y = y0; y < y1; y++) {
        const u32 *c = F.colour + y * OUT_W, *n = y ? c - OUT_W : c, *s = y + 1 < OUT_H ? c + OUT_W : c;
        u32 *o = F.out + y * OUT_W;
        memcpy(o, c, 32);
        for (int x = 8; x < OUT_W - 8; x += 8) {
            I8 C = _mm256_loadu_si256((const I8 *)(c + x)), N = _mm256_loadu_si256((const I8 *)(n + x)), S = _mm256_loadu_si256((const I8 *)(s + x));
            I8 W = _mm256_loadu_si256((const I8 *)(c + x - 1)), E = _mm256_loadu_si256((const I8 *)(c + x + 1));
            // Contrast on the green channel is close enough to luminance.
            I8 hi = _mm256_max_epu8(_mm256_max_epu8(N, S), _mm256_max_epu8(W, E)), lo = _mm256_min_epu8(_mm256_min_epu8(N, S), _mm256_min_epu8(W, E));
            I8 contrast = _mm256_srli_epi32(_mm256_and_si256(_mm256_subs_epu8(_mm256_max_epu8(hi, C), _mm256_min_epu8(lo, C)), g), 8);
            I8 edge = _mm256_cmpgt_epi32(contrast, i8(34));
            if (_mm256_testz_si256(edge, edge)) { _mm256_storeu_si256((I8 *)(o + x), C); continue; }
            // Blend along the stronger gradient direction: (C*2 + two neighbours) / 4
            I8 v = _mm256_and_si256(_mm256_sub_epi8(_mm256_max_epu8(N, S), _mm256_min_epu8(N, S)), g);
            I8 h = _mm256_and_si256(_mm256_sub_epi8(_mm256_max_epu8(W, E), _mm256_min_epu8(W, E)), g);
            I8 vertical = _mm256_cmpgt_epi32(v, h);
            I8 A = _mm256_blendv_epi8(W, N, vertical), B = _mm256_blendv_epi8(E, S, vertical);
            I8 rb = _mm256_add_epi32(_mm256_slli_epi32(_mm256_and_si256(C, m), 1), _mm256_add_epi32(_mm256_and_si256(A, m), _mm256_and_si256(B, m)));
            I8 gg = _mm256_add_epi32(_mm256_slli_epi32(_mm256_and_si256(C, g), 1), _mm256_add_epi32(_mm256_and_si256(A, g), _mm256_and_si256(B, g)));
            I8 mixd = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(rb, 2), m), _mm256_and_si256(_mm256_srli_epi32(gg, 2), g));
            mixd = _mm256_or_si256(mixd, i8((int)0xff000000));
            _mm256_storeu_si256((I8 *)(o + x), _mm256_blendv_epi8(C, mixd, edge));
        }
        memcpy(o + OUT_W - 8, c + OUT_W - 8, 32);
    }
}

static void resolve_scaled(int y0, int y1) {
    float step = (float)F.W / OUT_W;
    for (int y = y0; y < y1; y++) {
        float sy = max(0.f, (y + 0.5f) * step - 0.5f);
        int iy = min((int)sy, F.H - 2);
        I8 fy = i8((int)((sy - iy) * 128));
        const int *a = (const int *)F.colour + iy * OUT_W, *b = a + OUT_W;
        for (int x = 0; x < OUT_W; x += 8) {
            F8 sx = _mm256_max_ps(mad(_mm256_add_ps(f8(x + 0.5f), _mm256_cvtepi32_ps(LANES)), f8(step), f8(-0.5f)), _mm256_setzero_ps());
            I8 ix = _mm256_min_epi32(_mm256_cvttps_epi32(sx), i8(F.W - 2));
            I8 fx = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_sub_ps(sx, _mm256_cvtepi32_ps(ix)), f8(128)));
            I8 p = _mm256_i32gather_epi32(a, ix, 4), q = _mm256_i32gather_epi32(a + 1, ix, 4), r = _mm256_i32gather_epi32(b, ix, 4), s = _mm256_i32gather_epi32(b + 1, ix, 4);
            I8 o = i8((int)0xff000000);
            for (int k = 0; k < 24; k += 8) {
                auto ch = [&](I8 c) { return _mm256_and_si256(_mm256_srli_epi32(c, k), i8(255)); };
                auto mixi = [](I8 u, I8 v, I8 f) { return _mm256_add_epi32(u, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(v, u), f), 7)); };
                o = _mm256_or_si256(o, _mm256_slli_epi32(mixi(mixi(ch(p), ch(q), fx), mixi(ch(r), ch(s), fx), fy), k));
            }
            _mm256_storeu_si256((I8 *)(F.out + y * OUT_W + x), o);
        }
    }
}

static void post_job(void *, int band, int) {
    int h = OUT_H / BANDS, y0 = band * h, y1 = y0 + h; // 24 rows: a multiple of the tiler's 8
    if (F.level) resolve_scaled(y0, y1);
    else resolve_native(y0, y1);
    for (int i = 0; i < F.nui; i++) run_ui(F.ui[i], y0, y1);
    if (F.present) F.present(F.out, y0, y1);
}

static int by_key(const void *a, const void *b) {
    float d = F.draws[*(const int *)a].key - F.draws[*(const int *)b].key;
    return d < 0 ? -1 : d > 0;
}
static int by_depth(const void *a, const void *b) {
    v3 p = ((const Sprite *)a)->p - F.cam.pos, q = ((const Sprite *)b)->p - F.cam.pos;
    float d = dot(q, q) - dot(p, p);
    return d < 0 ? -1 : d > 0;
}

void frame_end(void (*present)(const u32 *, int, int)) {
    F.present = present;
    for (int i = 0; i < F.nd; i++) F.order[i] = i;
    qsort(F.order, F.nd, sizeof(int), by_key);
    qsort(F.sprites, F.nsp, sizeof(Sprite), by_depth);
    for (int l = 0; l < J.threads; l++) {
        Local &L = F.local[l];
        L.nt = L.ns = 0;
        for (Refs &r : L.band) r.n = 0;
        for (Refs &r : L.sband) r.n = 0;
    }
    double t0 = clock_ms();
    jobs_run(geometry_job, nullptr, (F.nd + GEO_BATCH - 1) / GEO_BATCH);
    double t1 = clock_ms();
    jobs_run(shadow_job, nullptr, SHADOW_BANDS);
    double t2 = clock_ms();
    jobs_run(colour_job, nullptr, BANDS);
    double t3 = clock_ms();
    jobs_run(post_job, nullptr, BANDS);
    double t4 = clock_ms();
    g_stats = {0, F.nd, (float)(t1 - t0), (float)(t2 - t1), (float)(t3 - t2), (float)(t4 - t3)};
    for (int l = 0; l < J.threads; l++) g_stats.tris += F.local[l].nt;
}
