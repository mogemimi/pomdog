// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/pomdog_opengl_view.h"
#include "pomdog/application/backends/system_event_queue.h"
#include "pomdog/application/backends/system_events.h"
#include "pomdog/application/cocoa/game_host_cocoa.h"
#include "pomdog/application/cocoa/opengl_context_cocoa.h"
#include "pomdog/application/cocoa/view_coordinates.h"
#include "pomdog/input/button_state.h"
#include "pomdog/utility/assert.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <memory>
#include <utility>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::MouseButtons;
using pomdog::detail::MouseButtonCocoaEvent;
using pomdog::detail::MouseButtonState;
using pomdog::detail::MousePositionEvent;
using pomdog::detail::SystemEvent;
using pomdog::detail::SystemEventKind;
using pomdog::detail::SystemEventQueue;
using pomdog::detail::cocoa::OpenGLContextCocoa;
using pomdog::detail::cocoa::toClientPoint;

@implementation PomdogOpenGLView {
@private
    std::function<void()> renderCallback;
    std::function<void(bool)> resizingCallback;
    std::shared_ptr<SystemEventQueue> eventQueue;
    std::shared_ptr<OpenGLContextCocoa> openGLContext;
    NSTrackingRectTag trackingRect;
    NSCursor* cursor;
    BOOL wasAcceptingMouseEvents;
    PomdogKeyboardInput* keyboardInput;
}

- (instancetype)initWithFrame:(NSRect)frameRect
{
    self = [super initWithFrame:frameRect];
    if (self) {
        wasAcceptingMouseEvents = NO;
        cursor = nullptr;
    }
    return self;
}

- (instancetype)initWithCoder:(NSCoder*)aDecoder
{
    self = [super initWithCoder:aDecoder];
    if (self) {
        wasAcceptingMouseEvents = NO;
    }
    return self;
}

- (void)drawRect:(NSRect)dirtyRect
{
    [super drawRect:dirtyRect];
    if (renderCallback) {
        renderCallback();
    }
}

// MARK: - View Event Handling

- (void)viewWillStartLiveResize
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::ViewWillStartLiveResizeEvent,
            .data = {},
        });
    }

    if (resizingCallback) {
        resizingCallback(true);
    }
}

- (void)viewDidEndLiveResize
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::ViewDidEndLiveResizeEvent,
            .data = {},
        });
    }

    if (resizingCallback) {
        resizingCallback(false);
    }
}

- (void)viewDidMoveToWindow
{
    [super viewDidMoveToWindow];

    if ([self window] == nil) {
        auto nativeContext = openGLContext->getNativeOpenGLContext();
        [nativeContext clearDrawable];
    }

    trackingRect = [self addTrackingRect:[self bounds] owner:self userData:nullptr assumeInside:NO];
}

- (void)viewWillMoveToWindow:(NSWindow*)newWindow
{
    [super viewWillMoveToWindow:newWindow];

    if ([self window] && trackingRect) {
        [self removeTrackingRect:trackingRect];
    }
}

// MARK: - Mouse-Tracking and Cursor

- (void)setFrame:(NSRect)frame
{
    [super setFrame:frame];
    [self removeTrackingRect:trackingRect];
    trackingRect = [self addTrackingRect:[self bounds] owner:self userData:nullptr assumeInside:NO];
}

- (void)setBounds:(NSRect)bounds
{
    [super setBounds:bounds];
    [self removeTrackingRect:trackingRect];
    trackingRect = [self addTrackingRect:[self bounds] owner:self userData:nullptr assumeInside:NO];
}

// MARK: - Getter/Setter

- (void)setEventQueue:(std::shared_ptr<SystemEventQueue>)eventQueueIn
{
    eventQueue = eventQueueIn;
    keyboardInput = [[PomdogKeyboardInput alloc] initWithEventQueue:eventQueue];
}

- (void)setOpenGLContext:(std::shared_ptr<pomdog::detail::cocoa::OpenGLContextCocoa>)openGLContextIn
{
    openGLContext = openGLContextIn;
}

- (void)setRenderCallback:(std::function<void()>)callback
{
    renderCallback = callback;
}

- (void)setResizingCallback:(std::function<void(bool)>)callback
{
    resizingCallback = callback;
}

// MARK: - Settings

- (BOOL)isFlipped
{
    return TRUE;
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

    wasAcceptingMouseEvents = [[self window] acceptsMouseMovedEvents];
    [[self window] setAcceptsMouseMovedEvents:YES];
    [[self window] makeFirstResponder:self];

    eventQueue->enqueue(SystemEvent{
        .kind = SystemEventKind::MouseEnteredEvent,
        .data = MousePositionEvent{
            .position = toClientPoint(self, theEvent),
        },
    });
}

- (void)mouseMoved:(NSEvent*)theEvent
{
    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseMovedEvent,
            .data = MousePositionEvent{
                .position = toClientPoint(self, theEvent),
            },
        });
    }
}

- (void)mouseExited:(NSEvent*)theEvent
{
    [[self window] setAcceptsMouseMovedEvents:wasAcceptingMouseEvents];

    if (eventQueue) {
        eventQueue->enqueue(SystemEvent{
            .kind = SystemEventKind::MouseExitedEvent,
            .data = MousePositionEvent{
                .position = toClientPoint(self, theEvent),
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
                .position = toClientPoint(self, theEvent),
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
                .position = toClientPoint(self, theEvent),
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
                .position = toClientPoint(self, theEvent),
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
                .position = toClientPoint(self, theEvent),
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
                .position = toClientPoint(self, theEvent),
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
                .position = toClientPoint(self, theEvent),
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
    event.position = toClientPoint(self, theEvent);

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
    event.position = toClientPoint(self, theEvent);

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
    event.position = toClientPoint(self, theEvent);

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

// MARK: - Keyboard Event Handling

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

@synthesize keyboardInput;

@end
