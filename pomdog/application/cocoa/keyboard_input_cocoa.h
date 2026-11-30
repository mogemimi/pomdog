// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Cocoa/Cocoa.h>
#include <memory>
#include <string_view>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::detail {
class SystemEventQueue;
} // namespace pomdog::detail

@protocol PomdogTextInputClient <NSTextInputClient>

@property (nonatomic, readonly) BOOL hasFocusedField;
@property (nonatomic, readonly) NSTextInputContext* inputContext;

@end

@interface PomdogKeyboardInput : NSObject

@property (nonatomic, weak) id<PomdogTextInputClient> textInputClient;
@property (nonatomic, readonly) NSTextInputContext* inputContext;

- (instancetype)initWithEventQueue:(const std::shared_ptr<pomdog::detail::SystemEventQueue>&)eventQueue;
- (void)keyDown:(NSEvent*)event;
- (void)keyUp:(NSEvent*)event;
- (void)flagsChanged:(NSEvent*)event;
- (BOOL)performKeyEquivalent:(NSEvent*)event;
- (void)enqueueText:(std::string_view)text;

@end

@protocol PomdogKeyboardView <NSObject>

@property (nonatomic, readonly) PomdogKeyboardInput* keyboardInput;

@end

namespace pomdog::detail::cocoa {

/// Removes control characters from text to be inserted in a field.
[[nodiscard]] NSString*
filterControlCharacters(NSString* text);

} // namespace pomdog::detail::cocoa
