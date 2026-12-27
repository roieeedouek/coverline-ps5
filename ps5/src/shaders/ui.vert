#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) out vec2 o_p;
layout(location = 1) flat out uint o_i;
layout(location = 2) out vec2 o_uv;
void main() {
    Ui u = F.uis.u[gl_InstanceIndex];
    vec2 q = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1), pad = u.kind == 1 ? vec2(0) : vec2(2);
    vec2 p = u.box.xy - pad + q * (u.box.zw + pad * 2);
    if (u.kind == 0) p.x += (1 - q.y) * u.p * u.box.w; // skewed panels lean right
    o_p = u.box.xy - pad + q * (u.box.zw + pad * 2); o_i = gl_InstanceIndex; o_uv = mix(u.uv.xy, u.uv.zw, q);
    gl_Position = vec4(p / vec2(960, 540) - 1, 0, 1);
}
