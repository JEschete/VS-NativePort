#pragma once

namespace VS::Render::native_shaders {

inline constexpr char kVertex[] = R"(
cbuffer View : register(b0, space1) {
    float2 logicalSize;
    float2 viewportSize;
};
struct Input {
    float2 position : TEXCOORD0;
    float3 uv : TEXCOORD1;
    float4 colorAndTriangle : TEXCOORD2;
};
struct Output {
    float4 position : SV_Position;
    noperspective float3 uv : TEXCOORD0;
    noperspective float3 color : TEXCOORD1;
    nointerpolation int firstCorner : TEXCOORD2;
};
Output main(Input input) {
    Output output;
    float2 position = input.position / logicalSize + 0.5 / viewportSize;
    output.position = float4(position.x * 2.0 - 1.0,
                             1.0 - position.y * 2.0, 0.0, 1.0);
    output.uv = input.uv;
    output.color = input.colorAndTriangle.xyz;
    output.firstCorner = int(input.colorAndTriangle.w);
    return output;
}
)";

inline constexpr char kFragment[] = R"(
Texture2D<float4> image : register(t0, space2);
Texture2D<float4> previous : register(t1, space2);
SamplerState imageSampler : register(s0, space2);
SamplerState previousSampler : register(s1, space2);
cbuffer Material : register(b0, space3) {
    uint textured;
    uint rawTexture;
    uint translucent;
    uint blend;
    uint blendAll;
    uint dither;
    uint2 imageSize;
    float2 targetSize;
    int2 origin;
    int4 corners[4];
    int4 tints[4];
    int opacity;
    uint ditherOriginX;
    uint edgeMask;
    uint taps;
};
cbuffer Palette : register(b1, space3) {
    uint4 words[64];
};
struct Input {
    float4 position : SV_Position;
    noperspective float3 uv : TEXCOORD0;
    noperspective float3 color : TEXCOORD1;
    nointerpolation int firstCorner : TEXCOORD2;
};
int edgeWeight(int2 a, int2 b) {
    return abs(a.x * b.y - a.y * b.x);
}
uint4 readTexel(int2 p) {
    float4 value = image.SampleLevel(imageSampler, (float2(p) + 0.5) / float2(imageSize), 0);
    uint4 bits = uint4(floor(value * 255.0 + 0.5));
    if ((textured & 2) != 0) {
        uint index = bits.r;
        uint word = words[index >> 2][index & 3];
        bits = uint4((word & 31) << 3, ((word >> 5) & 31) << 3,
                     ((word >> 10) & 31) << 3,
                     word == 0 ? 0 : (word & 0x8000) ? 128 : 255);
    }
    return bits;
}
float4 cubicWeights(float t) {
    float t2 = t * t, t3 = t2 * t;
    return 0.5 * float4(-t + 2*t2 - t3, 2 - 5*t2 + 3*t3,
                        t + 4*t2 - 3*t3, -t2 + t3);
}
uint4 glyphColor(float2 uv, int2 texel, out float coverage) {
    // The two variable-width banks have 12x12 cells. Reconstruct the
    // original ink at the output sample, never across a cell boundary.
    int2 lo = texel / 12 * 12;
    int2 hi = min(lo + 11, int2(imageSize) - 1);
    int2 base = int2(floor(uv)) - 1;
    float4 wx = cubicWeights(frac(uv.x)), wy = cubicWeights(frac(uv.y));
    float4 ink = 0;
    float strongest = 0;
    uint marking = 0;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            uint4 s = readTexel(clamp(base + int2(x, y), lo, hi));
            if (!s.a) continue;
            float weight = wx[x] * wy[y];
            ink += float4(s.rgb, 1.0) * weight;
            if (weight > strongest) {
                strongest = weight;
                marking = s.a;
            }
        }
    }
    // Transparent atlas texels are missing ink, not black outline pixels.
    // Apply fractional coverage only after the original palette blend.
    coverage = saturate(ink.a);
    if (coverage == 0) return 0;
    return uint4(round(clamp(ink.rgb / ink.a, 0.0, 255.0)), marking);
}
int3 roomColor(float2 uv, int first, uint4 center, float2 dx, float2 dy) {
    float2 major = dot(dx, dx) >= dot(dy, dy) ? dx : dy;
    float span = length(major);
    float minor = abs(dx.x * dy.y - dx.y * dy.x) / max(span, 1.0);
    uint count = min(taps, uint(ceil(span / max(minor, 1.0))));
    if (count < 2) return int3(center.rgb);
    int2 a = corners[first].zw;
    int2 b = corners[first + 1].zw;
    int2 c = corners[first + 2].zw;
    int area = edgeWeight(b - a, c - a);
    if (!area) return int3(center.rgb);
    uint3 sum = 0;
    for (uint j = 0; j < count; ++j) {
        int2 p = int2(floor(uv + ((j + 0.5) / count - 0.5) * major + 0.5));
        uint4 sampleBits = center;
        // An adjacent atlas patch or different STP class is not a valid tap.
        if (all(p >= 0) && all(p < int2(imageSize)) &&
            edgeWeight(b - p, c - p) + edgeWeight(c - p, a - p) +
            edgeWeight(a - p, b - p) == area) {
            uint4 candidate = readTexel(p);
            if (candidate.a == center.a) sampleBits = candidate;
        }
        sum += sampleBits.rgb;
    }
    return int3((sum + count / 2) / count);
}
float4 main(Input input) : SV_Target0 {
    int3 color = int3(floor(input.color + 0.5));
    float2 uv = input.uv.xy / input.uv.z;
    int2 texel = int2(floor(uv + 0.5));
    int i = input.firstCorner;
    if (i == -2) {
        int2 pixel = int2(input.position.xy) - origin;
        float4 endpoints = asfloat(corners[3]);
        if (any(corners[2].xy != corners[2].zw) ||
            any(endpoints != float4(corners[0].xy, corners[1].xy))) {
            // Follow the actual polygon edge, not a staircase of enlarged pixels.
            float2 delta = endpoints.zw - endpoints.xy;
            bool horizontal = abs(delta.x) >= abs(delta.y);
            float2 offset = float2(pixel) * corners[2].xy / corners[2].zw - endpoints.xy;
            float span = horizontal ? delta.x : delta.y;
            float t = span == 0 ? 0 : saturate((horizontal ? offset.x : offset.y) / span);
            float2 distance = offset - t * delta;
            if (any(distance < -0.5) || any(distance >= 0.5)) discard;
            color = int3(lerp(float3(tints[0].rgb), float3(tints[1].rgb), t));
        } else {
            int2 delta = corners[1].xy - corners[0].xy;
            bool horizontal = abs(delta.x) >= abs(delta.y);
            int2 traveled = abs(pixel - corners[0].xy);
            int steps = max(abs(delta.x), abs(delta.y));
            int progress = horizontal ? traveled.x : traveled.y;
            int divisor = max(steps, 1);
            int2 rounding = int2(sign(float2(delta))) * (steps / 2);
            int2 samplePoint = corners[0].xy + (delta * progress + rounding) / divisor;
            if (progress > steps || any(pixel != samplePoint)) discard;
            color = tints[0].rgb + (tints[1].rgb - tints[0].rgb) * progress / divisor;
        }
    } else if (i >= 0) {
        int2 p = int2(input.position.xy) - origin;
        int4 a = corners[i], b = corners[i + 1], c = corners[i + 2];
        int x = edgeWeight(b.xy - p, c.xy - p);
        int y = edgeWeight(c.xy - p, a.xy - p);
        int z = edgeWeight(a.xy - p, b.xy - p);
        int area = x + y + z;
        color = (tints[i].rgb * x + tints[i + 1].rgb * y +
                 tints[i + 2].rgb * z + area / 2) / area;
        texel = (a.zw * x + b.zw * y + c.zw * z + area / 2) / area;
    }
    bool composite = translucent != 0;
    float coverage = 1;
    int fade = color.r;
    bool empty = textured == 0;
    if (textured != 0) {
        float2 dx = ddx(uv), dy = ddy(uv);
        if (any(texel < 0) || any(texel >= int2(imageSize))) discard;
        uint4 sampleBits;
        if ((textured & 4) != 0) sampleBits = glyphColor(uv, texel, coverage);
        else sampleBits = readTexel(texel);
        empty = sampleBits.a == 0;
        if (empty && blend != 4) discard;
        composite = composite && (blendAll != 0 || sampleBits.a < 255);
        int3 sampled = int3(sampleBits.rgb);
        if (taps > 1) sampled = roomColor(uv, i == 1 || i == -3 ? 1 : 0, sampleBits, dx, dy);
        int3 channels = (sampled >> 3) << 3;
        color = rawTexture != 0 || blend == 4 ? channels : (channels * color) >> 7;
    }
    if (dither != 0) {
        static const int offsets[16] = {
            -4, 0, -3, 1, 2, -2, 3, -1,
            -3, 1, -4, 0, 3, -1, 2, -2
        };
        uint2 pixel = uint2(input.position.xy);
        color += offsets[(pixel.y & 3) * 4 + ((pixel.x - ditherOriginX) & 3)];
    }
    color = clamp(color, 0, 255) >> 3;
    float4 old = 0;
    int3 destination = 0;
    if (composite || coverage < 1) {
        old = previous.SampleLevel(
            previousSampler, input.position.xy / targetSize, 0);
        destination = int3(floor(old.rgb * 255.0 + 0.5)) >> 3;
    }
    if (composite) {
        if (opacity >= 0) color = (destination * (65536 - opacity) + color * opacity) >> 16;
        else if (blend == 0) color = (destination + color) >> 1;
        else if (blend == 1) color = min(31, destination + color);
        else if (blend == 2) color = max(0, destination - color);
        else if (blend == 3) color = min(31, destination + color / 4);
        else {
            // A hole carries the prior column pixel. Only marked pixels
            // pass through the two weighted blends again.
            if (empty) {
                if (old.a == 0.0 || old.a >= 254.0 / 255.0) discard;
                color = destination;
            }
            int inverse = (135 - fade) & 255;
            color = min(31, ((destination * inverse) >> 7) + ((color * ((fade + 7) & 255)) >> 7));
        }
    }
    if (coverage < 1) color = int3(round(lerp(float3(destination), float3(color), coverage)));
    int3 expanded = (color << 3) | (color >> 2);
    float alpha = blend == 4 && composite ? 128.0 : (edgeMask ? 254.0 : 255.0);
    return float4(float3(expanded), alpha) / 255.0;
}
)";

inline constexpr char kScreenVertex[] = R"(
float4 main(uint id : SV_VertexID) : SV_Position {
    return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1);
}
)";

inline constexpr char kEdges[] = R"(
Texture2D<float4> picture : register(t0, space2);
SamplerState pointSampler : register(s0, space2);
cbuffer Screen : register(b0, space3) { float4 area; };
float4 sampleAt(float2 pixel) {
    return picture.SampleLevel(pointSampler, pixel / area.zw, 0);
}
float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float4 main(float4 p : SV_Position) : SV_Target0 {
    float4 c = sampleAt(p.xy);
    // Only opaque 3D faces carry this temporary marker. Never filter HUD,
    // text, effects or the interior of an axis-aligned edge.
    if (round(c.a * 255) != 254) return c;
    float3 n = sampleAt(p.xy + float2(0, -1)).rgb;
    float3 s = sampleAt(p.xy + float2(0, 1)).rgb;
    float3 w = sampleAt(p.xy + float2(-1, 0)).rgb;
    float3 e = sampleAt(p.xy + float2(1, 0)).rgb;
    float diagonal = min(abs(luma(n - s)), abs(luma(e - w)));
    float weight = 0.5 * smoothstep(0.08, 0.32, diagonal);
    return float4(lerp(c.rgb, (n + s + e + w) * 0.25, weight), 1);
}
)";

inline constexpr char kCrt[] = R"(
Texture2D<float4> picture : register(t0, space2);
SamplerState pictureSampler : register(s0, space2);
cbuffer Screen : register(b0, space3) { float4 area; float4 crop; };
float4 main(float4 p : SV_Position) : SV_Target0 {
    float2 local = p.xy - area.xy;
    float2 texel = clamp(local / area.zw * crop.zw, 0.5, crop.zw - 0.5);
    float2 uv = (texel + crop.xy) / (crop.zw + 2 * crop.xy);
    float3 rgb = picture.SampleLevel(pictureSampler, uv, 0).rgb;
    // Anchor the grille to output pixels, independent of the camera and
    // internal resolution. Both modulations average to unity.
    float scan = 1.0 - 0.095 * cos(local.y * (6.2831853 * 224.0 / area.w));
    uint channel = uint(local.x) % 3;
    float3 mask = float3(channel == 0, channel == 1, channel == 2);
    rgb *= scan * (0.97 + 0.09 * mask);
    return float4(saturate(rgb), 1);
}
)";

}  // namespace VS::Render::native_shaders
