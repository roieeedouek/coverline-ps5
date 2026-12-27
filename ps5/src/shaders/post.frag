#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
// AgX (Troy Sobotka), polynomial fit by Benjamin Wrensch (MIT).
vec3 agx(vec3 v) {
    const mat3 a = mat3(.842479062253094, .0423282422610123, .0423756549057051, .0784335999999992, .878468636469772, .0784336, .0792237451477643, .0791661274605434, .879142973793104);
    const mat3 b = mat3(1.19687900512017, -.0528968517574562, -.0529716355144438, -.0980208811401368, 1.15190312990417, -.0980434501171241, -.0990297440797205, -.0989611768448433, 1.15107367264116);
    v = clamp((log2(max(a * v, 1e-10)) + 12.47393) / 16.5, 0, 1);
    vec3 x2 = v * v, x4 = x2 * x2;
    v = 15.5 * x4 * x2 - 40.14 * x4 * v + 31.96 * x4 - 6.868 * x2 * v + .4298 * x2 + .1191 * v - .00232;
    float l = luma(v);
    v = l + 1.32 * (pow(max(v, 0), vec3(1.18)) - l); // punchier than the neutral look
    return pow(clamp(b * v, 0, 1), vec3(2.2));
}
void main() {
    int src = pc.a.x;
    vec2 d = uv - .5, px = 1 / F.out_size;
    vec3 c = textureLod(sampler2D(tex[src], smp[1]), uv, 0).rgb;
    vec3 e = textureLod(sampler2D(tex[src], smp[1]), uv + vec2(px.x, 0), 0).rgb, w = textureLod(sampler2D(tex[src], smp[1]), uv - vec2(px.x, 0), 0).rgb;
    vec3 n = textureLod(sampler2D(tex[src], smp[1]), uv - vec2(0, px.y), 0).rgb, s = textureLod(sampler2D(tex[src], smp[1]), uv + vec2(0, px.y), 0).rgb;
    vec3 lo = min(c, min(min(e, w), min(n, s))), hi = max(c, max(max(e, w), max(n, s)));
    c = clamp(c + (c - (e + w + n + s) * .25) * .42, lo, hi); // sharpen without halos
    vec3 bloom = textureLod(sampler2D(tex[T_BLOOM], smp[1]), uv, 0).rgb;
    c = mix(c, bloom * .36, .11);
    c *= F.exposure.value * (1 - dot(d, d) * .55 * F.vignette);
    c = agx(c);
    float l = luma(c);
    c = mix(c, c * vec3(1.05, 1, .93), smoothstep(.2, .9, l)); // warm lights, cool shadows
    c = mix(c, c * vec3(.93, 1, 1.09), smoothstep(.25, 0, l));
    if (F.hurt > 0) { float k = smoothstep(.25, .85, length(d * vec2(1, .8)) + (noise0(uv * vec2(.5, .3)).r - .5) * .35) * F.hurt; c = mix(c, vec3(.32, .005, 0) * (.4 + l), k * .85); c = mix(c, vec3(l * .9, l * .6, l * .6), F.hurt * .3); }
    c = pow(c, vec3(1 / 2.2));
    c += (ign(gl_FragCoord.xy) - .5) * (.012 * (1 - l) + 1 / 255.);
    o = vec4(c, 1);
}
