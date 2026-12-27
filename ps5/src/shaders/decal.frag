#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec2 i_uv;
layout(location = 1) flat in uint i_i;
layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_normal;
layout(location = 2) out vec4 o_param;
layout(location = 3) out vec4 o_glow;
layout(location = 4) out vec4 o_motion;
void main() {
    Decal d = F.decals.d[i_i];
    float a = atan(i_uv.y, i_uv.x) / (2 * PI), r = length(i_uv), n = noise0(vec2(a * 1.0 + d.seed, d.seed)).g;
    if (d.size > .5) { // scorch
        float k = smoothstep(1, .15, r + (n - .5) * .7) * .85;
        o_albedo = vec4(vec3(.012), k); o_param = vec4(.95, 0, 0, k); o_normal = o_glow = o_motion = vec4(0); return;
    }
    float hole = smoothstep(.27, .2, r + (n - .5) * .14), chip = smoothstep(.62, .3, r + (n - .5) * .55), ring = chip - hole;
    float k = max(hole, chip * .8);
    if (k < .02) discard;
    o_albedo = vec4(mix(vec3(.42, .4, .38), vec3(.008), hole), k);
    o_param = vec4(mix(.5, .9, hole), ring * .6, 0, k);
    o_normal = o_glow = o_motion = vec4(0);
}
