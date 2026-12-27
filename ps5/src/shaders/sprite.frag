#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec2 i_uv;
layout(location = 1) flat in uint i_i;
layout(location = 2) flat in vec3 i_amb;
layout(location = 3) flat in float i_sun;
layout(location = 0) out vec4 o; // premultiplied: alpha hides what is behind
const uint FIRE = 0, SMOKE = 1, GLOW = 2, STREAK = 3, FLASH = 4, WAVE = 5;
void main() {
    Sprite s = F.sprites.s[i_i];
    float r = length(i_uv), scene = .08 / max(texelFetch(tex[T_DEPTH], ivec2(gl_FragCoord.xy), 0).r, 1e-6), mine = .08 / gl_FragCoord.z;
    float soft = clamp((scene - mine) / max(s.size * .25, .02), 0, 1);
    if (s.kind == STREAK) {
        float k = pow(max(0, 1 - i_uv.x * i_uv.x), 3) * smoothstep(-1, .7, i_uv.y) * smoothstep(1, .85, i_uv.y);
        o = vec4(s.c * k * s.alpha, 0); return;
    }
    if (r > 1) discard;
    if (s.kind == GLOW) { float k = exp(-r * r * 5) * (1 - r * r); o = vec4(s.c * k * s.alpha * soft, 0); return; }
    vec2 seed = vec2(s.seed, fract(s.seed * 7.13));
    if (s.kind == FLASH) {
        float a = atan(i_uv.y, i_uv.x), spikes = noise0(vec2(a * .8 + s.seed * 9, s.seed)).g;
        float k = smoothstep(.25 + spikes * .9, 0, r) + exp(-r * r * 26) * 2;
        o = vec4(mix(s.c, vec3(1.6, 1.4, 1), k * .4) * k * s.alpha, 0); return;
    }
    if (s.kind == WAVE) { float k = smoothstep(.12, 0, abs(r - .86)) * s.alpha; o = vec4(s.c * k * .5 * soft, k * .15); return; }
    vec2 uv = i_uv * .14 + seed;
    vec2 warp = noise0(uv * .9 + s.age * .02).rg - .5;
    vec4 n = noise0(uv + warp * .07), m = noise0(uv * 2.7 + warp * .12 - s.age * .035);
    float body = n.r * .65 + m.g * .35;
    float edge = 1 - r * r;
    if (s.kind == FIRE) {
        float heat = clamp((body * 1.5 + edge * .9 - .75 - s.age * .95) * 2.2, 0, 1);
        vec3 hot = s.c * mix(vec3(1.2, .22, .03), vec3(1.5, 1.05, .55), heat * heat) * (6 + 30 * heat * heat);
        float a = clamp(heat * 1.7, 0, 1) * s.alpha * soft * smoothstep(1, .75, r);
        vec3 soot = vec3(.02) * i_amb;
        float cool = smoothstep(.35, .9, s.age);
        o = vec4(mix(hot, soot, cool * (1 - heat)) * a, a * .92); return;
    }
    // Smoke, lit like a soft ball.
    float d = clamp((body * 1.35 + edge * .75 - .72 - s.age * .3) * 2.4, 0, 1) * smoothstep(1, .55, r);
    float a = d * s.alpha * soft;
    vec3 to = normalize(F.eye - s.p), right = normalize(cross(vec3(0, 1, 0), to)), up = cross(to, right);
    float h = noise0(uv + warp * .07 + vec2(.012, 0)).r - n.r, v = noise0(uv + warp * .07 + vec2(0, .012)).r - n.r;
    float ca = cos(s.spin), sa = sin(s.spin);
    vec2 e = i_uv * .8 - vec2(h, v) * 7;
    e = vec2(e.x * ca - e.y * sa, e.x * sa + e.y * ca);
    vec3 nn = normalize(right * e.x + up * e.y + to * .7);
    float lit = clamp(dot(nn, F.sun_dir) * .6 + .4, 0, 1), through = pow(max(dot(-to, F.sun_dir), 0), 6) * (1 - d) * 1.6;
    vec3 c = s.c * (F.sun * i_sun * (lit * .8 + through) + i_amb * (1.2 + .5 * nn.y));
    for (int k = 0; k < F.light_count; k++) {
        vec3 l = F.lights[k].p - s.p; float q = F.lights[k].range, d2 = dot(l, l);
        if (d2 < q * q) { float w = 1 - d2 / (q * q); c += s.c * F.lights[k].c * w * w / (d2 + .8) * (dot(nn, normalize(l + vec3(1e-4))) * .5 + .5); }
    }
    o = vec4(c * a, a);
}
