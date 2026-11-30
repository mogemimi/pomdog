// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/keyboard_input_cocoa.h"
#include "pomdog/application/backends/system_event_queue.h"
#include "pomdog/application/backends/system_events.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Carbon/Carbon.h>
#import <CoreGraphics/CGEvent.h>
#include <array>
#include <string>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::Keys;
using pomdog::KeyState;
using pomdog::detail::InputKeyEvent;
using pomdog::detail::InputTextEvent;
using pomdog::detail::SystemEvent;
using pomdog::detail::SystemEventKind;
using pomdog::detail::SystemEventQueue;
using pomdog::detail::cocoa::filterControlCharacters;

namespace {

[[nodiscard]] bool
isISOKeyboard(NSEvent* event) noexcept
{
    const auto nativeEvent = event.CGEvent;
    if (nativeEvent == nullptr) {
        return false;
    }
    const auto keyboardType = CGEventGetIntegerValueField(nativeEvent, kCGKeyboardEventKeyboardType);
    return (keyboardType > 0) && (KBGetLayoutType(static_cast<pomdog::i16>(keyboardType)) == kKeyboardISO);
}

[[nodiscard]] Keys
translateKey(NSEvent* event)
{
    constexpr std::array<Keys, 127> keyTable = {
        Keys::A,               // 0x00: kVK_ANSI_A
        Keys::S,               // 0x01: kVK_ANSI_S
        Keys::D,               // 0x02: kVK_ANSI_D
        Keys::F,               // 0x03: kVK_ANSI_F
        Keys::H,               // 0x04: kVK_ANSI_H
        Keys::G,               // 0x05: kVK_ANSI_G
        Keys::Z,               // 0x06: kVK_ANSI_Z
        Keys::X,               // 0x07: kVK_ANSI_X
        Keys::C,               // 0x08: kVK_ANSI_C
        Keys::V,               // 0x09: kVK_ANSI_V
        Keys::IntlBackslash,   // 0x0A: kVK_ISO_Section
        Keys::B,               // 0x0B: kVK_ANSI_B
        Keys::Q,               // 0x0C: kVK_ANSI_Q
        Keys::W,               // 0x0D: kVK_ANSI_W
        Keys::E,               // 0x0E: kVK_ANSI_E
        Keys::R,               // 0x0F: kVK_ANSI_R
        Keys::Y,               // 0x10: kVK_ANSI_Y
        Keys::T,               // 0x11: kVK_ANSI_T
        Keys::Digit1,          // 0x12: kVK_ANSI_1
        Keys::Digit2,          // 0x13: kVK_ANSI_2
        Keys::Digit3,          // 0x14: kVK_ANSI_3
        Keys::Digit4,          // 0x15: kVK_ANSI_4
        Keys::Digit6,          // 0x16: kVK_ANSI_6
        Keys::Digit5,          // 0x17: kVK_ANSI_5
        Keys::Equals,          // 0x18: kVK_ANSI_Equal
        Keys::Digit9,          // 0x19: kVK_ANSI_9
        Keys::Digit7,          // 0x1A: kVK_ANSI_7
        Keys::Minus,           // 0x1B: kVK_ANSI_Minus
        Keys::Digit8,          // 0x1C: kVK_ANSI_8
        Keys::Digit0,          // 0x1D: kVK_ANSI_0
        Keys::CloseBracket,    // 0x1E: kVK_ANSI_RightBracket
        Keys::O,               // 0x1F: kVK_ANSI_O
        Keys::U,               // 0x20: kVK_ANSI_U
        Keys::OpenBracket,     // 0x21: kVK_ANSI_LeftBracket
        Keys::I,               // 0x22: kVK_ANSI_I
        Keys::P,               // 0x23: kVK_ANSI_P
        Keys::Enter,           // 0x24: kVK_Return
        Keys::L,               // 0x25: kVK_ANSI_L
        Keys::J,               // 0x26: kVK_ANSI_J
        Keys::Quote,           // 0x27: kVK_ANSI_Quote
        Keys::K,               // 0x28: kVK_ANSI_K
        Keys::Semicolon,       // 0x29: kVK_ANSI_Semicolon
        Keys::Backslash,       // 0x2A: kVK_ANSI_Backslash
        Keys::Comma,           // 0x2B: kVK_ANSI_Comma
        Keys::Slash,           // 0x2C: kVK_ANSI_Slash
        Keys::N,               // 0x2D: kVK_ANSI_N
        Keys::M,               // 0x2E: kVK_ANSI_M
        Keys::Period,          // 0x2F: kVK_ANSI_Period
        Keys::Tab,             // 0x30: kVK_Tab
        Keys::Space,           // 0x31: kVK_Space
        Keys::Backquote,       // 0x32: kVK_ANSI_Grave
        Keys::BackSpace,       // 0x33: kVK_Delete
        Keys::Unknown,         // 0x34: Enter key on keypad of PowerBook
        Keys::Escape,          // 0x35: kVK_Escape
        Keys::RightSuper,      // 0x36: kVK_RightCommand
        Keys::LeftSuper,       // 0x37: kVK_Command
        Keys::LeftShift,       // 0x38: kVK_Shift
        Keys::CapsLock,        // 0x39: kVK_CapsLock
        Keys::LeftAlt,         // 0x3A: kVK_Option
        Keys::LeftControl,     // 0x3B: kVK_Control
        Keys::RightShift,      // 0x3C: kVK_RightShift
        Keys::RightAlt,        // 0x3D: kVK_RightOption
        Keys::RightControl,    // 0x3E: kVK_RightControl
        Keys::Unknown,         // 0x3F: kVK_Function
        Keys::F17,             // 0x40: kVK_F17
        Keys::NumpadDecimal,   // 0x41: kVK_ANSI_KeypadDecimal
        Keys::Unknown,         // 0x42:
        Keys::NumpadMultiply,  // 0x43: kVK_ANSI_KeypadMultiply
        Keys::Unknown,         // 0x44:
        Keys::NumpadAdd,       // 0x45: kVK_ANSI_KeypadPlus
        Keys::Unknown,         // 0x46:
        Keys::Clear,           // 0x47: kVK_ANSI_KeypadClear
        Keys::AudioVolumeUp,   // 0x48: kVK_VolumeUp
        Keys::AudioVolumeDown, // 0x49: kVK_VolumeDown
        Keys::AudioVolumeMute, // 0x4A: kVK_Mute
        Keys::NumpadDivide,    // 0x4B: kVK_ANSI_KeypadDivide
        Keys::Enter,           // 0x4C: kVK_ANSI_KeypadEnter
        Keys::Unknown,         // 0x4D:
        Keys::NumpadSubtract,  // 0x4E: kVK_ANSI_KeypadMinus
        Keys::F18,             // 0x4F: kVK_F18
        Keys::F19,             // 0x50: kVK_F19
        Keys::Equals,          // 0x51: kVK_ANSI_KeypadEquals
        Keys::Numpad0,         // 0x52: kVK_ANSI_Keypad0
        Keys::Numpad1,         // 0x53: kVK_ANSI_Keypad1
        Keys::Numpad2,         // 0x54: kVK_ANSI_Keypad2
        Keys::Numpad3,         // 0x55: kVK_ANSI_Keypad3
        Keys::Numpad4,         // 0x56: kVK_ANSI_Keypad4
        Keys::Numpad5,         // 0x57: kVK_ANSI_Keypad5
        Keys::Numpad6,         // 0x58: kVK_ANSI_Keypad6
        Keys::Numpad7,         // 0x59: kVK_ANSI_Keypad7
        Keys::F20,             // 0x5A: kVK_F20
        Keys::Numpad8,         // 0x5B: kVK_ANSI_Keypad8
        Keys::Numpad9,         // 0x5C: kVK_ANSI_Keypad9
        Keys::IntlYen,         // 0x5D: kVK_JIS_Yen
        Keys::IntlRo,          // 0x5E: kVK_JIS_Underscore
        Keys::NumpadSeparator, // 0x5F: kVK_JIS_KeypadComma
        Keys::F5,              // 0x60: kVK_F5
        Keys::F6,              // 0x61: kVK_F6
        Keys::F7,              // 0x62: kVK_F7
        Keys::F3,              // 0x63: kVK_F3
        Keys::F8,              // 0x64: kVK_F8
        Keys::F9,              // 0x65: kVK_F9
        Keys::Eisu,            // 0x66: kVK_JIS_Eisu
        Keys::F11,             // 0x67: kVK_F11
        Keys::KanaMode,        // 0x68: kVK_JIS_Kana
        Keys::F13,             // 0x69: kVK_F13
        Keys::F16,             // 0x6A: kVK_F16
        Keys::F14,             // 0x6B: kVK_F14
        Keys::Unknown,         // 0x6C:
        Keys::F10,             // 0x6D: kVK_F10
        Keys::ContextMenu,     // 0x6E: external keyboard Application key
        Keys::F12,             // 0x6F: kVK_F12
        Keys::Unknown,         // 0x70:
        Keys::F15,             // 0x71: kVK_F15
        Keys::Help,            // 0x72: kVK_Help
        Keys::Home,            // 0x73: kVK_Home
        Keys::PageUp,          // 0x74: kVK_PageUp
        Keys::Delete,          // 0x75: kVK_ForwardDelete
        Keys::F4,              // 0x76: kVK_F4
        Keys::End,             // 0x77: kVK_End
        Keys::F2,              // 0x78: kVK_F2
        Keys::PageDown,        // 0x79: kVK_PageDown
        Keys::F1,              // 0x7A: kVK_F1
        Keys::LeftArrow,       // 0x7B: kVK_LeftArrow
        Keys::RightArrow,      // 0x7C: kVK_RightArrow
        Keys::DownArrow,       // 0x7D: kVK_DownArrow
        Keys::UpArrow,         // 0x7E: kVK_UpArrow
    };

    const auto keyCode = event.keyCode;
    // NOTE: ISO keyboards use the opposite codes for the two physical positions.
    if (((keyCode == kVK_ISO_Section) || (keyCode == kVK_ANSI_Grave)) && isISOKeyboard(event)) {
        return (keyCode == kVK_ISO_Section) ? keyTable[kVK_ANSI_Grave] : keyTable[kVK_ISO_Section];
    }
    if (keyCode < keyTable.size()) {
        return keyTable[keyCode];
    }
    return Keys::Unknown;
}

[[nodiscard]] NSUInteger
translateKeyToModifierFlag(Keys key)
{
    switch (key) {
    case Keys::CapsLock:
        return NSEventModifierFlagCapsLock;
    case Keys::LeftShift:
    case Keys::RightShift:
        return NSEventModifierFlagShift;
    case Keys::LeftControl:
    case Keys::RightControl:
        return NSEventModifierFlagControl;
    case Keys::LeftAlt:
    case Keys::RightAlt:
        return NSEventModifierFlagOption;
    case Keys::LeftSuper:
    case Keys::RightSuper:
        return NSEventModifierFlagCommand;
    default:
        break;
    }
    return 0;
}

void enqueueKey(SystemEventQueue& queue, Keys key, KeyState state)
{
    if (key == Keys::Unknown) {
        return;
    }
    queue.enqueue(SystemEvent{
        .kind = SystemEventKind::InputKeyEvent,
        .data = InputKeyEvent{.state = state, .key = key},
    });
}

} // namespace

namespace pomdog::detail::cocoa {

NSString* filterControlCharacters(NSString* text)
{
    static NSCharacterSet* const controls = [] {
        auto* set = [NSMutableCharacterSet characterSetWithRange:NSMakeRange(0x00, 0x20)];
        [set addCharactersInRange:NSMakeRange(0x7F, 0x21)];
        return [set copy];
    }();
    if ([text rangeOfCharacterFromSet:controls].location == NSNotFound) {
        return text;
    }
    return [[text componentsSeparatedByCharactersInSet:controls] componentsJoinedByString:@""];
}

} // namespace pomdog::detail::cocoa

@implementation PomdogKeyboardInput {
    std::shared_ptr<SystemEventQueue> eventQueue_;
}

@synthesize textInputClient;

- (instancetype)initWithEventQueue:(const std::shared_ptr<SystemEventQueue>&)eventQueue
{
    self = [super init];
    if (self) {
        eventQueue_ = eventQueue;
    }
    return self;
}

- (NSTextInputContext*)inputContext
{
    return self.textInputClient.inputContext;
}

- (void)keyDown:(NSEvent*)event
{
    const auto key = translateKey(event);
    enqueueKey(*eventQueue_, key, KeyState::Down);

    const auto modifiers = event.modifierFlags;
    if ((modifiers & NSEventModifierFlagCommand) != 0) {
        return;
    }
    if ([self.inputContext handleEvent:event]) {
        return;
    }
    if ((modifiers & NSEventModifierFlagControl) != 0) {
        return;
    }

    // NOTE: AppKit may report a space for these input source keys.
    if ((key == Keys::Eisu) || (key == Keys::KanaMode)) {
        return;
    }

    NSString* text = filterControlCharacters(event.characters);
    if (text.length == 0) {
        return;
    }

    // NOTE: AppKit encodes arrow and function keys as private-use characters.
    const auto character = [text characterAtIndex:0];
    if ((text.length == 1) && (NSUpArrowFunctionKey <= character) && (character <= NSModeSwitchFunctionKey)) {
        return;
    }

    auto client = self.textInputClient;
    if (client.hasFocusedField) {
        [client insertText:text replacementRange:NSMakeRange(NSNotFound, 0)];
    }
    else if (const auto* utf8 = text.UTF8String; utf8 != nullptr) {
        [self enqueueText:std::string_view{utf8}];
    }
}

- (void)keyUp:(NSEvent*)event
{
    enqueueKey(*eventQueue_, translateKey(event), KeyState::Up);
}

- (void)flagsChanged:(NSEvent*)event
{
    const auto key = translateKey(event);
    const auto flag = translateKeyToModifierFlag(key);
    if (flag != 0) {
        const auto state = ((event.modifierFlags & flag) != 0) ? KeyState::Down : KeyState::Up;
        enqueueKey(*eventQueue_, key, state);
    }
}

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    constexpr auto shortcutModifiers =
        NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption | NSEventModifierFlagShift;
    if (!self.textInputClient.hasFocusedField || ((event.modifierFlags & shortcutModifiers) != NSEventModifierFlagCommand)) {
        return NO;
    }

    // NOTE: The app menu may consume these before the view sees keyDown:.
    switch (translateKey(event)) {
    case Keys::A:
    case Keys::C:
    case Keys::V:
    case Keys::X:
        [self keyDown:event];
        return YES;
    default:
        return NO;
    }
}

- (void)enqueueText:(std::string_view)text
{
    eventQueue_->enqueue(SystemEvent{
        .kind = SystemEventKind::InputTextEvent,
        .data = InputTextEvent{.text = std::string{text}},
    });
}

@end
