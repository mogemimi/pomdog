// Copyright mogemimi. Distributed under the MIT license.

struct ImageEffectConstants {
    float2 RenderTargetPixelSize;
    float2 RcpFrame;

    // Output pixels per pattern pixel, at least 1.
    float PixelRatio;
};

struct TrueCrtBlock {
    // {xy} = source size in pixels, {zw} = 1 / source size
    float4 SourceSize;

    // {xy} = glow target size in pixels, {zw} = 1 / glow target size
    float4 GlowSize;

    // {x} = beam width of a dark row, {y} = beam width of a lit row,
    // {z} = scanline strength, {w} = horizontal sharpness
    float4 Beam;

    // {x} = mask value on the stripe of a channel, {y} = brightness,
    // {z} = vertical sharpness, {w} = mask value off the stripe
    float4 Mask;

    // {xy} = curvature, {z} = corner radius, {w} = unused
    float4 Geometry;

    // {x} = glow strength, {y} = glow threshold,
    // {z} = glow radius in glow texels, {w} = blur tap spacing in glow texels
    float4 Glow;

    // {xy} = shift of red from green at the display edges in source pixels,
    // {zw} = unused
    float4 Convergence;

    // {xy} = signal target size in samples, {zw} = 1 / signal target size
    float4 SignalSize;

    // {x} = subcarrier phase shift per row in cycles,
    // {y} = subcarrier phase of this frame in cycles,
    // {z} = 0 for composite and 1 for S-Video,
    // {w} = chroma blur radius in signal samples
    float4 Signal;

    // {xyz} = weights of the rows above, at, and below the sample in the
    // comb filter, {w} = unused
    float4 Comb;
};

[[vk::binding(0, 0)]]
ConstantBuffer<ImageEffectConstants> imageEffectCb;

[[vk::binding(1, 0)]]
ConstantBuffer<TrueCrtBlock> cb;

[[vk::binding(0, 1)]]
Sampler2D in_Texture;

// NOTE: The CRT pass reads the blurred glow here. The glow passes do not use it.
[[vk::binding(1, 1)]]
Sampler2D in_GlowTexture;

// NOTE: The blur reads this many texels on each side of the center.
static const int GlowBlurTaps = 6;

float3 ToLinear(float3 color)
{
    return pow(max(color, float3(0.0, 0.0, 0.0)), float3(2.2, 2.2, 2.2));
}

float3 ToGamma(float3 color)
{
    return pow(max(color, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
}

// Bends the display like the face of a tube. uv is [0, 1] across the display.
float2 WarpScreen(float2 uv, float2 curvature)
{
    float2 p = uv * 2.0 - 1.0;
    p *= float2(1.0 + (p.y * p.y) * curvature.x, 1.0 + (p.x * p.x) * curvature.y);
    return p * 0.5 + 0.5;
}

// Returns 1 inside the display with rounded corners and 0 outside, with a soft
// edge one pattern pixel wide. radius is in output pixels.
float ScreenFrame(float2 uv, float2 displaySize, float radius)
{
    float2 p = abs(uv - 0.5) * displaySize;
    float2 q = p - (displaySize * 0.5 - radius);
    float d = length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - radius;
    return saturate(0.5 - d / imageEffectCb.PixelRatio);
}

// Moves the fraction between two source pixels toward the nearer one.
// A sharpness of 1 keeps linear filtering.
float SharpenFraction(float t, float sharpness)
{
    return saturate((t - 0.5) * sharpness + 0.5);
}

// Returns the light that a beam adds at distance d, in rows, from its center.
// width is the half-width of the beam in rows.
float3 BeamProfile(float d, float3 width)
{
    float3 rcpWidth = 1.0 / width;
    float3 t = saturate(d * rcpWidth);
    float3 falloff = 1.0 - t * t;

    // NOTE: The area under the profile is 16/15 * width. Dividing by it makes a
    // row emit the same light at any width, so thin beams in dark areas leave
    // gaps without darkening the image on average.
    return falloff * falloff * ((15.0 / 16.0) * rcpWidth);
}

// Returns the aperture grille mask for an output pixel column. The mask repeats
// red, green, and blue stripes, each the pixel ratio rounded to whole output
// pixels wide. Each channel takes lit on its own stripe and dark on the other two.
float3 ApertureGrille(float outputX, float lit, float dark)
{
    // NOTE: floor(x + 0.5) rounds halves up on every backend, where round()
    // may round them to even. A 150% display gets 2-pixel stripes.
    float stripeWidth = floor(imageEffectCb.PixelRatio + 0.5);
    float column = floor(outputX / stripeWidth);
    float phase = column - 3.0 * floor(column / 3.0);
    float3 stripe = float3(
        step(phase, 0.5),
        step(abs(phase - 1.0), 0.5),
        step(1.5, phase));
    return lerp(float3(dark, dark, dark), float3(lit, lit, lit), stripe);
}

// Returns the linear light of the scanned image at uv, which is [0, 1] across
// the display. scanline blends from plain filtering (0) to beams (1).
float3 ScanImage(float2 uv, float scanline)
{
    float2 sourceSize = cb.SourceSize.xy;
    float2 rcpSourceSize = cb.SourceSize.zw;

    // NOTE: Source pixel centers sit at half-integer coordinates. Each output
    // pixel reads the two source rows above and below it.
    float2 sourcePosition = uv * sourceSize - 0.5;
    float2 sourceCell = floor(sourcePosition);
    float2 fraction = sourcePosition - sourceCell;

    float u = (sourceCell.x + SharpenFraction(fraction.x, cb.Beam.w) + 0.5) * rcpSourceSize.x;
    float v0 = (sourceCell.y + 0.5) * rcpSourceSize.y;
    float v1 = v0 + rcpSourceSize.y;

    float3 encoded0 = in_Texture.SampleLevel(float2(u, v0), 0.0).rgb;
    float3 encoded1 = in_Texture.SampleLevel(float2(u, v1), 0.0).rgb;
    float3 color0 = ToLinear(encoded0);
    float3 color1 = ToLinear(encoded1);

    // NOTE: Bright rows draw wider beams. The width follows the encoded value,
    // which is closer to perceived brightness than linear light.
    float3 width0 = lerp(cb.Beam.xxx, cb.Beam.yyy, encoded0);
    float3 width1 = lerp(cb.Beam.xxx, cb.Beam.yyy, encoded1);

    // NOTE: The clamp sampler repeats the edge rows outside the source. No beam
    // lies there, so drop those rows from the beam sum.
    float inside0 = step(0.0, sourceCell.y);
    float inside1 = step(sourceCell.y + 2.0, sourceSize.y);
    float3 beam = color0 * (inside0 * BeamProfile(fraction.y, width0)) +
        color1 * (inside1 * BeamProfile(1.0 - fraction.y, width1));

    float3 filtered = lerp(color0, color1, SharpenFraction(fraction.y, cb.Mask.z));
    return lerp(filtered, beam, scanline);
}

// Returns 1 inside the scanned area and 0 outside, with a soft edge one pattern
// pixel wide. displaySize is in output pixels.
float RasterEdge(float2 uv, float2 displaySize)
{
    float2 coverage = saturate(min(uv, 1.0 - uv) * (displaySize / imageEffectCb.PixelRatio) + 0.5);
    return coverage.x * coverage.y;
}

// Holds where an output pixel falls on the display.
struct CrtPixel {
    // Position on the bent display, [0, 1] across it.
    float2 uv;

    // Size of the display in output pixels.
    float2 displaySize;

    // Position in output pixels.
    float2 outputPixel;

    // Coverage of the screen frame, 1 inside and 0 outside.
    float frame;

    // Blend from plain filtering (0) to beams (1).
    float scanline;
};

// Places an output pixel on the display.
CrtPixel PlaceCrtPixel(float2 textureCoord)
{
    float2 outputSize = imageEffectCb.RenderTargetPixelSize;
    float2 sourceSize = cb.SourceSize.xy;
    float2 rcpSourceSize = cb.SourceSize.zw;

    // NOTE: Fit the source into the output with square pixels and center it.
    // The reciprocal of the scale comes from the reciprocal sizes, which
    // saves a division per pixel.
    float scale = min(outputSize.x * rcpSourceSize.x, outputSize.y * rcpSourceSize.y);
    float rcpScale = max(sourceSize.x * imageEffectCb.RcpFrame.x, sourceSize.y * imageEffectCb.RcpFrame.y);

    CrtPixel pixel;
    pixel.displaySize = sourceSize * scale;
    pixel.outputPixel = textureCoord * outputSize;
    float2 displayUV = (pixel.outputPixel - (outputSize - pixel.displaySize) * 0.5) * (rcpSourceSize * rcpScale);

    // NOTE: Scanlines use the warped coordinates too, so they bend with the image.
    pixel.uv = WarpScreen(displayUV, cb.Geometry.xy);
    pixel.frame = ScreenFrame(pixel.uv, pixel.displaySize, cb.Geometry.z * pixel.displaySize.y);

    // NOTE: With few output pixels per row, scanlines alias into uneven bands.
    // Fade from 4 pixels per row down to 2 toward the same filtering as the
    // horizontal axis.
    pixel.scanline = cb.Beam.z * saturate(scale * 0.5 - 1.0);
    return pixel;
}

// NOTE: The black around the display, often a quarter of the output, skips
// the samples and the math. FinishCrtPixel gives the same color there, because
// it multiplies by the frame coverage. The samples use SampleLevel, as
// implicit derivatives are undefined after a branch; the textures have one
// mip level, so it reads the same texels.
static const float4 OutsideFrame = float4(0.0, 0.0, 0.0, 1.0);

// Applies the mask, glow, and frame to the scanned linear color and encodes it.
float4 FinishCrtPixel(CrtPixel pixel, float3 color)
{
    color *= ApertureGrille(pixel.outputPixel.x, cb.Mask.x, cb.Mask.w);

    // NOTE: Add the glow after the mask, as light that spreads in the glass
    // over the phosphors, so it also fills the gaps between scanlines.
    float3 glow = in_GlowTexture.SampleLevel(pixel.uv, 0.0).rgb;
    color += (glow * glow) * cb.Glow.x;

    color *= cb.Mask.y * pixel.frame;

    return float4(ToGamma(color), 1.0);
}

[shader("pixel")]
float4 true_crt_effect_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    CrtPixel pixel = PlaceCrtPixel(TextureCoord);
    [branch]
    if (pixel.frame <= 0.0) {
        return OutsideFrame;
    }
    return FinishCrtPixel(pixel, ScanImage(pixel.uv, pixel.scanline));
}

// Draws the CRT pass with red and blue shifted from green.
[shader("pixel")]
float4 true_crt_convergence_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    CrtPixel pixel = PlaceCrtPixel(TextureCoord);
    [branch]
    if (pixel.frame <= 0.0) {
        return OutsideFrame;
    }

    // NOTE: Red and blue land on opposite sides of green, farther apart toward
    // the edges, as with the outer guns of an in-line tube. Each channel reads
    // its own two rows, so this pass takes 6 samples.
    float2 p = pixel.uv * 2.0 - 1.0;
    float2 shift = cb.Convergence.xy * (p * abs(p)) * cb.SourceSize.zw;
    float2 uvRed = pixel.uv - shift;
    float2 uvBlue = pixel.uv + shift;

    // NOTE: The clamp sampler would smear the edge pixels into the gap that a
    // shifted channel leaves, so each channel ends at its own raster edge.
    float3 color = float3(
        ScanImage(uvRed, pixel.scanline).r * RasterEdge(uvRed, pixel.displaySize),
        ScanImage(pixel.uv, pixel.scanline).g,
        ScanImage(uvBlue, pixel.scanline).b * RasterEdge(uvBlue, pixel.displaySize));

    return FinishCrtPixel(pixel, color);
}

// Returns the linear light of a source pixel above the glow threshold.
float3 ExtractBright(float2 uv)
{
    float3 encoded = in_Texture.Sample(uv).rgb;
    float peak = max(encoded.r, max(encoded.g, encoded.b));
    float threshold = cb.Glow.y;
    float amount = saturate((peak - threshold) / (1.0 - threshold));
    return ToLinear(encoded) * amount;
}

// NOTE: The glow targets store the square root of linear light. Eight bits
// in linear light would band in the faint edges of the glow.

// Downsamples the bright parts of the source to the half-resolution glow target.
[shader("pixel")]
float4 true_crt_glow_extract_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    // NOTE: A glow texel covers 2x2 source pixels. Threshold each pixel before
    // averaging, or a one-pixel bright line would average below the threshold.
    float2 offset = cb.SourceSize.zw * 0.5;
    float3 sum = ExtractBright(TextureCoord + float2(-offset.x, -offset.y)) +
        ExtractBright(TextureCoord + float2(offset.x, -offset.y)) +
        ExtractBright(TextureCoord + float2(-offset.x, offset.y)) +
        ExtractBright(TextureCoord + float2(offset.x, offset.y));
    return float4(sqrt(sum * 0.25), 1.0);
}

// Blurs the glow target along texelStep with a Gaussian kernel.
float3 BlurGlow(float2 uv, float2 texelStep)
{
    float radius = cb.Glow.z;

    // NOTE: Wide radii space the taps apart, so the kernel still reaches about
    // 3 standard deviations. Linear filtering covers the texels in between.
    float spacing = cb.Glow.w;

    float3 sum = float3(0.0, 0.0, 0.0);
    float weightSum = 0.0;
    for (int i = -GlowBlurTaps; i <= GlowBlurTaps; ++i) {
        float x = float(i) * spacing;
        float weight = exp(-0.5 * (x * x) / (radius * radius));
        float3 encoded = in_Texture.Sample(uv + texelStep * x).rgb;
        sum += (encoded * encoded) * weight;
        weightSum += weight;
    }
    return sqrt(sum / weightSum);
}

[shader("pixel")]
float4 true_crt_glow_blur_x_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    return float4(BlurGlow(TextureCoord, float2(cb.GlowSize.z, 0.0)), 1.0);
}

[shader("pixel")]
float4 true_crt_glow_blur_y_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    return float4(BlurGlow(TextureCoord, float2(0.0, cb.GlowSize.w)), 1.0);
}

// NOTE: The signal passes model an NTSC-style video signal. It carries
// gamma-encoded YIQ, with I and Q modulated onto a color subcarrier that the
// passes sample 4 times per cycle. Composite adds the subcarrier to luma, so
// the decoder cannot fully tell them apart. S-Video keeps them on separate
// wires.

static const int ChromaBlurTaps = 6;

// Converts gamma-encoded RGB to YIQ with the FCC matrix.
float3 RgbToYiq(float3 rgb)
{
    return float3(
        dot(rgb, float3(0.299, 0.587, 0.114)),
        dot(rgb, float3(0.5959, -0.2746, -0.3213)),
        dot(rgb, float3(0.2115, -0.5227, 0.3112)));
}

// Converts YIQ back to gamma-encoded RGB with the inverse of RgbToYiq.
float3 YiqToRgb(float3 yiq)
{
    return float3(
        dot(yiq, float3(1.0, 0.9561, 0.6208)),
        dot(yiq, float3(1.0, -0.2721, -0.6472)),
        dot(yiq, float3(1.0, -1.1067, 1.7044)));
}

// NOTE: The signal target has unsigned channels. Luma overshoots near edges
// and chroma is signed, so they are stored with an offset: luma from -0.5 to
// 1.5, and I and Q from -1.5 to 1.5.
float3 PackYiq(float3 yiq)
{
    return yiq * float3(0.5, 1.0 / 3.0, 1.0 / 3.0) + float3(0.25, 0.5, 0.5);
}

float3 UnpackYiq(float3 packed)
{
    return (packed - float3(0.25, 0.5, 0.5)) * float3(2.0, 3.0, 3.0);
}

// Returns the source color that signal sample n holds on the row at v. A
// sample averages the source pixels it covers, so every pixel keeps its width
// although a pixel spans a fractional number of samples.
float3 SampleSourceForSignal(float n, float v)
{
    float pixelsPerSample = cb.SourceSize.x * cb.SignalSize.z;
    float samplesPerPixel = cb.SignalSize.x * cb.SourceSize.z;
    float start = n * pixelsPerSample;
    float end = start + pixelsPerSample;

    // NOTE: A sample covers at most two pixels, which meet at boundary when it
    // lies inside the sample. Linear filtering mixes them by coverage.
    float boundary = floor(end);
    float right = saturate((end - boundary) * samplesPerPixel);
    float u = (boundary - 0.5 + right) * cb.SourceSize.z;
    return in_Texture.Sample(float2(u, v)).rgb;
}

// Returns the weight of the sample at offset t, from -4 to 4, in a box filter
// two subcarrier cycles long. The filter removes the subcarrier and every
// multiple of half its frequency.
float TwoCycleWeight(int t)
{
    return (abs(t) == 4) ? (1.0 / 16.0) : (1.0 / 8.0);
}

// Holds one sample of the signal.
struct SignalSample {
    // Luma, which both kinds of wiring carry as is.
    float luma;

    // Chroma modulated onto the subcarrier.
    float modulated;

    // Cosine and sine of the subcarrier at the sample.
    float2 carrier;
};

// Returns the subcarrier phase at the start of a row in cycles.
float RowPhase(float row)
{
    // NOTE: Each row and each frame starts at a shifted phase, which moves
    // the crosstalk patterns from row to row and makes them crawl over time.
    return frac(row * cb.Signal.x + cb.Signal.y);
}

// Returns the cosine and sine of the subcarrier at signal sample m of a row
// whose subcarrier starts at rowPhase cycles.
float2 Subcarrier(float m, float rowPhase)
{
    // NOTE: The subcarrier advances a quarter cycle per sample.
    float angle = 6.28318530718 * frac(rowPhase + m * 0.25);
    return float2(cos(angle), sin(angle));
}

// Returns the subcarrier one sample later, a quarter cycle on. A quarter
// turn swaps the cosine and sine, so the filter loops need no cos or sin.
float2 NextSubcarrier(float2 carrier)
{
    return float2(-carrier.y, carrier.x);
}

// Encodes signal sample m of the source row at v, where the subcarrier is
// carrier.
SignalSample EncodeSignal(float m, float v, float2 carrier)
{
    float3 yiq = RgbToYiq(SampleSourceForSignal(m, v));

    SignalSample result;
    result.carrier = carrier;
    result.luma = yiq.x;
    result.modulated = dot(yiq.yz, carrier);
    return result;
}

// NOTE: The separate passes demodulate the wire that carries color.
// Multiplying by the carrier shifts I and Q down to low frequencies, and the
// two-cycle box filter removes everything at multiples of half the
// subcarrier frequency, which includes flat luma and the image at twice the
// subcarrier frequency. Composite decoders then take luma as the signal minus
// the chroma they found.

// Encodes the source into the signal, then splits the signal back into luma
// and demodulated chroma for the decode pass. S-Video carries color on its
// own wire. Composite separates it within the row, which notches out a band
// around the subcarrier.
[shader("pixel")]
float4 true_crt_signal_separate_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    float2 signalPixel = TextureCoord * cb.SignalSize.xy;
    float n = floor(signalPixel.x);
    float rowPhase = RowPhase(floor(signalPixel.y));

    // NOTE: Luma detail in the notched band turns into rainbow colors, and
    // chroma that changes faster than the band stays in luma as dots along
    // colored edges.
    float separation = cb.Signal.z;
    float2 chroma = float2(0.0, 0.0);
    SignalSample center = { 0.0, 0.0, float2(1.0, 0.0) };
    float2 carrier = Subcarrier(n - 4.0, rowPhase);
    for (int t = -4; t <= 4; ++t) {
        SignalSample current = EncodeSignal(n + float(t), TextureCoord.y, carrier);
        float colorWire = lerp(current.luma + current.modulated, current.modulated, separation);
        chroma += (TwoCycleWeight(t) * 2.0 * colorWire) * current.carrier;
        if (t == 0) {
            center = current;
        }
        carrier = NextSubcarrier(carrier);
    }

    float composite = center.luma + center.modulated;
    float luma = lerp(composite - dot(chroma, center.carrier), center.luma, separation);
    return float4(PackYiq(float3(luma, chroma)), 1.0);
}

// Splits a composite signal like true_crt_signal_separate_ps, but takes chroma
// from a comb filter across neighboring rows.
[shader("pixel")]
float4 true_crt_signal_comb_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    float2 signalPixel = TextureCoord * cb.SignalSize.xy;
    float n = floor(signalPixel.x);
    float row = floor(signalPixel.y);
    float rowStep = cb.SourceSize.w;

    // NOTE: A comb filter expects the subcarrier phase to flip from row to
    // row. Subtracting the neighboring rows then cancels luma that repeats
    // vertically and keeps chroma, so luma keeps its full detail. Where rows
    // differ, their difference leaks into chroma, and colors that change
    // between rows leave dots along the boundary. With any other phase shift
    // between rows, the filter leaves part of chroma in luma.
    float2 chroma = float2(0.0, 0.0);
    SignalSample center = { 0.0, 0.0, float2(1.0, 0.0) };
    float2 carrierAbove = Subcarrier(n - 4.0, RowPhase(row - 1.0));
    float2 carrierHere = Subcarrier(n - 4.0, RowPhase(row));
    float2 carrierBelow = Subcarrier(n - 4.0, RowPhase(row + 1.0));
    for (int t = -4; t <= 4; ++t) {
        float m = n + float(t);
        SignalSample above = EncodeSignal(m, TextureCoord.y - rowStep, carrierAbove);
        SignalSample here = EncodeSignal(m, TextureCoord.y, carrierHere);
        SignalSample below = EncodeSignal(m, TextureCoord.y + rowStep, carrierBelow);
        float colorWire = dot(cb.Comb.xyz, float3(
            above.luma + above.modulated,
            here.luma + here.modulated,
            below.luma + below.modulated));
        chroma += (TwoCycleWeight(t) * 2.0 * colorWire) * here.carrier;
        if (t == 0) {
            center = here;
        }
        carrierAbove = NextSubcarrier(carrierAbove);
        carrierHere = NextSubcarrier(carrierHere);
        carrierBelow = NextSubcarrier(carrierBelow);
    }

    float composite = center.luma + center.modulated;
    float luma = composite - dot(chroma, center.carrier);
    return float4(PackYiq(float3(luma, chroma)), 1.0);
}

// Blurs chroma along the row and converts the signal back to RGB.
[shader("pixel")]
float4 true_crt_signal_decode_ps(
    [[vk::location(0)]] float2 TextureCoord : TEXCOORD0
) : SV_Target0
{
    float radius = cb.Signal.w;

    // NOTE: Wide radii space the taps apart, as in BlurGlow.
    float spacing = max(1.0, radius * 3.0 / float(ChromaBlurTaps));

    float3 center = in_Texture.Sample(TextureCoord).rgb;
    float2 chroma = float2(0.0, 0.0);
    float weightSum = 0.0;
    for (int i = -ChromaBlurTaps; i <= ChromaBlurTaps; ++i) {
        float x = float(i) * spacing;
        float weight = exp(-0.5 * (x * x) / (radius * radius));
        chroma += in_Texture.Sample(TextureCoord + float2(x * cb.SignalSize.z, 0.0)).gb * weight;
        weightSum += weight;
    }

    // NOTE: Packing is linear, so the packed values average like the signal.
    float3 yiq = UnpackYiq(float3(center.r, chroma / weightSum));
    return float4(saturate(YiqToRgb(yiq)), 1.0);
}
