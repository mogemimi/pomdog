// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/pomdog_metal_view_controller.h"
#include "pomdog/application/backends/system_event_queue.h"
#include "pomdog/application/backends/system_events.h"
#include "pomdog/application/cocoa/game_host_metal.h"
#include "pomdog/application/cocoa/game_window_cocoa.h"
#include "pomdog/application/cocoa/view_coordinates.h"
#include "pomdog/application/game_host_options.h"
#include "pomdog/application/high_dpi_settings.h"
#include "pomdog/gpu/metal/graphics_context_metal.h"
#include "pomdog/gpu/presentation_parameters.h"
#include "pomdog/input/button_state.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/diagnostic_queue.h"
#include "pomdog/utility/errors.h"
#include "pomdog/utility/exception.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <cmath>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::Game;
using pomdog::MouseButtons;
using pomdog::detail::MouseButtonCocoaEvent;
using pomdog::detail::MouseButtonState;
using pomdog::detail::MousePositionEvent;
using pomdog::detail::SystemEvent;
using pomdog::detail::SystemEventKind;
using pomdog::detail::SystemEventQueue;
using pomdog::detail::cocoa::GameHostMetal;
using pomdog::detail::cocoa::GameWindowCocoa;
using pomdog::detail::cocoa::toClientPoint;
using pomdog::gpu::PixelFormat;
using pomdog::gpu::PresentationParameters;

@implementation PomdogMetalViewController {
    std::function<std::shared_ptr<pomdog::Game>()> createGame;
    std::function<void()> onCompleted;
    std::shared_ptr<GameHostMetal> gameHost;
    std::shared_ptr<SystemEventQueue> eventQueue;
    std::shared_ptr<Game> game;
    NSTrackingArea* trackingArea;
    NSCursor* cursor;
    BOOL wasAcceptingMouseEvents;
    PresentationParameters storedPresentationParameters;
    pomdog::GameHostOptions storedOptions;
    std::shared_ptr<pomdog::detail::DiagnosticQueue> storedDiagnostics;
    std::function<void(std::unique_ptr<pomdog::Error> diagnostic)> storedOnDiagnostic;
}

- (void)viewDidLoad
{
    [super viewDidLoad];

    POMDOG_ASSERT(!gameHost);
    POMDOG_ASSERT(!game);

    wasAcceptingMouseEvents = NO;
    cursor = nullptr;

    // NOTE: Use stored presentation parameters (provided by Bootstrap).
    // Override back buffer size with physical pixels derived from the view
    // bounds (logical points on macOS) and the window's backingScaleFactor.
    //
    // NOTE: macOS uses the unclamped ratio (`maxPixelRatio` is not applied).
    // MTKView (autoResizeDrawable = YES by default) sizes its drawable to
    // `bounds * backingScaleFactor`; reporting the same ratio keeps Pomdog's
    // back buffer in sync with the actual drawable.
    PresentationParameters presentationParameters = storedPresentationParameters;
    {
        MTKView* metalView = static_cast<MTKView*>(self.view);
        const CGFloat rawScale = (metalView.window != nil)
                                     ? [metalView.window backingScaleFactor]
                                     : [NSScreen mainScreen].backingScaleFactor;
        const pomdog::f32 pixelRatio = pomdog::computeUnclampedPixelRatio(
            storedOptions.highDPI,
            static_cast<pomdog::f32>(rawScale));
        const pomdog::f32 logicalW = static_cast<pomdog::f32>(self.view.bounds.size.width);
        const pomdog::f32 logicalH = static_cast<pomdog::f32>(self.view.bounds.size.height);
        presentationParameters.backBufferWidth = static_cast<pomdog::i32>(std::lround(logicalW * pixelRatio));
        presentationParameters.backBufferHeight = static_cast<pomdog::i32>(std::lround(logicalH * pixelRatio));
    }

    [self _setupMetal:presentationParameters];

    if (gameHost->isMetalSupported()) {
        MTKView* metalView = static_cast<MTKView*>(self.view);
        metalView.delegate = self;
        [self runGame];
    }
    else {
        // Fallback to a blank NSView, an application could also fallback to OpenGL here.
        NSLog(@"Metal is not supported on this device");
        self.view = [[NSView alloc] initWithFrame:self.view.frame];
    }

    // NOTE: To enable mouse tracking, add TrackingArea to view.
    [self setMouseTrackingArea:self.view.bounds view:self.view];
}

- (void)setMouseTrackingArea:(NSRect)bounds view:(NSView*)view
{
    if (trackingArea != nil) {
        [view removeTrackingArea:trackingArea];
        trackingArea = nil;
    }

    trackingArea = [[NSTrackingArea alloc]
        initWithRect:bounds
             options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect
               owner:self
            userInfo:nil];
    [view addTrackingArea:trackingArea];
}

- (void)_setupMetal:(const PresentationParameters&)presentationParameters
{
    MTKView* metalView = static_cast<MTKView*>(self.view);
    NSWindow* nativeWindow = [metalView window];
    POMDOG_ASSERT(nativeWindow != nil);

    eventQueue = std::make_shared<SystemEventQueue>();
    PomdogMetalView* gameView = static_cast<PomdogMetalView*>(metalView);
    [gameView setEventQueue:eventQueue];
    [nativeWindow makeFirstResponder:gameView];

    // NOTE: Create a window.
    auto [gameWindow, windowErr] = GameWindowCocoa::create(nativeWindow, storedOptions.highDPI, eventQueue);
    if (windowErr != nullptr) {
        POMDOG_THROW_EXCEPTION(std::runtime_error, "GameWindowCocoa::create() failed: " + windowErr->toString());
    }

    // NOTE: Create a game host for Metal.
    auto [metalHost, hostErr] = GameHostMetal::create(
        metalView,
        gameWindow,
        eventQueue,
        presentationParameters,
        storedOptions,
        storedDiagnostics,
        storedOnDiagnostic);
    if (hostErr != nullptr) {
        POMDOG_THROW_EXCEPTION(std::runtime_error, "GameHostMetal::create() failed: " + hostErr->toString());
    }
    gameHost = std::move(metalHost);
}

- (void)runGame
{
    POMDOG_ASSERT(createGame);
    POMDOG_ASSERT(gameHost);

    game = createGame();
    POMDOG_ASSERT(game);

    if (auto err = gameHost->initializeGame(game, std::move(onCompleted)); err != nullptr) {
        POMDOG_THROW_EXCEPTION(std::runtime_error, "GameHostMetal::initializeGame() failed: " + err->toString());
    }
}

- (void)startGame:(std::function<std::shared_ptr<pomdog::Game>()>&&)createGameIn
                 completed:(std::function<void()>&&)onCompletedIn
    presentationParameters:(const PresentationParameters&)presentationParametersIn
                   options:(const pomdog::GameHostOptions&)optionsIn
               diagnostics:(std::shared_ptr<pomdog::detail::DiagnosticQueue>)diagnosticsIn
              onDiagnostic:(std::function<void(std::unique_ptr<pomdog::Error> diagnostic)>)onDiagnosticIn
{
    createGame = std::move(createGameIn);
    onCompleted = std::move(onCompletedIn);
    storedPresentationParameters = presentationParametersIn;
    storedOptions = optionsIn;
    storedDiagnostics = std::move(diagnosticsIn);
    storedOnDiagnostic = std::move(onDiagnosticIn);
}

- (void)_render
{
    POMDOG_ASSERT(gameHost);
    gameHost->gameLoop();
}

- (void)mtkView:(nonnull MTKView*)view drawableSizeWillChange:(CGSize)size
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::ViewDidEndLiveResizeEvent,
            .data = {},
        });
    }
}

- (void)drawInMTKView:(nonnull MTKView*)view
{
    @autoreleasepool {
        [self _render];
    }
}

// MARK: - Mouse Event Handling

- (void)setMouseCursor:(NSCursor*)cursorIn
{
    cursor = cursorIn;
}

- (void)cursorUpdate:(NSEvent*)event
{
    if (cursor != nullptr) {
        [cursor set];
    }
}

- (void)mouseEntered:(NSEvent*)theEvent
{
    if (!eventQueue) {
        return;
    }

    wasAcceptingMouseEvents = [[[self view] window] acceptsMouseMovedEvents];
    [[[self view] window] setAcceptsMouseMovedEvents:YES];

    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::MouseEnteredEvent,
        .data = MousePositionEvent{
            .position = toClientPoint(self.view, theEvent),
        },
    });
}

- (void)mouseMoved:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseMovedEvent,
            .data = MousePositionEvent{
                .position = toClientPoint(self.view, theEvent),
            },
        });
    }
}

- (void)mouseExited:(NSEvent*)theEvent
{
    [[[self view] window] setAcceptsMouseMovedEvents:wasAcceptingMouseEvents];

    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseExitedEvent,
            .data = MousePositionEvent{
                .position = toClientPoint(self.view, theEvent),
            },
        });
    }
}

- (void)mouseDown:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseButtonEvent,
            .data = MouseButtonCocoaEvent{
                .position = toClientPoint(self.view, theEvent),
                .button = MouseButtons::Left,
                .state = MouseButtonState::Down,
            },
        });
    }
}

- (void)mouseDragged:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseButtonEvent,
            .data = MouseButtonCocoaEvent{
                .position = toClientPoint(self.view, theEvent),
                .button = MouseButtons::Left,
                .state = MouseButtonState::Dragged,
            },
        });
    }
}

- (void)mouseUp:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseButtonEvent,
            .data = MouseButtonCocoaEvent{
                .position = toClientPoint(self.view, theEvent),
                .button = MouseButtons::Left,
                .state = MouseButtonState::Up,
            },
        });
    }
}

- (void)rightMouseDown:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseButtonEvent,
            .data = MouseButtonCocoaEvent{
                .position = toClientPoint(self.view, theEvent),
                .button = MouseButtons::Right,
                .state = MouseButtonState::Down,
            },
        });
    }
}

- (void)rightMouseDragged:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseButtonEvent,
            .data = MouseButtonCocoaEvent{
                .position = toClientPoint(self.view, theEvent),
                .button = MouseButtons::Right,
                .state = MouseButtonState::Dragged,
            },
        });
    }
}

- (void)rightMouseUp:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseButtonEvent,
            .data = MouseButtonCocoaEvent{
                .position = toClientPoint(self.view, theEvent),
                .button = MouseButtons::Right,
                .state = MouseButtonState::Up,
            },
        });
    }
}

- (void)otherMouseDown:(NSEvent*)theEvent
{
    if (!eventQueue) {
        return;
    }

    MouseButtonCocoaEvent event;
    NSInteger buttonNumber = [theEvent buttonNumber];

    if (buttonNumber == 2) {
        event.button = MouseButtons::Middle;
    }
    else if (buttonNumber == 3) {
        event.button = MouseButtons::X1;
    }
    else if (buttonNumber == 4) {
        event.button = MouseButtons::X2;
    }

    event.state = MouseButtonState::Down;
    event.position = toClientPoint(self.view, theEvent);

    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::MouseButtonEvent,
        .data = std::move(event),
    });
}

- (void)otherMouseDragged:(NSEvent*)theEvent
{
    if (!eventQueue) {
        return;
    }

    MouseButtonCocoaEvent event;
    NSInteger buttonNumber = [theEvent buttonNumber];

    if (buttonNumber == 2) {
        event.button = MouseButtons::Middle;
    }
    else if (buttonNumber == 3) {
        event.button = MouseButtons::X1;
    }
    else if (buttonNumber == 4) {
        event.button = MouseButtons::X2;
    }

    event.state = MouseButtonState::Dragged;
    event.position = toClientPoint(self.view, theEvent);

    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::MouseButtonEvent,
        .data = std::move(event),
    });
}

- (void)otherMouseUp:(NSEvent*)theEvent
{
    if (!eventQueue) {
        return;
    }

    MouseButtonCocoaEvent event;
    NSInteger buttonNumber = [theEvent buttonNumber];

    if (buttonNumber == 2) {
        event.button = MouseButtons::Middle;
    }
    else if (buttonNumber == 3) {
        event.button = MouseButtons::X1;
    }
    else if (buttonNumber == 4) {
        event.button = MouseButtons::X2;
    }

    event.state = MouseButtonState::Up;
    event.position = toClientPoint(self.view, theEvent);

    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::MouseButtonEvent,
        .data = std::move(event),
    });
}

- (void)scrollWheel:(NSEvent*)theEvent
{
    if (!eventQueue) {
        return;
    }

    pomdog::detail::ScrollWheelCocoaEvent event;

    double scrollingDeltaX = static_cast<double>([theEvent scrollingDeltaX]);
    double scrollingDeltaY = static_cast<double>([theEvent scrollingDeltaY]);
    if ([theEvent hasPreciseScrollingDeltas]) {
        event.scrollingDeltaX = scrollingDeltaX * 0.1;
        event.scrollingDeltaY = scrollingDeltaY * 0.1;
    }
    else {
        event.scrollingDeltaX = scrollingDeltaX;
        event.scrollingDeltaY = scrollingDeltaY;
    }

    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::ScrollWheelEvent,
        .data = std::move(event),
    });
}

@end

@implementation PomdogMetalView

@synthesize keyboardInput;

- (void)setEventQueue:(const std::shared_ptr<SystemEventQueue>&)eventQueue
{
    keyboardInput = [[PomdogKeyboardInput alloc] initWithEventQueue:eventQueue];
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (NSTextInputContext*)inputContext
{
    return keyboardInput.inputContext;
}

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    if ((self.window.firstResponder == self) && [keyboardInput performKeyEquivalent:event]) {
        return YES;
    }
    return [super performKeyEquivalent:event];
}

- (void)keyDown:(NSEvent*)event
{
    [keyboardInput keyDown:event];
}

- (void)keyUp:(NSEvent*)event
{
    [keyboardInput keyUp:event];
}

- (void)flagsChanged:(NSEvent*)event
{
    [keyboardInput flagsChanged:event];
}

@end
