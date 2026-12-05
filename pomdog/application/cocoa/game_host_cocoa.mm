// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/game_host_cocoa.h"
#include "pomdog/application/backends/frame_rate_limiter.h"
#include "pomdog/application/backends/system_event_queue.h"
#include "pomdog/application/backends/system_events.h"
#include "pomdog/application/cocoa/game_window_cocoa.h"
#include "pomdog/application/cocoa/keyboard_cocoa.h"
#include "pomdog/application/cocoa/mouse_cocoa.h"
#include "pomdog/application/cocoa/opengl_context_cocoa.h"
#include "pomdog/application/cocoa/pomdog_opengl_view.h"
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
#include "pomdog/gpu/gl4/graphics_context_gl4.h"
#include "pomdog/gpu/gl4/graphics_device_gl4.h"
#include "pomdog/gpu/graphics_device.h"
#include "pomdog/gpu/present_mode.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/gpu/viewport.h"
#include "pomdog/input/backends/keyboard_impl.h"
#include "pomdog/input/backends/mouse_impl.h"
#include "pomdog/input/gamepad_service.h"
#include "pomdog/input/iokit/gamepad_iokit.h"
#include "pomdog/input/player_index.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/diagnostic_queue.h"
#include "pomdog/utility/errors.h"
#include "pomdog/utility/path_helper.h"
#include "pomdog/utility/string_format.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <crt_externs.h>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::detail::IOKit::GamepadServiceIOKit;
using pomdog::detail::openal::AudioEngineAL;
using pomdog::gpu::detail::gl4::GraphicsContextGL4;
using pomdog::gpu::detail::gl4::GraphicsDeviceGL4;

namespace pomdog::detail::cocoa {
namespace {

class GameHostCocoaImpl final : public GameHostCocoa {
private:
    std::mutex renderMutex_;
    std::atomic_bool viewLiveResizing_ = false;

    // NOTE: Set when the view redraws itself, as it does when its size
    // changes, so that the next frame commits the size of the view.
    bool viewNeedsSurfaceUpdate_ = false;

    CVDisplayLinkRef displayLink_ = nullptr;
    std::function<void()> onCompleted_;

    std::weak_ptr<Game> weakGame_;
    std::shared_ptr<detail::apple::TimeSourceApple> timeSource_;
    std::shared_ptr<GameClockImpl> clock_;
    std::shared_ptr<SystemEventQueue> eventQueue_;
    std::shared_ptr<GameWindowCocoa> window_;
    std::shared_ptr<OpenGLContextCocoa> openGLContext_;
    std::shared_ptr<GraphicsDeviceGL4> graphicsDevice_;
    std::shared_ptr<DiagnosticQueue> diagnostics_;
    std::function<void(std::unique_ptr<Error> diagnostic)> onDiagnostic_;
    std::shared_ptr<GraphicsContextGL4> graphicsContext_;
    std::shared_ptr<gpu::CommandQueue> graphicsCommandQueue_;
    std::shared_ptr<AudioEngineAL> audioEngine_;
    std::shared_ptr<KeyboardImpl> keyboardImpl_;
    std::unique_ptr<KeyboardCocoa> keyboard_;
    std::shared_ptr<MouseImpl> mouseImpl_;
    std::unique_ptr<MouseCocoa> mouse_;
    std::shared_ptr<GamepadServiceIOKit> gamepad_;

    __weak PomdogOpenGLView* openGLView_ = nullptr;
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
    ~GameHostCocoaImpl() override
    {
        if (displayLink_ != nullptr) {
            CVDisplayLinkRelease(displayLink_);
            displayLink_ = nullptr;
        }

        if (openGLView_ != nullptr) {
            [openGLView_ setEventQueue:{}];
        }

        gamepad_.reset();
        keyboard_.reset();
        keyboardImpl_.reset();
        mouse_.reset();
        mouseImpl_.reset();
        audioEngine_.reset();
        graphicsCommandQueue_.reset();
        graphicsContext_.reset();
        graphicsDevice_.reset();
        openGLContext_.reset();
        window_.reset();
        eventQueue_.reset();
        openGLView_ = nullptr;
    }

    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        PomdogOpenGLView* openGLViewIn,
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
        displayLink_ = nullptr;
        eventQueue_ = eventQueueIn;
        window_ = windowIn;
        openGLView_ = openGLViewIn;
        exitRequest_ = false;

        timeSource_ = std::make_shared<detail::apple::TimeSourceApple>();
        clock_ = std::make_shared<GameClockImpl>();
        if (auto err = clock_->initialize(timeSource_); err != nullptr) {
            return errors::wrap(std::move(err), "GameClockImpl::initialize() failed.");
        }

        POMDOG_ASSERT(window_);
        window_->setView(openGLView_);

        // NOTE: Create OpenGL context.
        auto [glContext, glErr] = OpenGLContextCocoa::create(presentationParameters);
        if (glErr != nullptr) {
            return errors::wrap(std::move(glErr), "OpenGLContextCocoa::create() failed.");
        }
        openGLContext_ = std::move(glContext);

        POMDOG_ASSERT(openGLView_ != nullptr);
        [openGLView_ setEventQueue:eventQueue_];
        [openGLView_ setOpenGLContext:openGLContext_];

        // Create graphics device and device resources
        openGLContext_->lock();
        openGLContext_->setView(openGLView_);
        openGLContext_->makeCurrent();

        // NOTE: Create a graphics device.
        graphicsDevice_ = std::make_shared<GraphicsDeviceGL4>();
        if (auto err = graphicsDevice_->initialize(presentationParameters, diagnostics_); err != nullptr) {
            return errors::wrap(std::move(err), "GraphicsDeviceGL4::initialize() failed.");
        }

        // NOTE: Create a graphics context.
        graphicsContext_ = std::make_shared<GraphicsContextGL4>();
        if (auto err = graphicsContext_->initialize(openGLContext_, graphicsDevice_, diagnostics_); err != nullptr) {
            return errors::wrap(std::move(err), "GraphicsContextGL4::initialize() failed.");
        }

        graphicsCommandQueue_ = std::make_shared<gpu::detail::CommandQueueImmediate>(graphicsContext_);
        openGLContext_->unlock();

        // NOTE: Read the initial swap interval so `presentMode_` reflects the
        // driver / user default (typically V-Sync on).
        presentMode_ = (openGLContext_->getSwapInterval() != 0) ? gpu::PresentMode::VSync : gpu::PresentMode::Immediate;

        pendingPresentMode_ = options.presentMode;
        if (options.maxFramesPerSecond != std::nullopt) {
            if (*options.maxFramesPerSecond <= 0) {
                return errors::make("maxFramesPerSecond must be > 0");
            }
            maxFramesPerSecond_ = *options.maxFramesPerSecond;
            frameRateLimiter_.setTargetFrameRate(*maxFramesPerSecond_);
        }

        // NOTE: Create audio engine (conditional).
        if (options.enableAudio) {
            audioEngine_ = std::make_shared<AudioEngineAL>();
            if (auto err = audioEngine_->initialize(diagnostics_); err != nullptr) {
                return errors::wrap(std::move(err), "AudioEngineAL::initialize() failed.");
            }
        }

        // Create subsystems (conditional).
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

        // Connect to system event signal
        POMDOG_ASSERT(eventQueue_ != nullptr);

        CVDisplayLinkCreateWithActiveCGDisplays(&displayLink_);
        CVDisplayLinkSetOutputCallback(displayLink_, &displayLinkCallback, this);

        return nullptr;
    }

    std::unique_ptr<Error>
    run(
        const std::weak_ptr<Game>& weakGameIn,
        std::function<void()>&& onCompletedIn) override
    {
        POMDOG_ASSERT(!weakGameIn.expired());
        POMDOG_ASSERT(onCompletedIn);
        weakGame_ = weakGameIn;
        onCompleted_ = std::move(onCompletedIn);

        POMDOG_ASSERT(!weakGame_.expired());
        auto game = weakGame_.lock();

        openGLContext_->lock();
        openGLContext_->setView(openGLView_);
        openGLContext_->makeCurrent();

        if (auto err = game->initialize(shared_from_this()); err != nullptr) {
            openGLContext_->unlock();
            gameWillExit();
            return errors::wrap(std::move(err), "failed to initialize game");
        }

        openGLContext_->unlock();

        if (exitRequest_) {
            gameWillExit();
            return nullptr;
        }

        POMDOG_ASSERT(openGLView_ != nullptr);

        auto nsOpenGLContext = openGLContext_->getNativeOpenGLContext();
        NSOpenGLPixelFormat* nsPixelFormat = [nsOpenGLContext pixelFormat];
        CGLContextObj cglContext = [nsOpenGLContext CGLContextObj];
        CGLPixelFormatObj cglPixelFormat = [nsPixelFormat CGLPixelFormatObj];

        [openGLView_ setResizingCallback:[this](bool resizing) {
            viewLiveResizing_ = resizing;
        }];

        [openGLView_ setRenderCallback:[this] {
            std::lock_guard<std::mutex> lock(renderMutex_);

            // NOTE: The view redraws between frames. Draw the last updated
            // frame at the committed size, and commit the size of the view at
            // the start of the next frame, so that Game::update() lays out the
            // frame for the size that Game::draw() renders to.
            viewNeedsSurfaceUpdate_ = true;

            // NOTE: In order to prevent the RenderFrame() function from being
            // executed before the Game::Update() function is called, if the frame
            // number is <= 0, do not render.
            if (clock_->getFrameNumber() > 0) {
                renderFrame();
            }
        }];

        CVDisplayLinkSetCurrentCGDisplayFromOpenGLContext(
            displayLink_, cglContext, cglPixelFormat);
        CVDisplayLinkStart(displayLink_);

        return nullptr;
    }

    void exit() override
    {
        exitRequest_ = true;

        if (displayLink_ != nullptr) {
            dispatch_async(dispatch_get_main_queue(), [this] {
                CVDisplayLinkStop(displayLink_);
            });
        }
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
        if (auto* screen = openGLView_.window.screen; screen != nil) {
            if (const NSInteger rate = screen.maximumFramesPerSecond; rate > 0) {
                displayRefreshRate_ = static_cast<i32>(rate);
            }
        }

        if (pendingPresentMode_.has_value()) {
            POMDOG_ASSERT(openGLContext_ != nullptr);
            // NOTE: The macOS OpenGL swap interval supports only on/off, so
            // `Adaptive` and `Mailbox` fall back to `VSync`.
            const bool enabled = (*pendingPresentMode_ != gpu::PresentMode::Immediate);
            openGLContext_->setSwapInterval(enabled ? 1 : 0);
            presentMode_ = enabled ? gpu::PresentMode::VSync : gpu::PresentMode::Immediate;
            pendingPresentMode_ = std::nullopt;
        }

        if (pendingMaxFPS_.has_value()) {
            maxFramesPerSecond_ = *pendingMaxFPS_;
            if (maxFramesPerSecond_.has_value()) {
                POMDOG_ASSERT(*maxFramesPerSecond_ > 0);
                frameRateLimiter_.setTargetFrameRate(*maxFramesPerSecond_);
            }
            else {
                frameRateLimiter_.disable();
            }
            pendingMaxFPS_ = std::nullopt;

            // NOTE: Let the next frame run at once; the limiter anchors the
            // grid of the new cap there.
            nextFrameTime_ = std::nullopt;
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
        // early.
        const auto tolerance = Duration{0.5 / static_cast<f64>(displayRefreshRate_)};
        return (now + tolerance) >= *nextFrameTime_;
    }

    void gameLoop()
    {
        POMDOG_ASSERT(!weakGame_.expired());

        // NOTE: The display link may tick once more before exit() stops it.
        if (exitRequest_) {
            return;
        }

        std::unique_lock<std::mutex> lock(renderMutex_);

        // NOTE: Apply any pending V-Sync / FPS changes at the start of each
        // frame boundary so that update/draw within a frame see consistent settings.
        applyPendingDisplaySettings();

        // NOTE: The CVDisplayLink ticks on every display refresh, so the
        // frame-rate cap skips ticks. The display link also paces `Immediate`
        // mode, which therefore never runs faster than the display refresh.
        const auto now = timeSource_->now();
        if (!isFrameDue(now)) {
            return;
        }
        nextFrameTime_ = now + frameRateLimiter_.computeSleepDuration(now);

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
        if (viewNeedsSurfaceUpdate_) {
            viewNeedsSurfaceUpdate_ = false;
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

        openGLContext_->lock();
        openGLContext_->setView(openGLView_);
        openGLContext_->makeCurrent();
        game->update();
        openGLContext_->unlock();

        if (viewLiveResizing_.load()) {
            // NOTE: The view draws in its own display cycle while the user
            // resizes it; ask it to draw the frame laid out for the new size.
            [openGLView_ setNeedsDisplay:YES];
        }
        else {
            renderFrame();
        }
    }

    void renderFrame()
    {
        POMDOG_ASSERT(window_);
        POMDOG_ASSERT(!weakGame_.expired());

        bool skipRender = (!window_ || window_->isMinimized() || [NSApp isHidden] == YES);

        if (skipRender) {
            return;
        }

        auto game = weakGame_.lock();

        POMDOG_ASSERT(game);
        POMDOG_ASSERT(openGLView_ != nullptr);

        openGLContext_->lock();
        openGLContext_->setView(openGLView_);
        openGLContext_->makeCurrent();

        game->draw();

        openGLContext_->unlock();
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
        case SystemEventKind::ViewDidEndLiveResizeEvent: {
            break;
        }
        case SystemEventKind::ViewNeedsUpdateSurfaceEvent:
            clientSizeChanged();
            break;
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
        openGLContext_->lock();
        openGLContext_->makeCurrent();

        auto nativeContext = openGLContext_->getNativeOpenGLContext();
        POMDOG_ASSERT(nativeContext != nullptr);
        [nativeContext update];

        POMDOG_ASSERT(graphicsDevice_ != nullptr);
        POMDOG_ASSERT(window_ != nullptr);

        // NOTE: Reuse the unified display-metrics commit path.
        // commitDisplayMetricsIfChanged() returns nullopt unless the snapshot
        // actually changed.
        if (auto next = window_->commitDisplayMetricsIfChanged(); next.has_value()) {
            graphicsDevice_->clientSizeChanged(next->backBufferWidth, next->backBufferHeight);
            window_->displayMetricsChanged(*next);
        }

        openGLContext_->unlock();
    }

    void gameWillExit()
    {
        if (openGLView_ != nullptr) {
            [openGLView_ setRenderCallback:[] {}];
            [openGLView_ setResizingCallback:[](bool) {}];
        }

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

    static CVReturn displayLinkCallback(
        [[maybe_unused]] CVDisplayLinkRef displayLink,
        [[maybe_unused]] const CVTimeStamp* now,
        [[maybe_unused]] const CVTimeStamp* outputTime,
        [[maybe_unused]] CVOptionFlags flagsIn,
        [[maybe_unused]] CVOptionFlags* flagsOut,
        void* displayLinkContext)
    {
        dispatch_sync(dispatch_get_main_queue(), ^{
            auto gameHost = reinterpret_cast<GameHostCocoaImpl*>(displayLinkContext);
            POMDOG_ASSERT(gameHost != nullptr);
            gameHost->gameLoop();
        });
        return kCVReturnSuccess;
    }
};

} // namespace

GameHostCocoa::GameHostCocoa() = default;

GameHostCocoa::~GameHostCocoa() = default;

std::tuple<std::shared_ptr<GameHostCocoa>, std::unique_ptr<Error>>
GameHostCocoa::create(
    PomdogOpenGLView* openGLView,
    const std::shared_ptr<GameWindowCocoa>& window,
    const std::shared_ptr<SystemEventQueue>& eventQueue,
    const gpu::PresentationParameters& presentationParameters,
    const GameHostOptions& options,
    std::shared_ptr<DiagnosticQueue> diagnostics,
    std::function<void(std::unique_ptr<Error> diagnostic)> onDiagnostic)
{
    auto host = std::make_shared<GameHostCocoaImpl>();
    if (auto err = host->initialize(openGLView, window, eventQueue, presentationParameters, options, std::move(diagnostics), std::move(onDiagnostic)); err != nullptr) {
        return std::make_tuple(nullptr, std::move(err));
    }
    return std::make_tuple(std::move(host), nullptr);
}

} // namespace pomdog::detail::cocoa
