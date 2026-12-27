#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 3) in vec2 i_uv;
layout(location = 6) flat in uint i_draw;
void main() {
    int t = F.mats.m[F.draws.d[i_draw].mat].albedo;
    if (texture(sampler2D(tex[nonuniformEXT(t)], smp[0]), i_uv * 60).a < .45) discard;
}
