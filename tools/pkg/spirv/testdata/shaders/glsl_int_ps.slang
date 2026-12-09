// Copyright mogemimi. Distributed under the MIT license.

// glsl_int_ps applies the integer GLSL.std.450 instructions to flat varyings
// and to integers that change across the triangle.

[shader("fragment")]
void glsl_int_ps(
    [[vk::location(0)]] nointerpolation int4 i : TEXCOORD0,
    [[vk::location(1)]] nointerpolation uint4 u : TEXCOORD1,
    [[vk::location(2)]] float4 a : TEXCOORD2,
    [[vk::location(0)]] out int4 o0 : SV_Target0,
    [[vk::location(1)]] out uint4 o1 : SV_Target1,
    [[vk::location(2)]] out int4 o2 : SV_Target2,
    [[vk::location(3)]] out uint4 o3 : SV_Target3)
{
    int4 j = int4(floor(a * 8)) - i;
    uint4 v = uint4(abs(j)) + u;
    o0 = max(j, i - 2) * 100 + min(j, 2 - i) * 10 + sign(j) + abs(j) * 1000 + clamp(j, -3, 3) * 10000;
    o1 = max(v, u * 2) * 100 + min(v, u + 1) * 10 + clamp(v, 1, 6);
    o2 = int4(max(j.x, i.y), min(j.y, i.z), sign(j.z), clamp(j.w, -1, 2));
    o3 = uint4(max(v.x, u.y), min(v.y, u.z), clamp(v.z, 1u, 3u), v.w);
}
