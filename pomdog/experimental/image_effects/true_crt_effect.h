// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/export.h"
#include "pomdog/basic/types.h"
#include "pomdog/experimental/image_effects/image_effect_base.h"
#include "pomdog/math/vector2.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <array>
#include <functional>
#include <memory>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::gpu {
class ConstantBuffer;
class GraphicsDevice;
class PipelineState;
class RenderTarget2D;
class SamplerState;
} // namespace pomdog::gpu

namespace pomdog::vfs {
class FileSystemContext;
} // namespace pomdog::vfs

namespace pomdog {
class Error;
} // namespace pomdog

namespace pomdog {

/// Selects how the image travels to the screen in TrueCrtEffect.
enum class TrueCrtSignal : u8 {
    /// Sends red, green, and blue on separate wires, so the colors stay exact.
    RGB,

    /// Sends brightness and color on separate wires. Color loses detail and
    /// bleeds sideways.
    SVideo,

    /// Mixes brightness and color into one wire. On top of the color bleed of
    /// S-Video, fine detail turns into rainbow colors, and colored edges show
    /// dots that crawl when the phase shifts each frame.
    Composite,
};

/// Selects how the composite decoder of TrueCrtEffect separates brightness
/// and color.
enum class TrueCrtCombFilter : u8 {
    /// Separates them within each row with a notch filter around the subcarrier.
    None,

    /// Subtracts the row above, which blurs color over 2 rows.
    TwoLine,

    /// Subtracts the average of the rows above and below, which blurs color
    /// over 3 rows but keeps it centered.
    ThreeLine,
};

/// Holds the look of TrueCrtEffect.
///
/// Beam widths are in source rows. Out-of-range values are clamped when the
/// effect draws.
struct POMDOG_EXPORT TrueCrtParameters final {
    /// Specifies how strongly scanlines show, from 0.0 (plain upscale) to 1.0.
    ///
    /// The effect also fades scanlines out as the display drops from 4 to 2
    /// output pixels per source row, where they would alias into uneven bands.
    /// The fade counts physical pixels, whatever the PostProcessCompositor
    /// pixel ratio is.
    f32 scanlineStrength = 1.0f;

    /// Specifies the half-width of the beam for a black row, from 0.05 to 1.0.
    ///
    /// Smaller values leave darker gaps between dim rows.
    f32 beamWidthMin = 0.6f;

    /// Specifies the half-width of the beam for a fully lit row, from 0.05 to 1.0.
    ///
    /// At 1.0, bright rows merge into a nearly even surface. Each output pixel
    /// reads only its two nearest rows, so a beam cannot reach farther.
    f32 beamWidthMax = 1.0f;

    /// Specifies how sharp the edges between source pixels are, from 1.0 up.
    ///
    /// 1.0 is linear filtering. Larger values move toward nearest-neighbor
    /// filtering. The effect uses it horizontally, and vertically where it
    /// fades scanlines out. S-Video and composite signals blur each row by
    /// themselves, so with them only the vertical use remains.
    f32 sharpness = 2.0f;

    /// Specifies the strength of the RGB aperture grille mask, from 0.0 (off) to 1.0.
    ///
    /// Each stripe is the PostProcessCompositor pixel ratio, rounded to whole
    /// output pixels, wide, and the mask repeats every 3 stripes. Lower it or
    /// turn it off when the output is scaled again after this pass, for
    /// example when a browser scales the canvas.
    f32 maskStrength = 0.3f;

    /// Specifies how much the screen bends along x and y. Zero is flat.
    Vector2 curvature = Vector2{0.03f, 0.04f};

    /// Specifies the radius of the screen corners as a fraction of the display height.
    f32 cornerRadius = 0.03f;

    /// Specifies a gain on the final linear color.
    f32 brightness = 1.0f;

    /// Specifies how far red lands from green at the display edges, in source pixels.
    ///
    /// Blue lands the same distance on the other side. The shift grows with
    /// the square of the distance from the center, so the middle stays sharp.
    /// Positive values move red outward and blue toward the center. Any
    /// nonzero value switches the CRT pass to a variant that reads 6 samples
    /// instead of 2.
    Vector2 misconvergence = Vector2{0.0f, 0.0f};

    /// Specifies how much light spreads around bright areas, from 0.0 (off) up.
    ///
    /// Zero skips the glow passes.
    f32 glowStrength = 0.2f;

    /// Specifies the brightness where the glow starts, from 0.0 to 0.95.
    ///
    /// The effect compares it with the brightest channel of each source pixel
    /// before gamma decoding. Only light above it spreads, and the amount grows
    /// toward full brightness.
    f32 glowThreshold = 0.5f;

    /// Specifies the spread of the glow in source pixels, from 0.5 to 6.0.
    ///
    /// It is the standard deviation of the Gaussian blur.
    f32 glowRadius = 2.0f;

    /// Specifies how the image travels to the screen.
    ///
    /// S-Video and composite add two passes that encode the source into an
    /// NTSC-style signal and decode it again. The signal spans 170 2/3
    /// subcarrier cycles per row, as in the 256- and 320-pixel modes of
    /// common home game consoles.
    TrueCrtSignal signal = TrueCrtSignal::RGB;

    /// Specifies how far color bleeds sideways in source pixels, from 0.0 to 4.0.
    ///
    /// It is the standard deviation of a Gaussian blur on chroma, on top of
    /// the blur that decoding always adds. It has no effect with RGB.
    f32 chromaBlur = 0.5f;

    /// Specifies how far the subcarrier phase moves from one row to the next,
    /// in cycles, from 0.0 to 1.0.
    ///
    /// It shapes the composite crosstalk: 0 lines the patterns up into
    /// vertical stripes, 1/3 slants them, and 1/2 alternates them row by row.
    f32 rowPhaseShift = 1.0f / 3.0f;

    /// Specifies how far the subcarrier phase moves each frame, in cycles,
    /// from 0.0 to 1.0.
    ///
    /// Nonzero values make the composite crosstalk crawl. The phase moves
    /// once each time the effect draws, except that it holds for one draw in
    /// every 60. The hold keeps patterns that flip every frame, as with 1/2,
    /// out of step with the polarity inversion of LCD panels, which can
    /// otherwise leave flickering image retention on the monitor.
    f32 framePhaseShift = 1.0f / 3.0f;

    /// Specifies the comb filter of the composite decoder.
    ///
    /// A comb filter takes color from the difference between neighboring
    /// rows, so luma keeps its detail and areas that repeat from row to row
    /// lose their rainbow colors. It expects the subcarrier phase to flip from
    /// row to row, as with a rowPhaseShift of 1/2. Other shifts leave dots in
    /// luma and weaken or shift colors, as on a real set. It has no effect
    /// with RGB or S-Video, and it makes the composite passes read 3 rows.
    TrueCrtCombFilter combFilter = TrueCrtCombFilter::None;

    /// Returns parameters for a consumer television fed by S-Video.
    [[nodiscard]] static TrueCrtParameters
    createSVideoTV() noexcept;

    /// Returns parameters for a consumer television fed by composite video.
    ///
    /// It looks the same as createSVideoTV apart from the signal.
    [[nodiscard]] static TrueCrtParameters
    createCompositeTV() noexcept;

    /// Returns parameters for a consumer television with a three-line comb
    /// filter fed by composite video.
    ///
    /// The source follows broadcast NTSC timing, where the subcarrier phase
    /// flips every row and every frame, as the comb filter expects. Otherwise
    /// it looks the same as createCompositeTV.
    [[nodiscard]] static TrueCrtParameters
    createCombFilterTV() noexcept;

    /// Returns parameters for createCombFilterTV with the crosstalk held still.
    ///
    /// Without a phase shift from frame to frame, the effect changes the
    /// image only where the source changes and adds no flicker of its own.
    /// It suits long play sessions on LCD monitors.
    [[nodiscard]] static TrueCrtParameters
    createFlickerFreeTV() noexcept;
};

/// Upscales a low-resolution image to look like a CRT screen.
///
/// Each source row becomes the center of a scanline whose beam widens with
/// brightness, so scanlines stay aligned with pixel art at any output size.
/// The RGB mask follows output pixel columns instead. The effect fits the
/// source into the viewport with square pixels, centers it, and fills the
/// rest with black.
///
/// For the glow, preRender extracts the bright parts of the source into a
/// half-resolution target and blurs it there, and the CRT pass adds one
/// sample of it. For S-Video and composite, preRender also passes the source
/// through the signal, and the CRT pass reads the decoded image instead.
///
/// The default parameters describe a sharp RGB monitor.
///
/// Give it the low-resolution image directly, as the only effect in its
/// PostProcessCompositor. Earlier effects in the same chain write
/// viewport-sized targets, and later effects would resample the mask. The
/// image must have the size given to initialize or setSourceSize.
class POMDOG_EXPORT TrueCrtEffect final
    : public ImageEffectBase
    , public ImageEffectPreRenderable {
private:
    std::shared_ptr<gpu::SamplerState> samplerState_;
    std::shared_ptr<gpu::PipelineState> pipelineState_;
    std::shared_ptr<gpu::PipelineState> convergencePipeline_;
    std::shared_ptr<gpu::PipelineState> glowExtractPipeline_;
    std::shared_ptr<gpu::PipelineState> glowBlurXPipeline_;
    std::shared_ptr<gpu::PipelineState> glowBlurYPipeline_;
    std::shared_ptr<gpu::PipelineState> signalSeparatePipeline_;
    std::shared_ptr<gpu::PipelineState> signalCombPipeline_;
    std::shared_ptr<gpu::PipelineState> signalDecodePipeline_;
    std::shared_ptr<gpu::ConstantBuffer> constantBufferTrueCrt_;
    std::array<std::shared_ptr<gpu::RenderTarget2D>, 2> glowTargets_;
    std::shared_ptr<gpu::RenderTarget2D> signalTarget_;
    std::shared_ptr<gpu::RenderTarget2D> decodedTarget_;
    TrueCrtParameters parameters_;
    u64 frameCount_ = 0;
    i32 sourceWidth_ = 0;
    i32 sourceHeight_ = 0;

public:
    /// Initializes the effect for a source of sourceWidth by sourceHeight
    /// pixels by loading shaders and creating GPU resources.
    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        const std::shared_ptr<vfs::FileSystemContext>& fs,
        const std::shared_ptr<gpu::GraphicsDevice>& graphicsDevice,
        i32 sourceWidth,
        i32 sourceHeight);

    /// Changes the source size and recreates the glow and signal targets to match.
    [[nodiscard]] std::unique_ptr<Error>
    setSourceSize(
        gpu::GraphicsDevice& graphicsDevice,
        i32 sourceWidth,
        i32 sourceHeight);

    /// Sets the parameters used from the next draw.
    void setParameters(const TrueCrtParameters& parameters) noexcept;

    /// Returns the parameters set by setParameters.
    [[nodiscard]] const TrueCrtParameters&
    getParameters() const noexcept;

    /// Uploads the parameters and sizes to the constant buffer, and advances
    /// the subcarrier phase by one frame unless the phase holds.
    void updateGPUResources() override;

    /// Draws the signal and glow targets from the source. Skips the signal
    /// passes for RGB and the glow passes when the glow strength is zero.
    void preRender(
        gpu::CommandList& commandList,
        const std::shared_ptr<gpu::RenderTarget2D>& source,
        const std::shared_ptr<gpu::ConstantBuffer>& constantBuffer,
        const std::function<void()>& draw) override;

    /// Applies the effect to the source render target.
    void apply(
        gpu::CommandList& commandList,
        const std::shared_ptr<gpu::RenderTarget2D>& source,
        const std::shared_ptr<gpu::ConstantBuffer>& constantBuffer) override;
};

} // namespace pomdog
