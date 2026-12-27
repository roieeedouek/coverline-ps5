#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec2 i_p;
layout(location = 1) flat in uint i_i;
layout(location = 2) in vec2 i_uv;
layout(location = 0) out vec4 o;
void main() {
    Ui u = F.uis.u[i_i];
    vec4 c = unpackUnorm4x8(u.colour).bgra; // 0xAARRGGBB
    float w = 1920 / F.out_size.x, k = 1;
    if (u.kind == 0) { vec2 d = max(u.box.xy - i_p, i_p - u.box.xy - u.box.zw); k = clamp(.5 - max(d.x, d.y) / w, 0, 1); }
    else if (u.kind == 1) k = textureLod(sampler2D(tex[T_FONT], smp[1]), i_uv, 0).r;
    else if (u.kind == 2) { vec2 m = u.box.xy + u.box.zw * .5; float r = u.box.z * .5, d = distance(i_p, m); k = clamp((r - d) / w + .5, 0, 1); if (u.p > 0) k *= clamp((d - (r - u.p)) / w + .5, 0, 1); }
    else if (u.kind == 3) k = clamp(1 - i_p.x / u.box.z, 0, 1);
    else if (u.kind == 4) { bool on = texelFetch(tex[T_FONT], ivec2(i_uv), 0).r > .5; k = on ? 1 : 0; }
    o = vec4(c.rgb, c.a * k);
}
