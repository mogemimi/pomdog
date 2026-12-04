// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/game_host_metal.h"
#include "pomdog/application/backends/frame_rate_limiter.h"
#include "pomdog/application/backends/system_event_queue.h"
#include "pomdog/application/backends/system_events.h"
#include "pomdog/application/cocoa/game_window_cocoa.h"
#include "pomdog/application/cocoa/keyboard_cocoa.h"
#include "pomdog/application/cocoa/mouse_cocoa.h"
#include "pomdog/application/game.h"
#include "pomdog/application/game_host_options.h"
#include "pomdog/audio/openal/audio_engine_al.h"
#include "pomdog/chrono/apple/time_source_apple.h"
#include "pomdog/chrono/detail/game_clock_impl.h"
#include "pomdog/chrono/duration.h"
#include "pomdog/chrono/time_point.h"
#include "pomdog/filesystem/file_system.h"
#include "pomdog/gpu/backends/command_queue_immediate.h"
#include "pomdog/gpu/command_queue.h"
#include "pomdog/gpu/graphics_device.h"
#include "pomdog/gpu/metal/frame_counter.h"
#include "pomdog/gpu/metal/graphics_context_metal.h"
#include "pomdog/gpu/metal/graphics_device_metal.h"
#include "pomdog/gpu/metal/metal_format_helper.h"
#include "pomdog/gpu/present_mode.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/input/backends/keyboard_impl.h"
#include "pomdog/input/backends/mouse_impl.h"
#include "pomdog/input/gamepad_service.h"
#include "pomdog/input/iokit/gamepad_iokit.h"
#include "pomdog/input/key_state.h"
#include "pomdog/input/player_index.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/diagnostic_queue.h"
#include "pomdog/utility/errors.h"
#include "pomdog/utility/path_helper.h"
#include "pomdog/utility/string_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#include <crt_externs.h>
#include <algorithm>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::detail::IOKit::GamepadServiceIOKit;
using pomdog::detail::openal::AudioEngineAL;
using pomdog::gpu::detail::metal::FrameCounter;
using pomdog::gpu::detail::metal::GraphicsContextMetal;
using pomdog::gpu::detail::metal::GraphicsDeviceMetal;

namespace pomdog::detail::cocoa {
namespace {

void setupMetalView(
    MTKView* view,
    id<MTLDevice> device,
    const gpu::PresentationParameters& presentationParameters)
{
    // NOTE: Set the view to use the default device
    view.device = device;

    // NOTE: Setup the render target, choose values based on your app
    view.sampleCount = presentationParameters.multiSampleCount;
    view.depthStencilPixelFormat = gpu::detail::metal::toMTLPixelFormat(presentationParameters.depthStencilFormat);
}

class GameHostMetalImpl final : public GameHostMetal {
private:
    std::atomic_bool viewLiveResizing_ = false;
    std::function<void()> onCompleted_;

    std::weak_ptr<Game> weakGame_;
    std::shared_ptr<detail::apple::TimeSourceApple> timeSource_;
    std::shared_ptr<GameClockImpl> clock_;
    std::shared_ptr<SystemEventQueue> eventQueue_;
    std::shared_ptr<GameWindowCocoa> window_;
    std::shared_ptr<GraphicsDeviceMetal> graphicsDevice_;
    std::shared_ptr<GraphicsContextMetal> graphicsContext_;
    std::shared_ptr<gpu::CommandQueue> graphicsCommandQueue_;
    std::shared_ptr<FrameCounter> frameCounter_;
    std::shared_ptr<AudioEngineAL> audioEngine_;
    std::shared_ptr<DiagnosticQueue> diagnostics_;
    std::function<void(std::unique_ptr<Error> diagnostic)> onDiagnostic_;
    std::shared_ptr<KeyboardImpl> keyboardImpl_;
    std::unique_ptr<KeyboardCocoa> keyboard_;
    std::shared_ptr<MouseImpl> mouseImpl_;
    std::unique_ptr<MouseCocoa> mouse_;
    std::shared_ptr<GamepadServiceIOKit> gamepad_;

    __weak MTKView* metalView_ = nullptr;

    // NOTE: Paces frames in `Immediate` mode, where MTKView is paused. Null
    // in the other modes, where MTKView's display link paces frames.
    NSTimer* frameTimer_ = nil;

    std::optional<i32> maxFramesPerSecond_;
    FrameRateLimiter frameRateLimiter_;

    // NOTE: The time at which the next frame is due, or nullopt when the next
    // frame may run at once.
    std::optional<TimePoint> nextFrameTime_;

    // NOTE: The maximum refresh rate of the screen that shows the window.
    i32 displayRefreshRate_ = 60;

    std::optional<std::optional<i32>> pendingMaxFPS_;
    std::optional<gpu::PresentMode> pendingPresentMode_;
    bool exitRequest_ = false;
    gpu::PresentMode presentMode_ = gpu::PresentMode::VSync;

public:
    ~GameHostMetalImpl() override
    {
        stopFrameTimer();
        gamepad_.reset();
        keyboard_.reset();
        keyboardImpl_.reset();
        mouse_.reset();
        mouseImpl_.reset();
        audioEngine_.reset();
        frameCounter_.reset();
        graphicsCommandQueue_.reset();
        graphicsContext_.reset();
        graphicsDevice_.reset();
        window_.reset();
        eventQueue_.reset();
        metalView_ = nullptr;
    }

    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        MTKView* metalViewIn,
        const std::shared_ptr<GameWindowCocoa>& windowIn,
        const std::shared_ptr<SystemEventQueue>& eventQueueIn,
        const gpu::PresentationParameters& presentationParameters,
        const GameHostOptions& options,
        std::shared_ptr<DiagnosticQueue> diagnostics,
        std::function<void(std::unique_ptr<Error> diagnostic)> onDiagnostic)
    {
        POMDOG_ASSERT(diagnostics != nullptr);
        diagnostics_ = std::move(diagnostics);
        onDiagnostic_ = std::move(onDiagnostic);
        viewLiveResizing_ = false;
        eventQueue_ = eventQueueIn;
        window_ = windowIn;
        metalView_ = metalViewIn;
        exitRequest_ = false;

        POMDOG_ASSERT(window_ != nullptr);
        POMDOG_ASSERT(metalView_ != nullptr);

        timeSource_ = std::make_shared<detail::apple::TimeSourceApple>();
        clock_ = std::make_shared<GameClockImpl>();
        if (auto err = clock_->initialize(timeSource_); err != nullptr) {
            return errors::wrap(std::move(err), "GameClockImpl::initialize() failed.");
        }

        window_->setView(metalView_);

        frameCounter_ = std::make_shared<FrameCounter>();

        // NOTE: Create graphics device
        graphicsDevice_ = std::make_shared<GraphicsDeviceMetal>();
        if (auto err = graphicsDevice_->initialize(presentationParameters, frameCounter_); err != nullptr) {
            return errors::wrap(std::move(err), "GraphicsDeviceMetal::initialize() failed.");
        }

        // NOTE: Get MTLDevice object.
        POMDOG_ASSERT(graphicsDevice_ != nullptr);
        id<MTLDevice> metalDevice = graphicsDevice_->getMTLDevice();

        if (metalDevice == nullptr) {
            return errors::make("Metal is not supported on this device.");
        }

        // NOTE: Setup metal view
        setupMetalView(metalView_, metalDevice, presentationParameters);
        if (options.highDPI.mode == HighDPIMode::Disabled) {
            metalView_.autoResizeDrawable = NO;
            metalView_.drawableSize = CGSizeMake(
                presentationParameters.backBufferWidth, presentationParameters.backBufferHeight);
        }

        POMDOG_ASSERT(metalDevice != nullptr);

        // NOTE: Create graphics context
        graphicsContext_ = std::make_shared<GraphicsContextMetal>(metalDevice, presentationParameters);
        graphicsContext_->setMTKView(metalView_);

        // NOTE: Create graphics command queue
        graphicsCommandQueue_ = std::make_shared<gpu::detail::CommandQueueImmediate>(graphicsContext_);

        // NOTE: Create audio engine (conditional).
        if (options.enableAudio) {
            audioEngine_ = std::make_shared<AudioEngineAL>();
            if (auto err = audioEngine_->initialize(diagnostics_); err != nullptr) {
                return errors::wrap(std::move(err), "AudioEngineAL::initialize() failed.");
            }
        }

        // NOTE: Create subsystems (conditional).
        if (!options.headless) {
            keyboardImpl_ = std::make_shared<KeyboardImpl>();
            keyboard_ = std::make_unique<KeyboardCocoa>(keyboardImpl_);
            mouseImpl_ = std::make_shared<MouseImpl>();
            mouse_ = std::make_unique<MouseCocoa>(mouseImpl_);
        }

        // NOTE: Create gamepad (conditional).
        if (options.enableGamepad && !options.headless) {
            gamepad_ = std::make_shared<GamepadServiceIOKit>();
            if (auto err = gamepad_->initialize(options.gameControllerDB); err != nullptr) {
                return errors::wrap(std::move(err), "GamepadServiceIOKit::initialize() failed.");
            }
        }

        // NOTE: Connect to system event signal
        POMDOG_ASSERT(eventQueue_ != nullptr);

        // NOTE: Read the initial display-sync state from CAMetalLayer so that
        // `presentMode_` reflects the actual hardware configuration.
        if (@available(macOS 10.13, *)) {
            if (auto* layer = static_cast<CAMetalLayer*>(metalView_.layer)) {
                presentMode_ = layer.displaySyncEnabled ? gpu::PresentMode::VSync : gpu::PresentMode::Immediate;
            }
        }

        pendingPresentMode_ = options.presentMode;
        if (options.maxFramesPerSecond != std::nullopt) {
            if (*options.maxFramesPerSecond <= 0) {
                return errors::make("maxFramesPerSecond must be > 0");
            }
            maxFramesPerSecond_ = *options.maxFramesPerSecond;
            frameRateLimiter_.setTargetFrameRate(*maxFramesPerSecond_);
        }

        // NOTE: Run the display link at the screen's rate from the first frame.
        updateDisplayRefreshRate();

        return nullptr;
    }

    std::unique_ptr<Error>
    initializeGame(
        const std::weak_ptr<Game>& weakGameIn,
        const std::function<void()>& onCompletedIn) override
    {
        POMDOG_ASSERT(!weakGameIn.expired());
        POMDOG_ASSERT(onCompletedIn);
        weakGame_ = weakGameIn;
        onCompleted_ = onCompletedIn;

        POMDOG_ASSERT(!weakGame_.expired());
        auto game = weakGame_.lock();

        if (auto err = game->initialize(shared_from_this()); err != nullptr) {
            gameWillExit();
            return errors::wrap(std::move(err), "failed to initialize game");
        }

        if (exitRequest_) {
            gameWillExit();
        }

        return nullptr;
    }

    void gameLoop() override
    {
        POMDOG_ASSERT(graphicsContext_ != nullptr);

        if (exitRequest_) {
            return;
        }

        // NOTE: Apply any pending V-Sync / FPS changes at the start of each
        // frame boundary so that update/draw within a frame see consistent settings.
        applyPendingDisplaySettings();

        const auto now = timeSource_->now();
        if (!isFrameDue(now)) {
            return;
        }
        // NOTE: Advance the grid of the frame-rate cap from the frame's start
        // time, so that the time the frame takes does not delay the next one.
        nextFrameTime_ = now + frameRateLimiter_.computeSleepDuration(now);

        graphicsContext_->beginFrame();
        frameCounter_->updateFrame();
        runFrame();
        graphicsContext_->endFrame();
    }

    bool isMetalSupported() const noexcept override
    {
        if (!graphicsDevice_) {
            return false;
        }

        POMDOG_ASSERT(graphicsDevice_ != nullptr);
        id<MTLDevice> metalDevice = graphicsDevice_->getMTLDevice();

        return metalDevice != nullptr;
    }

    void exit() override
    {
        exitRequest_ = true;
        gameWillExit();
    }

    std::shared_ptr<GameWindow>
    getWindow() noexcept override
    {
        return window_;
    }

    std::shared_ptr<GameClock>
    getClock() noexcept override
    {
        return clock_;
    }

    std::shared_ptr<gpu::GraphicsDevice>
    getGraphicsDevice() noexcept override
    {
        return graphicsDevice_;
    }

    std::shared_ptr<gpu::CommandQueue>
    getCommandQueue() noexcept override
    {
        return graphicsCommandQueue_;
    }

    std::shared_ptr<AudioEngine>
    getAudioEngine() noexcept override
    {
        return audioEngine_;
    }

    std::shared_ptr<Keyboard>
    getKeyboard() noexcept override
    {
        return keyboardImpl_;
    }

    std::shared_ptr<Mouse>
    getMouse() noexcept override
    {
        return mouseImpl_;
    }

    std::shared_ptr<Gamepad>
    getGamepad() noexcept override
    {
        if (gamepad_ == nullptr) {
            return nullptr;
        }
        return gamepad_->getGamepad(PlayerIndex::One);
    }

    std::shared_ptr<GamepadService>
    getGamepadService() noexcept override
    {
        return gamepad_;
    }

    std::shared_ptr<Touchscreen>
    getTouchscreen() noexcept override
    {
        return nullptr;
    }

    [[nodiscard]] std::optional<i32>
    getMaxFramesPerSecond() const noexcept override
    {
        return maxFramesPerSecond_;
    }

    void
    setMaxFramesPerSecond(std::optional<i32> maxFPS) noexcept override
    {
        POMDOG_ASSERT(!maxFPS.has_value() || *maxFPS > 0);
        pendingMaxFPS_ = maxFPS;
    }

    [[nodiscard]] gpu::PresentMode
    getPresentMode() const noexcept override
    {
        return presentMode_;
    }

    void
    requestPresentMode(gpu::PresentMode mode) noexcept override
    {
        pendingPresentMode_ = mode;
    }

private:
    void runFrame()
    {
        POMDOG_ASSERT(!exitRequest_);
        POMDOG_ASSERT(!weakGame_.expired());

        auto game = weakGame_.lock();
        POMDOG_ASSERT(game);

        clock_->tick();
        if (keyboardImpl_) {
            keyboardImpl_->clearTextInput();
        }
        if (mouseImpl_) {
            mouseImpl_->clearScrollDelta();
        }
        window_->applyPendingWindowRequests();
        doEvents();
        if (!metalView_.autoResizeDrawable) {
            // NOTE: MetalKit doesn't report view resizes when we size the drawable.
            clientSizeChanged();
        }
        if (gamepad_) {
            gamepad_->pollEvents();
        }
        if (audioEngine_) {
            audioEngine_->makeCurrentContext();
            audioEngine_->update();
        }

        // NOTE: Deliver the diagnostics reported since the previous frame.
        emitDiagnostics();

        if (exitRequest_) {
            return;
        }

        game->update();

        if (!viewLiveResizing_.load()) {
            renderFrame();
        }
    }

    void emitDiagnostics()
    {
        POMDOG_ASSERT(diagnostics_ != nullptr);
        diagnostics_->emit([this](std::unique_ptr<Error> diagnostic) {
            if (onDiagnostic_ != nullptr) {
                onDiagnostic_(std::move(diagnostic));
            }
        });
    }

    void applyPendingDisplaySettings() noexcept
    {
        updateDisplayRefreshRate();

        if (pendingPresentMode_.has_value()) {
            // NOTE: Metal has no native adaptive/mailbox present mode; `Adaptive`
            // and `Mailbox` fall back to `VSync`. Only `Immediate` turns
            // `CAMetalLayer.displaySyncEnabled` off.
            const bool displaySync = (*pendingPresentMode_ != gpu::PresentMode::Immediate);
            pendingPresentMode_ = std::nullopt;

            if (auto* layer = static_cast<CAMetalLayer*>(metalView_.layer)) {
                layer.displaySyncEnabled = displaySync ? YES : NO;
            }
            presentMode_ = displaySync ? gpu::PresentMode::VSync : gpu::PresentMode::Immediate;

            if (displaySync) {
                stopFrameTimer();
                metalView_.paused = NO;
            }
            else {
                // NOTE: The display link never runs faster than the display
                // refresh, so a timer paces the frames instead.
                metalView_.paused = YES;
                startFrameTimer();
            }
        }

        if (pendingMaxFPS_.has_value()) {
            maxFramesPerSecond_ = *pendingMaxFPS_;
            pendingMaxFPS_ = std::nullopt;
            if (maxFramesPerSecond_.has_value()) {
                POMDOG_ASSERT(*maxFramesPerSecond_ > 0);
                frameRateLimiter_.setTargetFrameRate(*maxFramesPerSecond_);
            }
            else {
                frameRateLimiter_.disable();
            }

            // NOTE: Let the next frame run at once; the limiter anchors the
            // grid of the new cap there.
            nextFrameTime_ = std::nullopt;
        }
    }

    /// Updates the display link to the maximum refresh rate of the screen that
    /// shows the window.
    void updateDisplayRefreshRate() noexcept
    {
        NSScreen* screen = metalView_.window.screen;
        if (screen == nil) {
            return;
        }
        const NSInteger rate = screen.maximumFramesPerSecond;
        if (rate <= 0) {
            return;
        }
        displayRefreshRate_ = static_cast<i32>(rate);

        // NOTE: MTKView's display link runs at `preferredFramesPerSecond`,
        // which defaults to 60, so request the screen's rate to run at 120 Hz
        // or more where the display supports it. The frame-rate cap skips
        // display link ticks instead of lowering this rate: MTKView rounds the
        // rate down to the refresh rate divided by an integer (45 runs at 30
        // on a 60 Hz display). Never set 0, which stops MTKView from drawing
        // for good; a positive value set later does not restart it.
        if (metalView_.preferredFramesPerSecond != rate) {
            metalView_.preferredFramesPerSecond = rate;
        }
    }

    /// Returns true when the next frame may run at `now`.
    [[nodiscard]] bool
    isFrameDue(TimePoint now) const noexcept
    {
        if (!nextFrameTime_.has_value()) {
            return true;
        }

        // NOTE: Display link ticks fall on vertical blanks, which rarely line up
        // with the grid of the frame-rate cap. Run the frame on the tick nearest
        // to its due time by accepting a tick up to half a refresh interval
        // early. A cap that divides the refresh rate then runs at a steady
        // interval despite tick jitter, and other caps average to the cap.
        const auto tolerance = Duration{0.5 / static_cast<f64>(displayRefreshRate_)};
        return (now + tolerance) >= *nextFrameTime_;
    }

    void startFrameTimer()
    {
        if (frameTimer_ != nil) {
            return;
        }

        // NOTE: The timer fires at the next frame time, which onFrameTimer()
        // sets after each frame; the interval only matters if it does not.
        // The common modes keep frames running while the user resizes the
        // window or tracks a menu.
        frameTimer_ = [NSTimer timerWithTimeInterval:1.0
                                             repeats:YES
                                               block:^(NSTimer*) {
                                                   onFrameTimer();
                                               }];
        [[NSRunLoop mainRunLoop] addTimer:frameTimer_ forMode:NSRunLoopCommonModes];
        frameTimer_.fireDate = [NSDate date];
    }

    void stopFrameTimer() noexcept
    {
        [frameTimer_ invalidate];
        frameTimer_ = nil;
    }

    void onFrameTimer()
    {
        // NOTE: Drawing the paused MTKView runs gameLoop() through the view's
        // delegate, which may stop the timer.
        [metalView_ draw];

        if (frameTimer_ == nil) {
            return;
        }

        f64 delay = 0.0;
        if (nextFrameTime_.has_value()) {
            delay = std::max((*nextFrameTime_ - timeSource_->now()).count(), 0.0);
        }
        frameTimer_.fireDate = [NSDate dateWithTimeIntervalSinceNow:delay];
    }

    void renderFrame()
    {
        POMDOG_ASSERT(window_ != nullptr);
        POMDOG_ASSERT(!weakGame_.expired());

        bool skipRender = (!window_ || window_->isMinimized() || [NSApp isHidden] == YES);

        if (skipRender) {
            return;
        }

        auto game = weakGame_.lock();

        POMDOG_ASSERT(game);

        game->draw();
    }

    void doEvents()
    {
        eventQueue_->emit([this](SystemEvent event) {
            processSystemEvents(std::move(event));
        });
    }

    void processSystemEvents(const SystemEvent& event)
    {
        switch (event.kind) {
        case SystemEventKind::WindowShouldCloseEvent:
            exit();
            break;
        case SystemEventKind::WindowWillCloseEvent:
            break;
        case SystemEventKind::ViewWillStartLiveResizeEvent: {
            break;
        }
        case SystemEventKind::ViewDidEndLiveResizeEvent:
        case SystemEventKind::ViewNeedsUpdateSurfaceEvent: {
            clientSizeChanged();
            break;
        }
        case SystemEventKind::WindowModeChangedEvent: {
            if (auto* e = std::get_if<WindowModeChangedEvent>(&event.data); e != nullptr) {
                window_->windowModeChanged(e->windowMode);
            }
            clientSizeChanged();
            break;
        }
        default:
            if (keyboard_) {
                keyboard_->handleEvent(event);
            }
            if (mouse_) {
                mouse_->handleEvent(event);
            }
            break;
        }
    }

    void clientSizeChanged()
    {
        POMDOG_ASSERT(graphicsDevice_ != nullptr);
        POMDOG_ASSERT(window_ != nullptr);

        // NOTE: Reuse the unified display-metrics commit path. The MTKView's
        // drawableSizeWillChange and window mode signals all funnel here;
        // commitDisplayMetricsIfChanged() returns nullopt unless the snapshot
        // actually changed since the last commit.
        if (auto next = window_->commitDisplayMetricsIfChanged(); next.has_value()) {
            if (!metalView_.autoResizeDrawable) {
                const auto size = CGSizeMake(next->backBufferWidth, next->backBufferHeight);
                if (!CGSizeEqualToSize(metalView_.drawableSize, size)) {
                    metalView_.drawableSize = size;
                }
            }
            graphicsDevice_->clientSizeChanged(next->backBufferWidth, next->backBufferHeight);
            window_->displayMetricsChanged(*next);
        }
    }

    void gameWillExit()
    {
        stopFrameTimer();

        if (window_) {
            window_->setView(nullptr);
        }

        if (onCompleted_) {
            // NOTE: Move the callback into the block, because the callback may
            // destroy this host, and a host that owned the running callback
            // would destroy it mid-call. A second exit() then finds no callback
            // and does not run it again.
            dispatch_async(dispatch_get_main_queue(), [onCompleted = std::move(onCompleted_)] {
                onCompleted();
            });
            onCompleted_ = nullptr;
        }
    }
};

} // namespace

GameHostMetal::GameHostMetal() = default;

GameHostMetal::~GameHostMetal() = default;

std::tuple<std::shared_ptr<GameHostMetal>, std::unique_ptr<Error>>
GameHostMetal::create(
    MTKView* metalView,
    const std::shared_ptr<GameWindowCocoa>& window,
    const std::shared_ptr<SystemEventQueue>& eventQueue,
    const gpu::PresentationParameters& presentationParameters,
    const GameHostOptions& options,
    std::shared_ptr<DiagnosticQueue> diagnostics,
    std::function<void(std::unique_ptr<Error> diagnostic)> onDiagnostic)
{
    auto host = std::make_shared<GameHostMetalImpl>();
    if (auto err = host->initialize(metalView, window, eventQueue, presentationParameters, options, std::move(diagnostics), std::move(onDiagnostic)); err != nullptr) {
        return std::make_tuple(nullptr, std::move(err));
    }
    return std::make_tuple(std::move(host), nullptr);
}

} // namespace pomdog::detail::cocoa
