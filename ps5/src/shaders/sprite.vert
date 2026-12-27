#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) out vec2 o_uv;
layout(location = 1) flat out uint o_i;
layout(location = 2) flat out vec3 o_amb;
layout(location = 3) flat out float o_sun;
void main() {
    uint i = gl_InstanceIndex;
    Sprite s = F.sprites.s[i];
    vec2 q = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1) * 2 - 1;
    o_uv = q; o_i = i;
    vec3 to = normalize(F.eye - s.p), right = normalize(cross(vec3(0, 1, 0), to)), up = cross(to, right);
    float c = cos(s.spin), n = sin(s.spin), h = s.size * .5;
    vec3 w;
    if (dot(s.v, s.v) > 0) { // streak: v is the full length
        vec3 side = normalize(cross(s.v, to) + vec3(1e-5));
        w = s.p + s.v * .5 * q.y + side * h * q.x;
    } else w = s.p + (right * (q.x * c - q.y * n) + up * (q.x * n + q.y * c)) * h;
    o_amb = ambient(s.p, vec3(0, 1, 0)); o_sun = sun_at(s.p);
    gl_Position = F.vp * vec4(w, 1);
}
