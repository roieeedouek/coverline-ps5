// Shared by every shader. The layouts are mirrored in gpu.h.
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_EXT_shader_image_load_formatted : require

struct Draw { vec4 m[3], prev[3]; vec3 tint; float glow; uint mat, bones, prev_bones; float tile; };
struct Material { int albedo, normal, arm; vec4 colour; float rough, metal, emissive; uint flags; };
struct Light { vec3 p; float range; vec3 c; float pad; };
struct Sprite { vec3 p; float size; vec3 c; float alpha; vec3 v; float age; uint kind; float seed, spin, pad; };
struct Ui { vec4 box; vec4 uv; float p; uint colour, kind, pad; };
struct Decal { vec3 p; float size; vec3 n; float seed; };
layout(buffer_reference, scalar) readonly buffer Draws { Draw d[]; };
layout(buffer_reference, scalar) readonly buffer Materials { Material m[]; };
layout(buffer_reference, scalar) readonly buffer Bones { vec4 r[]; };
layout(buffer_reference, scalar) readonly buffer Sprites { Sprite s[]; };
layout(buffer_reference, scalar) readonly buffer Uis { Ui u[]; };
layout(buffer_reference, scalar) readonly buffer Decals { Decal d[]; };
layout(buffer_reference, scalar) buffer Exposure { float value, average; };
layout(buffer_reference, scalar) readonly buffer Frame {
    Draws draws; Materials mats; Bones bones; Sprites sprites; Uis uis; Decals decals; Exposure exposure; uvec2 pad_;
    mat4 vp, vp_still, prev_vp, inv_vp; // vp and inv_vp are jittered
    mat4 shadow[3];
    vec4 sh[9];
    vec3 eye; float time;
    vec3 fwd; float dt;
    vec3 sun_dir; float sun_azimuth;
    vec3 sun; float wet;
    vec3 fog; float fog_density;
    vec3 vol_lo; float vignette;
    vec3 vol_size; float hurt;
    vec2 size, out_size; // render and output resolution
    vec2 jitter; float sky_rows, lod_bias;
    float split[3]; uint frame;
    int history, light_count, cut, debug;
    Light lights[24];
};
layout(push_constant, scalar) uniform Push { Frame f; ivec4 a; ivec4 b; } pc;
#define F pc.f

layout(set = 0, binding = 0) uniform texture2D tex[];
layout(set = 0, binding = 1) uniform texture3D vol[3];
layout(set = 0, binding = 2) uniform texture2DArray shadow_map;
layout(set = 0, binding = 3) uniform sampler smp[4]; // 0 repeat anisotropic, 1 clamp linear, 2 clamp nearest, 3 wrap u, clamp v
layout(set = 0, binding = 4) uniform samplerShadow cmp_;
layout(set = 0, binding = 5) uniform writeonly image2D img[];
layout(set = 0, binding = 6) uniform texture2DArray env;

// Fixed slots in tex[]; model textures start at FIRST.
const int T_ALBEDO = 0, T_NORMAL = 1, T_PARAM = 2, T_GLOW = 3, T_MOTION = 4, T_DEPTH = 5, T_AO = 6, T_FOG = 7, T_HDR = 8, T_OUT = 9 /* and 10 */, T_BLOOM = 11 /* ..17 */,
          T_SKY = 18, T_NOISE = 19, T_FONT = 20, T_AO_RAW = 21;
const float PI = 3.14159265;

float ign(vec2 p) { p += 5.588238 * float(F.frame & 63u); return fract(52.9829189 * fract(dot(p, vec2(.06711056, .00583715)))); }
vec2 oct(vec3 n) { n.xy /= abs(n.x) + abs(n.y) + abs(n.z); return n.z >= 0 ? n.xy : (1 - abs(n.yx)) * vec2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1); }
vec3 unoct(vec2 e) { vec3 n = vec3(e, 1 - abs(e.x) - abs(e.y)); float t = max(-n.z, 0); n.xy += vec2(n.x >= 0 ? -t : t, n.y >= 0 ? -t : t); return normalize(n); }
vec3 world_at(vec2 uv, float z) { vec4 h = F.inv_vp * vec4(uv.x * 2 - 1, uv.y * 2 - 1, z, 1); return h.xyz / h.w; }
float luma(vec3 c) { return dot(c, vec3(.2126, .7152, .0722)); }
vec3 to_sky(vec3 d) { float s = sin(F.sun_azimuth), c = cos(F.sun_azimuth); return vec3(d.x * c - d.z * s, d.y, d.x * s + d.z * c); }
vec2 sky_uv(vec3 d) { return vec2(atan(d.x, d.z) / (2 * PI) + .5, acos(clamp(d.y, -1, 1)) / PI); }

vec3 sky_sh(vec3 n) {
    n = to_sky(n);
    return max(vec3(0), F.sh[0].rgb * .282095 + F.sh[1].rgb * .488603 * n.y + F.sh[2].rgb * .488603 * n.z + F.sh[3].rgb * .488603 * n.x + F.sh[4].rgb * 1.092548 * n.x * n.y +
        F.sh[5].rgb * 1.092548 * n.y * n.z + F.sh[6].rgb * .315392 * (3 * n.y * n.y - 1) + F.sh[7].rgb * 1.092548 * n.x * n.z + F.sh[8].rgb * .546274 * (n.z * n.z - n.x * n.x));
}
/** Baked bounce light and sky visibility; plain sky outside the volume. */
vec3 ambient(vec3 p, vec3 n) {
    vec3 q = (p - F.vol_lo) / F.vol_size;
    vec4 b = vec4(.282095, .488603 * n.y, .488603 * n.z, .488603 * n.x);
    vec3 inside = vec3(dot(textureLod(sampler3D(vol[0], smp[1]), q, 0), b), dot(textureLod(sampler3D(vol[1], smp[1]), q, 0), b), dot(textureLod(sampler3D(vol[2], smp[1]), q, 0), b));
    vec3 e = max(abs(q - .5) * 2 - .94, vec3(0)) / .06;
    float k = clamp(1 - max(e.x, max(e.y, e.z)), 0, 1);
    return max(vec3(0), mix(sky_sh(n), inside, k));
}
vec3 env_at(vec3 d, float rough) {
    float l = clamp(rough * 5.6 - .6, 0, 5), a = floor(l);
    vec2 uv = sky_uv(to_sky(d));
    return mix(textureLod(sampler2DArray(env, smp[3]), vec3(uv, a), 0).rgb, textureLod(sampler2DArray(env, smp[3]), vec3(uv, min(5, a + 1)), 0).rgb, l - a);
}
vec3 sky_at(vec3 d) {
    vec2 uv = sky_uv(to_sky(d));
    vec3 up = textureLod(sampler2D(tex[T_SKY], smp[3]), vec2(uv.x, uv.y * F.sky_rows), 0).rgb;
    vec3 low = F.fog;
    return mix(up, low, smoothstep(.004, -.012, d.y));
}
int cascade(float depth) { return depth < F.split[0] ? 0 : depth < F.split[1] ? 1 : 2; }
float sun_at(vec3 p) { // one tap, for fog and smoke
    float z = dot(p - F.eye, F.fwd);
    if (z > F.split[2]) return 1;
    int c = cascade(z);
    vec3 s = (F.shadow[c] * vec4(p, 1)).xyz;
    ivec2 t = ivec2((s.xy * .5 + .5) * 2048);
    return texelFetch(shadow_map, ivec3(clamp(t, ivec2(0), ivec2(2047)), c), 0).r > s.z + .0005 ? 0 : 1;
}
vec4 noise(vec2 uv) { return texture(sampler2D(tex[T_NOISE], smp[0]), uv); }
vec4 noise0(vec2 uv) { return textureLod(sampler2D(tex[T_NOISE], smp[0]), uv, 0); }
