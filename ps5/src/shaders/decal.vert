#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) out vec2 o_uv;
layout(location = 1) flat out uint o_i;
void main() {
    Decal d = F.decals.d[gl_InstanceIndex];
    vec2 q = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1) * 2 - 1;
    vec3 t = normalize(cross(d.n, abs(d.n.y) > .9 ? vec3(1, 0, 0) : vec3(0, 1, 0))), b = cross(d.n, t);
    o_uv = q; o_i = gl_InstanceIndex;
    vec3 w = d.p + (t * q.x + b * q.y) * d.size + d.n * .006;
    gl_Position = F.vp * vec4(w + (F.eye - w) * .002, 1);
}
