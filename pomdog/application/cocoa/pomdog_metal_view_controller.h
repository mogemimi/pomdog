// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/application/cocoa/keyboard_input_cocoa.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Cocoa/Cocoa.h>
#import <MetalKit/MTKView.h>
#include <functional>
#include <memory>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog {
class Error;
class Game;
class GameHost;
struct GameHostOptions;
} // namespace pomdog

namespace pomdog::detail {
class DiagnosticQueue;
} // namespace pomdog::detail

namespace pomdog::gpu {
class GraphicsDevice;
class CommandQueue;
struct PresentationParameters;
} // namespace pomdog::gpu

@interface PomdogMetalView : MTKView <PomdogKeyboardView>

@property (nonatomic, readonly) PomdogKeyboardInput* keyboardInput;

- (void)setEventQueue:(const std::shared_ptr<pomdog::detail::SystemEventQueue>&)eventQueue;

@end

@interface PomdogMetalViewController : NSViewController <MTKViewDelegate>

- (void)startGame:(std::function<std::shared_ptr<pomdog::Game>()>&&)createGame
                 completed:(std::function<void()>&&)onCompleted
    presentationParameters:(const pomdog::gpu::PresentationParameters&)presentationParameters
                   options:(const pomdog::GameHostOptions&)options
               diagnostics:(std::shared_ptr<pomdog::detail::DiagnosticQueue>)diagnostics
              onDiagnostic:(std::function<void(std::unique_ptr<pomdog::Error> diagnostic)>)onDiagnostic;

- (void)setMouseCursor:(NSCursor*)cursor;

@end
