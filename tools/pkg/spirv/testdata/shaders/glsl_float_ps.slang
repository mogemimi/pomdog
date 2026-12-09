// Copyright mogemimi. Distributed under the MIT license.

// glsl_float_ps applies the floating-point GLSL.std.450 instructions to its
// varyings, samples a texture with a LOD bias, and tests for NaN and
// infinity. The inputs of the rounding instructions come from one
// multiplication or subtraction, so the converted and the reference shaders
// round the same values.

[[vk::binding(0, 0)]]
Sampler2D tex;

float4 roundEven(float4 x)
{
    // Slang has no roundEven, so emit RoundEven directly.
    return spirv_asm {
        result:$$float4 = OpExtInst glsl450 RoundEven $x;
    };
}

[shader("fragment")]
void glsl_float_ps(
    [[vk::location(0)]] float4 a : TEXCOORD0,
    [[vk::location(1)]] float4 b : TEXCOORD1,
    [[vk::location(2)]] float4 c : TEXCOORD2,
    [[vk::location(3)]] float s : TEXCOORD3,
    [[vk::location(0)]] out float4 o0 : SV_Target0,
    [[vk::location(1)]] out float4 o1 : SV_Target1,
    [[vk::location(2)]] out float4 o2 : SV_Target2,
    [[vk::location(3)]] out float4 o3 : SV_Target3,
    [[vk::location(4)]] out float4 o4 : SV_Target4,
    [[vk::location(5)]] out float4 o5 : SV_Target5,
    [[vk::location(6)]] out float4 o6 : SV_Target6,
    [[vk::location(7)]] out float4 o7 : SV_Target7)
{
    o0 = ceil(a * 4) + trunc(b * 4) * 32;
    o1 = round(c * 7) + roundEven(a * 8) * 32 + sign(b - 0.5) * 1024;
    o2 = log(abs(a) + 0.5) + exp2(b) + log2(abs(c) + 0.25);
    o3 = fma(a, b, c) + radians(b) + degrees(c) / 64;
    o4 = float4(cross(a.xyz, b.xyz), distance(a, b));
    o5 = float4(reflect(a.xyz, normalize(b.xyz)), distance(a.w, c.w));
    o5 += tex.SampleBias(a.xy, s * 4 - 2);
    o6 = float4(ceil(s * 4), sign(s - 0.5), exp2(s), fma(s, a.x, b.x));

    // The varyings hold no NaN or infinity, so build them from the bits of
    // a: an exponent of all ones makes a NaN, or an infinity without the
    // mantissa. Select the bits as integers, because Metal compiles with fast
    // math, which lets it assume that floating-point values are neither NaN
    // nor infinite.
    uint4 special = (asuint(a) | 0x7f800000) & select(b < 0.5, 0xffffffff, 0xff800000);
    float4 x = asfloat(select(c < 0.25, asuint(a), special));
    o7 = select(isnan(x), 1.0, 0.0) + select(isinf(x), 2.0, 0.0);
    o7.xy += float2(length(s - 0.5), normalize(s - 0.5)) * 4;
}
