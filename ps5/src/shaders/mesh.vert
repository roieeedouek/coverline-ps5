#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(constant_id = 0) const bool SHADOW = false;
layout(location = 0) in vec3 in_p;
layout(location = 1) in vec4 in_n;
layout(location = 2) in vec4 in_t;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in uvec4 in_j;
layout(location = 5) in vec4 in_w;
layout(location = 0) out vec3 o_p;
layout(location = 1) out vec3 o_n;
layout(location = 2) out vec4 o_t;
layout(location = 3) out vec2 o_uv;
layout(location = 4) out vec4 o_now;
layout(location = 5) out vec4 o_was;
layout(location = 6) flat out uint o_draw;
layout(location = 7) out vec3 o_local;

vec3 row3(vec4 a, vec4 b, vec4 c, vec4 v) { return vec3(dot(a, v), dot(b, v), dot(c, v)); }
void skin(uint base, inout vec3 p, inout vec3 n, inout vec3 t) {
    vec4 r0 = vec4(0), r1 = vec4(0), r2 = vec4(0);
    for (int i = 0; i < 4; i++) {
        uint k = base + in_j[i] * 3;
        r0 += F.bones.r[k] * in_w[i]; r1 += F.bones.r[k + 1] * in_w[i]; r2 += F.bones.r[k + 2] * in_w[i];
    }
    p = row3(r0, r1, r2, vec4(p, 1)); n = row3(r0, r1, r2, vec4(n, 0)); t = row3(r0, r1, r2, vec4(t, 0));
}
void main() {
    Draw d = F.draws.d[gl_InstanceIndex];
    vec3 p = in_p, n = in_n.xyz, t = in_t.xyz, q = in_p, unused = vec3(0), unused2 = vec3(0);
    if (d.bones != 0) { skin(d.bones, p, n, t); if (!SHADOW) skin(d.prev_bones, q, unused, unused2); }
    vec3 w = row3(d.m[0], d.m[1], d.m[2], vec4(p, 1));
    o_draw = gl_InstanceIndex;
    o_uv = in_uv;
    if (SHADOW) { gl_Position = F.shadow[pc.a.x] * vec4(w, 1); return; }
    vec3 c0 = vec3(d.m[0].x, d.m[1].x, d.m[2].x), c1 = vec3(d.m[0].y, d.m[1].y, d.m[2].y), c2 = vec3(d.m[0].z, d.m[1].z, d.m[2].z);
    o_p = w;
    o_n = cross(c1, c2) * n.x + cross(c2, c0) * n.y + cross(c0, c1) * n.z;
    o_t = vec4(c0 * t.x + c1 * t.y + c2 * t.z, in_t.w);
    o_local = vec3(p.x * length(c0), p.y * length(c1), p.z * length(c2));
    o_now = F.vp_still * vec4(w, 1);
    o_was = F.prev_vp * vec4(row3(d.prev[0], d.prev[1], d.prev[2], vec4(q, 1)), 1);
    gl_Position = F.vp * vec4(w, 1);
}
