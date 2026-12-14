// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/game_window_cocoa.h"
#include "pomdog/application/backends/system_event_queue.h"
#include "pomdog/application/backends/system_events.h"
#include "pomdog/application/display_metrics.h"
#include "pomdog/application/high_dpi_settings.h"
#include "pomdog/application/window_mode.h"
#include "pomdog/input/mouse_cursor.h"
#include "pomdog/math/rect2d.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <cmath>
#include <utility>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::detail::SystemEvent;
using pomdog::detail::SystemEventKind;
using pomdog::detail::SystemEventQueue;

@interface PomdogNSWindowDelegate : NSObject <NSWindowDelegate>

- (instancetype)initWithEventQueue:(std::shared_ptr<pomdog::detail::SystemEventQueue>)eventQueue
                 windowModeChanged:(std::function<void(pomdog::WindowMode)>)onWindowModeChanged;

@end

@implementation PomdogNSWindowDelegate {
    std::shared_ptr<SystemEventQueue> eventQueue;
    std::function<void(pomdog::WindowMode)> windowModeChangedCallback_;
}

- (instancetype)initWithEventQueue:(std::shared_ptr<SystemEventQueue>)eventQueueIn
                 windowModeChanged:(std::function<void(pomdog::WindowMode)>)callback
{
    self = [super init];
    if (self) {
        POMDOG_ASSERT(eventQueueIn);
        eventQueue = std::move(eventQueueIn);
        windowModeChangedCallback_ = std::move(callback);
    }
    return self;
}

- (BOOL)windowShouldClose:(id)sender
{
    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::WindowShouldCloseEvent,
        .data = {},
    });
    return NO;
}

- (void)windowWillClose:(NSNotification*)notification
{
    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::WindowWillCloseEvent,
        .data = {},
    });
}

- (void)windowDidResignKey:(NSNotification*)notification
{
    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::WindowFocusLostEvent,
        .data = {},
    });
}

- (void)windowDidChangeBackingProperties:(NSNotification*)notification
{
    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::ViewNeedsUpdateSurfaceEvent,
        .data = {},
    });
}

- (void)windowDidEnterFullScreen:(NSNotification*)notification
{
    // NOTE: macOS native fullscreen transition completed.
    if (windowModeChangedCallback_) {
        windowModeChangedCallback_(pomdog::WindowMode::Fullscreen);
    }
}

- (void)windowDidExitFullScreen:(NSNotification*)notification
{
    // NOTE: macOS native fullscreen exit completed.
    if (windowModeChangedCallback_) {
        windowModeChangedCallback_(pomdog::WindowMode::Windowed);
    }
}

- (void)windowDidFailToExitFullScreen:(NSWindow*)window
{
    // NOTE: The window stays in macOS native fullscreen.
    if (windowModeChangedCallback_) {
        windowModeChangedCallback_(pomdog::WindowMode::Fullscreen);
    }
}

@end

namespace pomdog::detail::cocoa {
namespace {

[[nodiscard]] NSCursor*
toNativeCursor(MouseCursor cursor) noexcept
{
    switch (cursor) {
    case MouseCursor::Arrow:
        return [NSCursor arrowCursor];
    case MouseCursor::IBeam:
        return [NSCursor IBeamCursor];
    case MouseCursor::PointingHand:
        return [NSCursor pointingHandCursor];
    case MouseCursor::ResizeHorizontal:
        return [NSCursor resizeLeftRightCursor];
    case MouseCursor::ResizeVertical:
        return [NSCursor resizeUpDownCursor];
    }
    return [NSCursor arrowCursor];
}

class GameWindowCocoaImpl final : public GameWindowCocoa {
private:
    std::shared_ptr<SystemEventQueue> eventQueue_;
    __weak NSWindow* nativeWindow_ = nil;
    __weak NSView* gameView_ = nil;
    __strong PomdogNSWindowDelegate* windowDelegate_ = nil;
    HighDPISettings highDPI_ = {};
    MouseCursor mouseCursor_ = MouseCursor::Arrow;
    bool isMouseCursorVisible_ = true;

    // NOTE: Pending requests - set by `request...()` and applied at the next
    //       `applyPendingWindowRequests()` call at the frame boundary.
    std::optional<bool> pendingAllowUserResizing_;
    std::optional<MouseCursor> pendingMouseCursor_;
    std::optional<bool> pendingMouseCursorVisible_;
    std::optional<std::string> pendingTitle_;
    std::optional<Rect2D> pendingClientBounds_;
    std::optional<WindowMode> pendingWindowMode_;

    // Committed window state.
    WindowMode windowMode_ = WindowMode::Windowed;
    NSRect savedWindowedFrame_ = NSZeroRect;

    // NOTE: The mode to enter when the native fullscreen exit in progress
    // completes, or nullopt when no exit is in progress.
    std::optional<WindowMode> modeAfterFullscreenExit_;

    // NOTE: `committedMetrics_` is the snapshot exposed via getClientBounds(),
    // getPixelRatio() and getDisplayMetrics(). It is updated only at frame
    // boundary via commitDisplayMetricsIfChanged().
    DisplayMetrics committedMetrics_ = {};

public:
    ~GameWindowCocoaImpl() noexcept override
    {
        dispatch_async(dispatch_get_main_queue(), ^(void) {
            // NOTE: Remove delegate from window.
            [nativeWindow_ setDelegate:nil];

#if !__has_feature(objc_arc)
            if (windowDelegate_ != nil) {
                [windowDelegate_ release];
            }
#endif
            windowDelegate_ = nil;

            if (nativeWindow_ != nil) {
                [nativeWindow_ close];
#if !__has_feature(objc_arc)
                [nativeWindow_ release];
#endif
            }
            nativeWindow_ = nil;
        });
    }

    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        NSWindow* nativeWindowIn,
        const HighDPISettings& highDPIIn,
        const std::shared_ptr<SystemEventQueue>& eventQueueIn) noexcept
    {
        nativeWindow_ = nativeWindowIn;
        eventQueue_ = eventQueueIn;
        highDPI_ = highDPIIn;

        POMDOG_ASSERT(nativeWindow_ != nil);

        // NOTE: Seed the committed display metrics from the initial native
        // window. The first commitDisplayMetricsIfChanged() at the next frame
        // boundary will refresh them with the latest view-bounds and
        // backingScaleFactor.
        committedMetrics_ = computePlatformLiveMetrics();

        // NOTE: Create a window delegate for handling window events.
        // The callback runs when macOS native fullscreen transitions complete (async).
        windowDelegate_ = [[PomdogNSWindowDelegate alloc]
            initWithEventQueue:eventQueue_
             windowModeChanged:[this](pomdog::WindowMode newMode) {
                 fullscreenTransitionEnded(newMode);
             }];
        [nativeWindow_ setDelegate:windowDelegate_];

        // NOTE: Enable native macOS fullscreen capability.
        [nativeWindow_ setCollectionBehavior:
                           [nativeWindow_ collectionBehavior] | NSWindowCollectionBehaviorFullScreenPrimary];

        return nullptr;
    }

    bool getAllowUserResizing() const override
    {
        NSUInteger styleMask = [nativeWindow_ styleMask];
        return (styleMask & NSWindowStyleMaskResizable) == NSWindowStyleMaskResizable;
    }

    void requestAllowUserResizing(bool allowResizing) override
    {
        pendingAllowUserResizing_ = allowResizing;
    }

    std::string getTitle() const override
    {
        const char* title = [[nativeWindow_ title] UTF8String];
        if (title == nullptr) {
            return {};
        }
        return std::string{title};
    }

    void requestTitle(const std::string& title) override
    {
        pendingTitle_ = title;
    }

    Rect2D getClientBounds() const override
    {
        return committedMetrics_.clientBounds;
    }

    [[nodiscard]] f32
    getPixelRatio() const noexcept override
    {
        return committedMetrics_.pixelRatio;
    }

    [[nodiscard]] DisplayMetrics
    getDisplayMetrics() const noexcept override
    {
        return committedMetrics_;
    }

    [[nodiscard]] std::optional<DisplayMetrics>
    commitDisplayMetricsIfChanged() noexcept override
    {
        const auto next = computePlatformLiveMetrics();
        if (next == committedMetrics_) {
            return std::nullopt;
        }
        committedMetrics_ = next;
        return committedMetrics_;
    }

private:
    [[nodiscard]] DisplayMetrics
    computePlatformLiveMetrics() const noexcept
    {
        DisplayMetrics metrics{};
        if (nativeWindow_ == nil) {
            return metrics;
        }

        NSView* contentView = [nativeWindow_ contentView];
        if (contentView == nil) {
            return metrics;
        }

        NSView* view = gameView_;
        if (view == nil) {
            view = contentView;
        }
        const NSRect bounds = view.bounds;
        const NSRect screenRect = [nativeWindow_ convertRectToScreen:[view convertRect:bounds toView:nil]];

        // NOTE: NSView bounds are in points (logical pixels). The window's
        // backingScaleFactor (typically 2.0 on Retina) converts to physical
        // pixels for the Metal drawable / OpenGL viewport.
        //
        // NOTE: macOS reports the unclamped ratio (`maxPixelRatio` is not
        // applied), matching the size MTKView allocates for its drawable
        // (`bounds * backingScaleFactor`).
        const f32 rawRatio = static_cast<f32>([nativeWindow_ backingScaleFactor]);
        const f32 effRatio = computeUnclampedPixelRatio(highDPI_, rawRatio);

        const i32 logicalW = static_cast<i32>(std::lround(bounds.size.width));
        const i32 logicalH = static_cast<i32>(std::lround(bounds.size.height));
        const i32 physW = static_cast<i32>(std::lround(bounds.size.width * static_cast<CGFloat>(effRatio)));
        const i32 physH = static_cast<i32>(std::lround(bounds.size.height * static_cast<CGFloat>(effRatio)));

        metrics.clientBounds = Rect2D{
            static_cast<i32>(std::lround(screenRect.origin.x)),
            static_cast<i32>(std::lround(screenRect.origin.y)),
            logicalW,
            logicalH,
        };
        metrics.backBufferWidth = physW;
        metrics.backBufferHeight = physH;
        metrics.pixelRatio = effRatio;
        return metrics;
    }

public:
    [[nodiscard]] std::unique_ptr<Error>
    requestClientBounds(const Rect2D& clientBoundsIn) noexcept override
    {
        if (clientBoundsIn.width <= 0 || clientBoundsIn.height <= 0) {
            return errors::make("requestClientBounds: width and height must be positive");
        }
        pendingClientBounds_ = clientBoundsIn;
        return nullptr;
    }

    [[nodiscard]] std::optional<Rect2D>
    getPendingClientBounds() const noexcept override
    {
        return pendingClientBounds_;
    }

    bool isMouseCursorVisible() const noexcept override
    {
        return isMouseCursorVisible_;
    }

    void requestMouseCursorVisible(bool visibleIn) noexcept override
    {
        pendingMouseCursorVisible_ = visibleIn;
    }

    MouseCursor getMouseCursor() const noexcept override
    {
        return mouseCursor_;
    }

    void requestMouseCursor(MouseCursor cursor) noexcept override
    {
        pendingMouseCursor_ = cursor;
    }

    bool supportsMouseCursor([[maybe_unused]] MouseCursor cursor) const noexcept override
    {
        return true;
    }

    bool isMinimized() const noexcept override
    {
        return [nativeWindow_ isMiniaturized] == YES;
    }

    WindowMode
    getWindowMode() const noexcept override
    {
        return windowMode_;
    }

    [[nodiscard]] std::unique_ptr<Error>
    requestWindowMode(WindowMode windowMode) noexcept override
    {
        if (windowMode == WindowMode::BrowserSoftFullscreen) {
            return errors::make("BrowserSoftFullscreen is not supported on macOS.");
        }
        pendingWindowMode_ = windowMode;
        return nullptr;
    }

    [[nodiscard]] std::optional<WindowMode>
    getPendingWindowMode() const noexcept override
    {
        return pendingWindowMode_;
    }

    void
    applyPendingWindowRequests() noexcept override
    {
        if (pendingWindowMode_.has_value()) {
            applyWindowMode(*pendingWindowMode_);
            pendingWindowMode_ = std::nullopt;
        }

        if (pendingClientBounds_.has_value()) {
            const Rect2D bounds = *pendingClientBounds_;
            pendingClientBounds_ = std::nullopt;
            NSRect nsRect = NSMakeRect(bounds.x, bounds.y, bounds.width, bounds.height);
            dispatch_async(dispatch_get_main_queue(), [this, nsRect] {
                [nativeWindow_ setFrame:nsRect display:YES animate:NO];
            });
        }

        if (pendingTitle_.has_value()) {
            const std::string title = *pendingTitle_;
            pendingTitle_ = std::nullopt;
            dispatch_async(dispatch_get_main_queue(), [this, title] {
                auto str = [NSString stringWithUTF8String:title.data()];
                if (str != nil) {
                    [nativeWindow_ setTitle:static_cast<NSString* _Nonnull>(str)];
                }
            });
        }

        if (pendingAllowUserResizing_.has_value()) {
            const bool allow = *pendingAllowUserResizing_;
            pendingAllowUserResizing_ = std::nullopt;
            POMDOG_ASSERT(nativeWindow_ != nil);
            NSUInteger styleMask = [nativeWindow_ styleMask];
            if (allow) {
                styleMask |= NSWindowStyleMaskResizable;
            }
            else {
                styleMask &= ~NSWindowStyleMaskResizable;
            }
            dispatch_async(dispatch_get_main_queue(), [this, styleMask] {
                [nativeWindow_ setStyleMask:styleMask];
            });
        }

        if (pendingMouseCursorVisible_.has_value() || pendingMouseCursor_.has_value()) {
            const auto cursor = pendingMouseCursor_.value_or(mouseCursor_);
            const auto visible = pendingMouseCursorVisible_.value_or(isMouseCursorVisible_);
            pendingMouseCursor_ = std::nullopt;
            pendingMouseCursorVisible_ = std::nullopt;

            const bool shapeChanged = (cursor != mouseCursor_);
            const bool visibilityChanged = (visible != isMouseCursorVisible_);
            mouseCursor_ = cursor;
            isMouseCursorVisible_ = visible;
            if (shapeChanged || visibilityChanged) {
                // NOTE: Calls to hide and unhide nest, so make them only on a change.
                dispatch_async(dispatch_get_main_queue(), [cursor, visible, shapeChanged, visibilityChanged] {
                    if (visibilityChanged) {
                        if (visible) {
                            [NSCursor unhide];
                        }
                        else {
                            [NSCursor hide];
                        }
                    }
                    if (shapeChanged) {
                        [toNativeCursor(cursor) set];
                    }
                });
            }
        }
    }

    void setView(NSView* gameViewIn) noexcept override
    {
        gameView_ = gameViewIn;
    }

    NSView* getView() const noexcept override
    {
        return gameView_;
    }

private:
    /// Commits the mode that a macOS native fullscreen transition ended in.
    void fullscreenTransitionEnded(WindowMode newMode) noexcept
    {
        windowMode_ = newMode;
        if (eventQueue_) {
            eventQueue_->enqueue(SystemEvent{
                .kind = SystemEventKind::WindowModeChangedEvent,
                .data = WindowModeChangedEvent{.windowMode = newMode},
            });
        }

        // NOTE: Enter the mode requested while the window left fullscreen at
        // the next frame boundary, unless a newer request is pending.
        const auto target = modeAfterFullscreenExit_;
        modeAfterFullscreenExit_ = std::nullopt;
        if ((newMode == WindowMode::Windowed) &&
            target.has_value() &&
            (*target != WindowMode::Windowed) &&
            !pendingWindowMode_.has_value()) {
            pendingWindowMode_ = target;
        }
    }

    void applyWindowMode(WindowMode windowMode) noexcept
    {
        if (modeAfterFullscreenExit_.has_value()) {
            // NOTE: The window is still leaving fullscreen. Enter the latest
            // requested mode when the exit completes.
            modeAfterFullscreenExit_ = windowMode;
            return;
        }

        if (windowMode_ == windowMode) {
            return;
        }

        // NOTE: Exit current mode first.
        if (windowMode_ == WindowMode::Fullscreen) {
            // NOTE: macOS native fullscreen exit is asynchronous. The window
            // delegate commits `Windowed` when the transition completes, and
            // fullscreenTransitionEnded() then requests the target mode.
            modeAfterFullscreenExit_ = windowMode;
            dispatch_async(dispatch_get_main_queue(), [this] {
                [nativeWindow_ toggleFullScreen:nil];
            });
            return;
        }
        else if (windowMode_ == WindowMode::BorderlessWindowed) {
            // NOTE: Restore titled window style before entering any new mode.
            const bool canResize = getAllowUserResizing();
            const NSRect frame = savedWindowedFrame_;
            dispatch_async(dispatch_get_main_queue(), [this, canResize, frame] {
                NSUInteger mask =
                    NSWindowStyleMaskTitled |
                    NSWindowStyleMaskClosable |
                    NSWindowStyleMaskMiniaturizable;
                if (canResize) {
                    mask |= NSWindowStyleMaskResizable;
                }
                [nativeWindow_ setStyleMask:mask];
                if (!NSIsEmptyRect(frame)) {
                    [nativeWindow_ setFrame:frame display:YES animate:NO];
                }
                [nativeWindow_ makeKeyAndOrderFront:nil];
            });
            savedWindowedFrame_ = NSZeroRect;
            windowMode_ = WindowMode::Windowed;
            if (eventQueue_) {
                eventQueue_->enqueue(SystemEvent{
                    .kind = SystemEventKind::WindowModeChangedEvent,
                    .data = WindowModeChangedEvent{.windowMode = WindowMode::Windowed},
                });
            }
            if (windowMode == WindowMode::Windowed) {
                return;
            }
        }
        else if (windowMode_ == WindowMode::Maximized) {
            dispatch_async(dispatch_get_main_queue(), [this] {
                if ([nativeWindow_ isZoomed]) {
                    [nativeWindow_ zoom:nil];
                }
            });
            windowMode_ = WindowMode::Windowed;
            if (eventQueue_) {
                eventQueue_->enqueue(SystemEvent{
                    .kind = SystemEventKind::WindowModeChangedEvent,
                    .data = WindowModeChangedEvent{.windowMode = WindowMode::Windowed},
                });
            }
            if (windowMode == WindowMode::Windowed) {
                return;
            }
        }

        // NOTE: Enter new mode.
        switch (windowMode) {
        case WindowMode::Fullscreen: {
            // NOTE: macOS native fullscreen transition is asynchronous.
            // windowDidEnterFullScreen delegate will update windowMode_ when complete.
            dispatch_async(dispatch_get_main_queue(), [this] {
                [nativeWindow_ toggleFullScreen:nil];
            });
            // NOTE: Do not update windowMode_ optimistically; wait for delegate.
            return;
        }
        case WindowMode::BorderlessWindowed: {
            const bool canResize = getAllowUserResizing();
            dispatch_async(dispatch_get_main_queue(), [this, canResize] {
                // NOTE: Save the current frame so we can restore it when switching back to Windowed.
                savedWindowedFrame_ = [nativeWindow_ frame];
                NSUInteger mask = NSWindowStyleMaskBorderless;
                if (canResize) {
                    mask |= NSWindowStyleMaskResizable;
                }
                [nativeWindow_ setStyleMask:mask];
                [nativeWindow_ makeKeyAndOrderFront:nil];
            });
            break;
        }
        case WindowMode::Maximized: {
            dispatch_async(dispatch_get_main_queue(), [this] {
                if (![nativeWindow_ isZoomed]) {
                    [nativeWindow_ zoom:nil];
                }
            });
            break;
        }
        case WindowMode::Windowed:
            // Already transitioned above (from Maximized/BorderlessWindowed).
            break;
        case WindowMode::BrowserSoftFullscreen:
            // NOTE: Validated and rejected in requestWindowMode(); should not reach here.
            return;
        }

        // NOTE: Optimistically update the mode for synchronous transitions
        // (BorderlessWindowed, Maximized, Windowed). Fullscreen is updated by delegate.
        windowMode_ = windowMode;
        if (eventQueue_) {
            eventQueue_->enqueue(SystemEvent{
                .kind = SystemEventKind::WindowModeChangedEvent,
                .data = WindowModeChangedEvent{.windowMode = windowMode_},
            });
        }
    }
};

} // namespace

GameWindowCocoa::GameWindowCocoa() = default;

GameWindowCocoa::~GameWindowCocoa() = default;

std::tuple<std::shared_ptr<GameWindowCocoa>, std::unique_ptr<Error>>
GameWindowCocoa::create(
    NSWindow* nativeWindow,
    const HighDPISettings& highDPI,
    const std::shared_ptr<SystemEventQueue>& eventQueue) noexcept
{
    auto window = std::make_shared<GameWindowCocoaImpl>();
    if (auto err = window->initialize(nativeWindow, highDPI, eventQueue); err != nullptr) {
        return std::make_tuple(nullptr, std::move(err));
    }
    return std::make_tuple(std::move(window), nullptr);
}

} // namespace pomdog::detail::cocoa
