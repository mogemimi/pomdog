// Copyright mogemimi. Distributed under the MIT license.

// glsl_vs applies GLSL.std.450 instructions in a vertex function and passes
// the results to its varyings.

struct VSOutput {
    float4 Position : SV_Position;
    [[vk::location(0)]] float4 Rounding : TEXCOORD0;
    [[vk::location(1)]] float4 Exponential : TEXCOORD1;
    [[vk::location(2)]] float4 Geometric : TEXCOORD2;
    [[vk::location(3)]] float4 Mixed : TEXCOORD3;
};

[shader("vertex")]
VSOutput glsl_vs(
    [[vk::location(0)]] float4 a : POSITION,
    [[vk::location(1)]] float4 b : TEXCOORD0,
    [[vk::location(2)]] int4 i : TEXCOORD1)
{
    VSOutput output;
    output.Position = float4(a.xy, 0.5, 1);
    output.Rounding = ceil(a * 4) + trunc(b * 4) * 32 + round(a * 7) * 1024 + sign(b - 0.5) * 32768;
    output.Exponential = log(abs(a) + 0.5) + exp2(b) + log2(abs(b) + 0.25);
    output.Geometric = float4(cross(a.xyz, b.xyz) + reflect(a.xyz, normalize(b.xyz)), distance(a, b));
    output.Mixed = float4(max(i, 2) * 100 + min(i, 1) * 10 + sign(i - 2)) + fma(a, b, a) + radians(a) * 10 + degrees(b) / 64;
    return output;
}
