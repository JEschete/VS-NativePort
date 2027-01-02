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
    uint2 padding;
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
float4 main(Input input) : SV_Target0 {
    int3 color = int3(floor(input.color + 0.5));
    int2 texel = int2(floor(input.uv.xy / input.uv.z + 0.5));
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
    int fade = color.r;
    bool empty = textured == 0;
    if (textured != 0) {
        if (any(texel < 0) || any(texel >= int2(imageSize))) discard;
        float4 sampleValue = image.SampleLevel(
            imageSampler, (float2(texel) + 0.5) / float2(imageSize), 0);
        uint4 sampleBits = uint4(floor(sampleValue * 255.0 + 0.5));
        if (textured == 2) {
            uint index = sampleBits.r;
            uint word = words[index >> 2][index & 3];
            sampleBits = uint4((word & 31) << 3, ((word >> 5) & 31) << 3,
                               ((word >> 10) & 31) << 3,
                               word == 0 ? 0 : (word & 0x8000) ? 128 : 255);
        }
        empty = sampleBits.a == 0;
        if (empty && blend != 4) discard;
        composite = composite && (blendAll != 0 || sampleBits.a < 255);
        int3 channels = int3(sampleBits.rgb >> 3) << 3;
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
    if (composite) {
        float4 old = previous.SampleLevel(
            previousSampler, input.position.xy / targetSize, 0);
        int3 destination = int3(floor(old.rgb * 255.0 + 0.5)) >> 3;
        if (opacity >= 0) color = (destination * (65536 - opacity) + color * opacity) >> 16;
        else if (blend == 0) color = (destination + color) >> 1;
        else if (blend == 1) color = min(31, destination + color);
        else if (blend == 2) color = max(0, destination - color);
        else if (blend == 3) color = min(31, destination + color / 4);
        else {
            // A hole carries the prior column pixel. Only marked pixels
            // pass through the two weighted blends again.
            if (empty) {
                if (old.a == 0.0 || old.a == 1.0) discard;
                color = destination;
            }
            int inverse = (135 - fade) & 255;
            color = min(31, ((destination * inverse) >> 7) + ((color * ((fade + 7) & 255)) >> 7));
        }
    }
    int3 expanded = (color << 3) | (color >> 2);
    return float4(float3(expanded) / 255.0, blend == 4 && composite ? 128.0 / 255.0 : 1.0);
}
)";

}  // namespace VS::Render::native_shaders
