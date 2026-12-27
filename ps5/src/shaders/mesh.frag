#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(constant_id = 1) const bool CUTOUT = false;
layout(location = 0) in vec3 i_p;
layout(location = 1) in vec3 i_n;
layout(location = 2) in vec4 i_t;
layout(location = 3) in vec2 i_uv;
layout(location = 4) in vec4 i_now;
layout(location = 5) in vec4 i_was;
layout(location = 6) flat in uint i_draw;
layout(location = 7) in vec3 i_local;
layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec2 o_normal;
layout(location = 2) out vec4 o_param;
layout(location = 3) out vec3 o_glow;
layout(location = 4) out vec2 o_motion;
const uint CUT = 1, TINT = 2, SKIN = 8, GLASS = 16, WET = 32, WATER = 64, CONTAINER = 128;

void main() {
    Draw d = F.draws.d[i_draw];
    Material m = F.mats.m[d.mat];
    vec2 uv = i_uv;
    if (CUTOUT) {
        uv = i_uv * 60;
        vec2 l = textureQueryLod(sampler2D(tex[nonuniformEXT(m.albedo)], smp[0]), uv);
        float a = texture(sampler2D(tex[nonuniformEXT(m.albedo)], smp[0]), uv).a;
        if (a < mix(.45, .04 + .9 * ign(gl_FragCoord.xy), clamp(l.y - 2, 0, 1))) discard;
    }
    vec3 n = normalize(i_n);
    vec3 t = i_t.xyz, b;
    float hand = i_t.w;
    if (d.tile > 0) { // box mapping in metres
        vec3 a = abs(n);
        vec3 q = i_p / d.tile;
        if (a.y > a.x && a.y > a.z) { uv = q.xz; t = vec3(1, 0, 0); b = vec3(0, 0, 1); }
        else if (a.x > a.z) { uv = vec2(q.z, -q.y); t = vec3(0, 0, 1); b = vec3(0, -1, 0); }
        else { uv = vec2(q.x, -q.y); t = vec3(1, 0, 0); b = vec3(0, -1, 0); }
        t = normalize(t - n * dot(t, n));
        b = -b; // normal maps store green up
    } else {
        t = dot(t, t) > 1e-8 ? normalize(t - n * dot(t, n)) : normalize(cross(n, abs(n.y) > .9 ? vec3(1, 0, 0) : vec3(0, 1, 0)));
        b = cross(n, t) * hand;
    }
    vec4 c = m.colour;
    if (m.albedo >= 0) c = texture(sampler2D(tex[nonuniformEXT(m.albedo)], smp[0]), uv, F.lod_bias);
    float ao = 1, rough = m.rough, metal = m.metal;
    if (m.arm >= 0) { vec3 q = texture(sampler2D(tex[nonuniformEXT(m.arm)], smp[0]), uv, F.lod_bias).rgb; ao = q.r; rough = q.g; metal = q.b; }
    vec3 albedo = c.rgb * ((m.flags & TINT) != 0 ? mix(vec3(1), d.tint, m.albedo < 0 ? 1 : c.a) : vec3(1));
    vec3 g = n;
    if (m.normal >= 0) {
        vec2 e = texture(sampler2D(tex[nonuniformEXT(m.normal)], smp[0]), uv, F.lod_bias).rg * 2 - 1;
        g = normalize(t * e.x + b * e.y + n * sqrt(max(0, 1 - dot(e, e))));
        // Fold detail lost in the mips into roughness, so distant metal doesn't sparkle.
        vec3 dx = dFdx(g), dy = dFdy(g);
        rough = sqrt(min(1, rough * rough + min(.2, .3 * (dot(dx, dx) + dot(dy, dy)))));
    }
    if (d.tile > 0 && (m.flags & WATER) == 0) { // break up tiling
        float v = noise(i_p.xz * .013 + i_p.y * .021).r;
        albedo *= .72 + .56 * v;
    }
    float wet = 0;
    if ((m.flags & WET) != 0 && F.wet > 0) {
        float low = noise(i_p.xz * .021).r * .65 + noise(i_p.xz * .087 + .3).r * .35;
        float height = c.g * .25;
        float pool = smoothstep(.53, .59, low - height * .35 + .05);
        float damp = smoothstep(.36, .56, low);
        wet = max(pool, damp * .45) * F.wet;
        albedo *= mix(1, .45, max(pool, damp * .7));
        rough = mix(rough * mix(1, .62, damp), .035, pool);
        vec2 rip = (noise(i_p.xz * .31 + F.time * vec2(.013, .009)).ba - .5) * .03;
        g = normalize(mix(g, normalize(n + vec3(rip.x, 0, rip.y)), pool));
    }
    if ((m.flags & WATER) != 0) {
        vec2 e = vec2(0);
        float far = distance(i_p, F.eye);
        e += (noise(i_p.xz * .043 + F.time * vec2(.011, .006)).ba - .5) * .9;
        e += (noise(i_p.zx * .11 - F.time * vec2(.017, .012)).ba - .5) * .7;
        e += (noise(i_p.xz * .37 + F.time * vec2(-.03, .04)).ba - .5) * .5 / (1 + far * .02);
        g = normalize(vec3(e.x * .42, 1, e.y * .42));
        albedo = vec3(.012, .02, .024); rough = .09 + min(.2, far * .0011); metal = 0;
    }
    if ((m.flags & CONTAINER) != 0) { // rain grime: darker towards the bottom
        albedo *= .8 + .2 * smoothstep(0, .7, i_uv.y < 0 ? 1 : fract(i_uv.y));
    }
    if (!gl_FrontFacing && CUTOUT) g = -g;
    o_albedo = vec4(albedo, ao);
    o_normal = oct(g);
    o_param = vec4(clamp(rough, .035, 1), metal, (m.flags & SKIN) != 0 ? 1 : 0, wet);
    o_glow = m.emissive > 0 ? c.rgb * ((m.flags & TINT) != 0 ? d.tint : vec3(1)) * m.emissive : vec3(0);
    o_glow += d.tint * d.glow;
    vec2 now = i_now.xy / i_now.w, was = i_was.xy / i_was.w;
    o_motion = (now - was) * .5;
}
