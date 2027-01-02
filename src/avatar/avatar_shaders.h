#pragma once

// The programs of avatar_renderer.cpp, compiled when they are first needed. The matching
// structures in C++ are in that file.
namespace mimora {

// Moves the vertices of one mesh: morph targets, then the eye, then the head.
inline constexpr char kMoveShader[] = R"hlsl(
struct Vertex { float3 position; float3 normal; float4 tangent; };
struct RestingVertex { Vertex vertex; float head; };

cbuffer Move : register(b0) {
    float3 neck; uint vertexCount;
    float3 headAxis; float headAngle;
    float3 eyeAxis; float eyeAngle;
    float3 eyeCentre; float deltaScale;
    float3 shift; uint morphed;
    float4 weights[13];
};

StructuredBuffer<RestingVertex> rest : register(t0);
StructuredBuffer<uint> starts : register(t1);  // the first change of each vertex, and the end
StructuredBuffer<uint> shapes : register(t2);  // the expression that each change belongs to
StructuredBuffer<uint3> deltas : register(t3);  // six half floats: position, normal
RWStructuredBuffer<Vertex> moved : register(u0);

float3 turn(float3 v, float3 axis, float angle) {
    float s, c;
    sincos(angle, s, c);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.0 - c));
}

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (id.x >= vertexCount) return;
    Vertex v = rest[id.x].vertex;
    if (morphed != 0) {
        uint end = starts[id.x + 1];
        for (uint i = starts[id.x]; i < end; ++i) {
            uint shape = shapes[i];
            float weight = weights[shape >> 2][shape & 3];
            if (weight == 0.0) continue;
            uint3 packed = deltas[i];
            float2 a = float2(f16tof32(packed.x), f16tof32(packed.x >> 16));
            float2 b = float2(f16tof32(packed.y), f16tof32(packed.y >> 16));
            float2 c = float2(f16tof32(packed.z), f16tof32(packed.z >> 16));
            v.position += weight * deltaScale * float3(a, b.x);
            v.normal += weight * float3(b.y, c);
        }
    }
    if (eyeAngle != 0.0) {
        v.position = turn(v.position - eyeCentre, eyeAxis, eyeAngle) + eyeCentre;
        v.normal = turn(v.normal, eyeAxis, eyeAngle);
        v.tangent.xyz = turn(v.tangent.xyz, eyeAxis, eyeAngle);
    }
    float angle = headAngle * rest[id.x].head;
    v.position = turn(v.position - neck, headAxis, angle) + neck + shift;
    v.normal = turn(v.normal, headAxis, angle);
    v.tangent.xyz = turn(v.tangent.xyz, headAxis, angle);
    v.normal *= rsqrt(max(dot(v.normal, v.normal), 1e-12));
    moved[id.x] = v;
}
)hlsl";

inline constexpr char kCommonShader[] = R"hlsl(
#define PLAIN 0
#define SKIN 1
#define EYE 2
#define HAIR 3
#define DRAWN 4
#define SOLID 0
#define COVERED 1
#define BLENDED 2

cbuffer Frame : register(b0) {
    row_major float4x4 viewProjection;
    row_major float4x4 lightProjection;  // to the shadow map's place and depth
    float3 camera; float toMm;
    float3 keyDirection; float keyDiffuse;
    float3 rimDirection; float rimDiffuse;
    float4 harmonics[9];
    float3 background; float transparent;  // the background as it is on the screen
    float2 pictureSize; float shadowOffset; float shadowDepth;  // the depth over its width
    float maxCurvature; float cubeLevels; float exposure; float unused;
};

cbuffer Material : register(b1) {
    float4 baseColour;
    float metallic; float roughness; float alphaCutoff; uint hasNormalMap;
    uint doubleSided; float layer; float poreTiles; float spread;
};

struct Vertex { float3 position; float3 normal; float4 tangent; };
StructuredBuffer<Vertex> moved : register(t0);

Texture2D colourMap : register(t0);
Texture2D normalMap : register(t1);
Texture2D roughnessMap : register(t2);
TextureCube environment : register(t3);
Texture2D reflection : register(t4);
Texture2D skinLight : register(t5);
Texture2D<float> shadowMap : register(t6);
Texture2D pores : register(t7);  // RG: normal, B: tint, A: roughness
SamplerState pictureSampler : register(s0);
SamplerState clampSampler : register(s1);
SamplerComparisonState shadowSampler : register(s2);

struct Point {
    float4 clip : SV_Position;
    float3 place : PLACE;
    float3 normal : NORMAL;
    float4 tangent : TANGENT;
    float2 uv : TEXCOORD;
    float3 detail : DETAIL;  // curvature, thickness, occlusion
};

float noiseAt(float2 pixel) {  // Jimenez' interleaved gradient noise
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}
)hlsl";

inline constexpr char kGeometryShader[] = R"hlsl(
// Hairs that are thinner than a pixel are drawn four times, each time a part of a pixel aside.
static const float2 kAside[4] = {
    float2(-0.375, 0.875), float2(0.875, 0.375), float2(0.375, -0.875), float2(-0.875, -0.375)};

Point drawVertex(uint id : SV_VertexID, uint copy : SV_InstanceID, float2 uv : TEXCOORD,
                 float3 detail : DETAIL) {
    Vertex v = moved[id];
    Point p;
    // Layers that lie on each other keep their order: later ones count as a little nearer.
    float3 nearer = normalize(camera - v.position) * layer;
    p.clip = mul(viewProjection, float4(v.position + nearer, 1.0));
    p.clip.xy += kAside[copy] * spread / pictureSize * p.clip.w;
    p.place = v.position;
    p.normal = v.normal;
    p.tangent = v.tangent;
    p.uv = uv;
    p.detail = detail;
    return p;
}

struct ShadowPoint { float4 clip : SV_Position; float2 uv : TEXCOORD; };

ShadowPoint shadowVertex(uint id : SV_VertexID, float2 uv : TEXCOORD) {
    float3 s = mul(lightProjection, float4(moved[id].position, 1.0)).xyz;
    ShadowPoint p;
    p.clip = float4(s.x * 2.0 - 1.0, 1.0 - s.y * 2.0, s.z, 1.0);
    p.uv = uv;
    return p;
}

void shadowCutout(ShadowPoint p) {
    float alpha = baseColour.a * colourMap.Sample(pictureSampler, p.uv).a;
    clip(alpha - (alphaCutoff > 0.0 ? alphaCutoff : 0.5));
}

float4 screenVertex(uint id : SV_VertexID) : SV_Position {  // one triangle over everything
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 1.0, 1.0);
}
)hlsl";

inline constexpr char kSurfaceShader[] = R"hlsl(
static const float kTurn = 2.39996323;  // the golden angle

// 1 in the light of the soft box, 0 behind something. The further away the something is, the
// softer the edge.
float keyShadow(float3 place, float3 normal, float2 pixel) {
    float3 s = mul(lightProjection, float4(place + normal * shadowOffset, 1.0)).xyz;
    if (any(abs(s.xy - 0.5) > 0.49)) return 1.0;
    float start = noiseAt(pixel) * 0.8;
    const float softness = 0.45;  // tangent of half of the soft box's width
    const float search = 0.035;
    float blockers = 0.0;
    float depths = 0.0;
    [unroll] for (int i = 0; i < 8; ++i) {
        float2 to;
        sincos(start + kTurn * i, to.y, to.x);
        float depth = shadowMap.SampleLevel(
            clampSampler, s.xy + to * (search * sqrt((i + 0.5) / 8.0)), 0);
        float gap = s.z - depth;
        if (gap > 0.0) { blockers += 1.0; depths += gap; }
    }
    if (blockers == 0.0) return 1.0;
    float radius = clamp(depths / blockers * shadowDepth * softness, 0.0025, search);
    float light = 0.0;
    [unroll] for (int k = 0; k < 16; ++k) {
        float2 to;
        sincos(start + kTurn * k, to.y, to.x);
        // Farther out the surface itself may be nearer to the light.
        float away = sqrt((k + 0.5) / 16.0) * radius;
        light += shadowMap.SampleCmpLevelZero(shadowSampler, s.xy + to * away,
                                              s.z - away * 0.35 / shadowDepth);
    }
    return light / 16.0;
}

float3 roomLight(float3 n) {
    float3 light = harmonics[0].rgb * 0.282095;
    light += 0.488603 * (harmonics[1].rgb * n.y + harmonics[2].rgb * n.z + harmonics[3].rgb * n.x);
    light += 1.092548 * (harmonics[4].rgb * n.x * n.y + harmonics[5].rgb * n.y * n.z +
                         harmonics[7].rgb * n.x * n.z);
    light += harmonics[6].rgb * 0.315392 * (3.0 * n.z * n.z - 1.0);
    light += harmonics[8].rgb * 0.546274 * (n.x * n.x - n.y * n.y);
    return max(light, 0.0);
}

float3 mirrored(float3 n, float3 v, float rough, float shadow) {
    float level = rough * (cubeLevels - 1.0);
    float4 light = environment.SampleLevel(clampSampler, reflect(-v, n), level);
    return light.rgb + light.a * shadow;
}

float3 reflected(float3 f0, float toViewer, float rough) {
    float2 part = reflection.SampleLevel(clampSampler, float2(toViewer, rough), 0).rg;
    return f0 * part.x + part.y;
}

float3 filmed(float3 light) {  // bright parts fade out softly, as Narkowicz' fit of ACES does
    light *= exposure;
    return saturate(light * (2.51 * light + 0.03) / (light * (2.43 * light + 0.59) + 0.14));
}

// Light along a hair, after Kajiya and Kay.
float strand(float3 t, float3 h, float power) {
    float along = dot(t, h);
    return smoothstep(-1.0, 0.0, along) * pow(max(1.0 - along * along, 0.0), 0.5 * power);
}

struct Shaded {
    float4 colour : SV_Target;
#if MODE == COVERED
    uint coverage : SV_Coverage;
#endif
};

Shaded drawSurface(Point p, bool front : SV_IsFrontFace) {
    Shaded result;
    float4 base = baseColour * colourMap.Sample(pictureSampler, p.uv);
#if MODE == COVERED
    // As many of the pixel's four samples as the edge covers, drawn as if they were opaque.
    float cutoff = alphaCutoff > 0.0 ? alphaCutoff : 0.5;
#if SURFACE == HAIR
    cutoff = max(cutoff, 0.8);  // the softer rest is blended over it afterwards
#endif
    float covered = saturate((base.a - cutoff) / max(fwidth(base.a), 1e-3) + 0.5);
    uint samples = (uint)(covered * 4.0 + 0.5);
    if (samples == 0) discard;
    static const uint kMasks[5] = {0x0, 0x2, 0x6, 0x7, 0xf};
    result.coverage = kMasks[samples];
#endif

#if SURFACE == DRAWN
    // The picture holds the light already. No film curve either, so that its colours stay true.
    float facing = smoothstep(-0.5, 0.6, dot(normalize(p.normal), keyDirection));
    float lit = facing * lerp(0.4, 1.0, keyShadow(p.place, normalize(p.normal), p.clip.xy));
    float3 drawn = saturate(base.rgb * lerp(float3(0.80, 0.77, 0.80), 1.0, lit));
    #if MODE == BLENDED
    result.colour = float4(drawn * base.a, base.a);
    #else
    result.colour = float4(drawn, 1.0);
    #endif
    return result;
#else
    float3 smoothNormal = normalize(p.normal);
    if (doubleSided != 0 && !front) smoothNormal = -smoothNormal;
    float3 n = smoothNormal;
    float3 v = normalize(camera - p.place);
    // The directions in which the picture grows to the right and up.
    float3 t = p.tangent.xyz - smoothNormal * dot(smoothNormal, p.tangent.xyz);
    t *= rsqrt(max(dot(t, t), 1e-12));
    float3 b = cross(smoothNormal, t) * (p.tangent.w < 0.0 ? -1.0 : 1.0);
    if (hasNormalMap != 0) {
        float3 m = normalMap.Sample(pictureSampler, p.uv).xyz * 2.0 - 1.0;
        n = normalize(m.x * t + m.y * b + max(m.z, 0.05) * smoothNormal);
    }
    float4 rough4 = roughnessMap.Sample(pictureSampler, p.uv);
#if SURFACE == SKIN
    // Fine relief that the pictures of most models lack.
    float4 pore = pores.Sample(pictureSampler, p.uv * poreTiles);
    n = normalize(n + (pore.x - 0.5) * 0.3 * t + (pore.y - 0.5) * 0.3 * b);
    base.rgb *= 1.0 + (pore.z - 0.5) * float3(0.10, 0.16, 0.16);
    rough4.g *= 0.75 + 0.5 * pore.w;
#endif
    float metal = metallic * rough4.b;
    float rough = clamp(roughness * rough4.g, 0.05, 1.0);
    // Bumps smaller than a pixel make the surface rougher instead of making it flicker.
    float3 nx = ddx(n);
    float3 ny = ddy(n);
    rough = sqrt(sqrt(saturate(pow(rough, 4.0) + min(0.5 * (dot(nx, nx) + dot(ny, ny)), 0.18))));

    float toViewer = clamp(dot(n, v), 0.02, 1.0);
    float open = p.detail.z;
    float shadow = keyShadow(p.place, smoothNormal, p.clip.xy);
    // Reflections of what the surface itself hides.
    float openMirror = saturate(pow(toViewer + open, exp2(-16.0 * rough - 1.0)) - 1.0 + open);
    float3 diffuse = 0.0;
    float3 shine = 0.0;

#if SURFACE == SKIN
    // Red light spreads farthest under the skin, so it sees the smoothest surface.
    float3 soft[3] = {normalize(lerp(n, smoothNormal, 0.65)),
                      normalize(lerp(n, smoothNormal, 0.25)),
                      normalize(lerp(n, smoothNormal, 0.1))};
    float bend = saturate(p.detail.x / maxCurvature);
    float3 key;
    [unroll] for (int i = 0; i < 3; ++i) {
        float2 at = float2(dot(soft[i], keyDirection) * 0.5 + 0.5, bend);
        key[i] = skinLight.SampleLevel(clampSampler, at, 0)[i];
    }
    float3 spread = pow(max(shadow, 1e-4), float3(0.62, 0.95, 1.05));
    diffuse = keyDiffuse * key * spread;
    diffuse += roomLight(soft[0]) * pow(max(open, 1e-3), float3(0.75, 1.1, 1.2));
    // Through thin parts, such as ears and the sides of the nose.
    float3 through = exp(-p.detail.y * float3(0.42, 1.5, 2.4));
    diffuse += through * (rimDiffuse * saturate(0.25 - dot(smoothNormal, rimDirection)) +
                          0.5 * keyDiffuse * saturate(-dot(smoothNormal, keyDirection)));
    diffuse *= base.rgb;
    // The skin itself and the thin layer of oil on it.
    float oily = max(0.6 * rough, 0.12);
    shine = (0.88 * mirrored(n, v, rough, shadow) * reflected(0.024, toViewer, rough) +
             0.12 * mirrored(n, v, oily, shadow) * reflected(0.024, toViewer, oily)) * openMirror;
    // Where hair or a fold hides the sky it hides a part of the soft box as well.
    diffuse *= lerp(0.72, 1.0, smoothstep(0.25, 0.9, open));
    shine *= 0.55 + 0.9 * pore.w;
#elif SURFACE == EYE
    float key = saturate((dot(n, keyDirection) + 0.15) / 1.15);
    diffuse = base.rgb * (keyDiffuse * key * shadow + roomLight(n) * open);
    // A wet film, whatever the file says.
    float wetView = clamp(dot(smoothNormal, v), 0.02, 1.0);
    shine = mirrored(smoothNormal, v, 0.05, shadow) * reflected(0.03, wetView, 0.05) *
            lerp(0.3, 1.0, open);
#elif SURFACE == HAIR
    // Hair is painted along v.
    float key = saturate((dot(n, keyDirection) + 0.4) / 1.4);
    diffuse = base.rgb * (keyDiffuse * key * shadow + roomLight(n) * open);
    float3 lights[2] = {keyDirection, rimDirection};
    float2 strengths = float2(keyDiffuse * shadow, rimDiffuse);
    float3 along = normalize(b + 1e-6);
    float power = lerp(140.0, 12.0, rough);
    [unroll] for (int i = 0; i < 2; ++i) {
        float3 h = normalize(lights[i] + v);
        float facing = saturate(dot(n, lights[i]) + 0.3);
        shine += strengths[i] * facing *
                 (0.10 * (0.05 + base.rgb) * strand(normalize(along + n * 0.08), h, power) +
                  0.45 * base.rgb * strand(normalize(along - n * 0.12), h, 0.3 * power));
    }
#else
    float key = saturate(dot(n, keyDirection));
    // Teeth are hidden in the resting model, but not when they are seen.
    open = lerp(0.45, 1.0, open);
    diffuse = base.rgb * (1.0 - metal) * (keyDiffuse * key * shadow + roomLight(n) * open);
    shine = mirrored(n, v, rough, shadow) *
            reflected(lerp(0.04, base.rgb, metal), toViewer, rough) * openMirror;
#endif

#if MODE == BLENDED
    // Reflections stay on glass and tears however transparent they are.
    #if SURFACE == HAIR
    shine *= base.a;
    #endif
    float3 colour = filmed(diffuse * base.a + shine);
    float3 mirror = SURFACE == HAIR ? 0.0 : filmed(shine);
    float hidden = max(mirror.r, max(mirror.g, mirror.b));
    result.colour = float4(colour, 1.0 - (1.0 - base.a) * (1.0 - hidden));
#else
    result.colour = float4(filmed(diffuse + shine), 1.0);
#endif
    return result;
#endif
}
)hlsl";

inline constexpr char kScreenShader[] = R"hlsl(
float3 toScreen(float3 c) {
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(max(c, 1e-6), 1.0 / 2.4) - 0.055;
}
float3 toLinear(float3 c) {
    return c <= 0.04045 ? c / 12.92 : pow(max((c + 0.055) / 1.055, 1e-6), 2.4);
}

// A paper wall with a light on its middle.
float4 backdrop(float4 at : SV_Position) : SV_Target {
    float2 to = (at.xy - float2(0.5, 0.45) * pictureSize) / pictureSize.y;
    float light = lerp(1.05, 0.78, smoothstep(0.05, 1.2, length(to)));
    float3 colour = background * light + (noiseAt(at.xy) - 0.5) / 255.0;
    return float4(toLinear(saturate(colour)), 1.0);
}

Texture2D stored : register(t0);  // the values for the screen
Texture2D linearPicture : register(t1);

float colourByte(uint number, uint row) {
    uint x = number / 3;
    if (x >= (uint)pictureSize.x) return 0.0;
    float3 colour = stored.Load(int3(x, row, 0)).rgb;
    if (transparent != 0.0) {
        // The colour of the character alone, not mixed with the black behind it.
        float4 mixed = linearPicture.Load(int3(x, row, 0));
        colour = toScreen(saturate(mixed.rgb / max(mixed.a, 1e-3)));
    }
    return colour[2 - number % 3];
}

float alphaByte(uint x, uint row) {
    return x < (uint)pictureSize.x ? stored.Load(int3(x, row, 0)).a : 0.0;
}

// Packs the picture for the way back: three bytes for each pixel, B G R, four in each texel. With
// a transparent background the alphas follow at the right, one byte each.
float4 pack(float4 at : SV_Position) : SV_Target {
    uint2 to = uint2(at.xy);
    uint colourTexels = ((uint)pictureSize.x * 3 + 3) / 4;
    if (to.x < colourTexels) {
        uint first = to.x * 4;
        return float4(colourByte(first, to.y), colourByte(first + 1, to.y),
                      colourByte(first + 2, to.y), colourByte(first + 3, to.y));
    }
    uint x = (to.x - colourTexels) * 4;
    return float4(alphaByte(x, to.y), alphaByte(x + 1, to.y), alphaByte(x + 2, to.y),
                  alphaByte(x + 3, to.y));
}
)hlsl";

}  // namespace mimora
