// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/experimental/text_input/cocoa/text_input_service_cocoa.h"
#include "pomdog/application/cocoa/game_window_cocoa.h"
#include "pomdog/application/cocoa/keyboard_input_cocoa.h"
#include "pomdog/application/cocoa/view_coordinates.h"
#include "pomdog/application/game_host.h"
#include "pomdog/experimental/text_input/text_input_service.h"
#include "pomdog/experimental/text_input/text_mirror.h"
#include "pomdog/utility/assert.h"
#include "pomdog/utility/errors.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <algorithm>
#include <string>
#include <utility>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

using pomdog::F32Rect2D;
using pomdog::u32;
using pomdog::u64;
using pomdog::u8;
using pomdog::detail::cocoa::filterControlCharacters;
using pomdog::detail::cocoa::toScreenRect;
using pomdog::textinput::TextFieldState;
using pomdog::textinput::TextInputEvent;
using pomdog::textinput::TextInputEventKind;
using pomdog::textinput::TextInputPurpose;
using pomdog::textinput::detail::TextMirror;

namespace {

constexpr NSRange noRange = {NSNotFound, 0};

[[nodiscard]] bool 
usesInputMethod(TextInputPurpose purpose) noexcept
{
    return (purpose != TextInputPurpose::Password) &&
           (purpose != TextInputPurpose::Integer) &&
           (purpose != TextInputPurpose::Number);
}

[[nodiscard]] NSString* 
fromUTF8(std::string_view text)
{
    if (text.empty()) {
        return @"";
    }
    return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
}

[[nodiscard]] std::string 
toUTF8(NSString* text)
{
    NSData* bytes = [text dataUsingEncoding:NSUTF8StringEncoding];
    if (bytes.length == 0) {
        return {};
    }
    return std::string{static_cast<const char*>(bytes.bytes), bytes.length};
}

[[nodiscard]] NSUInteger 
toUTF16Offset(std::string_view text, u32 offset)
{
    auto end = std::min<std::size_t>(offset, text.size());
    while ((end > 0) && (end < text.size()) && ((static_cast<u8>(text[end]) & 0xC0) == 0x80)) {
        --end;
    }
    return fromUTF8(text.substr(0, end)).length;
}

[[nodiscard]] NSUInteger 
clampUTF16Offset(NSString* text, NSUInteger offset)
{
    const auto end = std::min(offset, text.length);
    if ((end > 0) && (end < text.length) && CFStringIsSurrogateLowCharacter([text characterAtIndex:end])) {
        return end - 1;
    }
    return end;
}

[[nodiscard]] NSRange 
clampRange(NSString* text, NSRange range)
{
    const auto start = std::min(range.location, text.length);
    const auto end = start + std::min(range.length, text.length - start);
    const auto safeStart = clampUTF16Offset(text, start);
    return NSMakeRange(safeStart, clampUTF16Offset(text, end) - safeStart);
}

[[nodiscard]] u32 
toUTF8Offset(NSString* text, NSUInteger offset)
{
    return static_cast<u32>([[text substringToIndex:offset] lengthOfBytesUsingEncoding:NSUTF8StringEncoding]);
}

[[nodiscard]] NSString* 
plainText(id text)
{
    if ([text isKindOfClass:[NSAttributedString class]]) {
        return [text string];
    }
    if ([text isKindOfClass:[NSString class]]) {
        return text;
    }
    return @"";
}

} // namespace

@interface PomdogCocoaTextInput : NSObject <PomdogTextInputClient>

- (instancetype)initWithView:(NSView<PomdogKeyboardView>*)view;
- (void)collectEvents:(std::vector<TextInputEvent>&)events;
- (void)setFocusedField:(const TextFieldState&)field;
- (void)clearFocusedField;

@end

@implementation PomdogCocoaTextInput {
    __weak NSView<PomdogKeyboardView>* view_;
    NSTextInputContext* context_;
    NSString* document_;
    NSString* documentBeforeComposition_;
    NSRange selectionBeforeComposition_;
    NSRange selection_;
    NSRange marked_;
    NSRect lastScreenRect_;
    F32Rect2D caretRect_;
    TextMirror mirror_;
    std::vector<TextInputEvent> pendingEvents_;
    u64 fieldID_;
    TextInputPurpose purpose_;
    bool discarding_;
}

- (instancetype)initWithView:(NSView<PomdogKeyboardView>*)view
{
    self = [super init];
    if (self) {
        view_ = view;
        document_ = @"";
        marked_ = noRange;
        context_ = [[NSTextInputContext alloc] initWithClient:self];
        [NSNotificationCenter.defaultCenter addObserver:self
                                               selector:@selector(windowDidResignKey:)
                                                   name:NSWindowDidResignKeyNotification
                                                 object:view.window];
    }
    return self;
}

- (BOOL)hasFocusedField
{
    return fieldID_ != 0;
}

- (NSTextInputContext*)inputContext
{
    if (self.hasFocusedField && usesInputMethod(purpose_)) {
        return context_;
    }
    return nil;
}

- (void)collectEvents:(std::vector<TextInputEvent>&)events
{
    events.clear();
    std::swap(events, pendingEvents_);
}

- (void)setFocusedField:(const TextFieldState&)field
{
    POMDOG_ASSERT(field.id != 0);
    const bool focusChanged = (fieldID_ != field.id) || (purpose_ != field.purpose);
    if (focusChanged) {
        [self clearFocusedField];
        fieldID_ = field.id;
        purpose_ = field.purpose;
    }
    if (!usesInputMethod(purpose_)) {
        // NOTE: Never put a password into AppKit's document or input context.
        return;
    }

    caretRect_ = field.caretRect;
    const bool selectionChanged = !mirror_.matches(field.surroundingText, field.caret, field.anchor);
    if (focusChanged || selectionChanged) {
        if (self.hasMarkedText) {
            [self discardComposition];
        }
        document_ = fromUTF8(field.surroundingText);
        if (document_ == nil) {
            document_ = @"";
        }
        const auto [first, last] = std::minmax(field.caret, field.anchor);
        const auto start = toUTF16Offset(field.surroundingText, first);
        const auto end = toUTF16Offset(field.surroundingText, last);
        selection_ = clampRange(document_, NSMakeRange(start, end - start));
        mirror_.reset(field.surroundingText, field.caret, field.anchor);
    }

    NSView* view = view_;
    if (focusChanged && view.window.isKeyWindow && (view.window.firstResponder == view)) {
        [context_ activate];
    }
    const auto screenRect = toScreenRect(view, caretRect_);
    if (focusChanged || selectionChanged || !NSEqualRects(lastScreenRect_, screenRect)) {
        lastScreenRect_ = screenRect;
        [context_ invalidateCharacterCoordinates];
    }
}

- (void)clearFocusedField
{
    if (!self.hasFocusedField) {
        return;
    }
    NSTextInputContext* activeContext = self.inputContext;
    [self cancelComposition];
    fieldID_ = 0;
    if (activeContext != nil) {
        [activeContext discardMarkedText];
        if (NSTextInputContext.currentInputContext == context_) {
            [activeContext deactivate];
        }
    }
    document_ = @"";
    selection_ = NSMakeRange(0, 0);
    mirror_.reset({}, 0, 0);
}

- (void)windowDidResignKey:(NSNotification*)notification
{
    if (self.inputContext != nil) {
        [self discardComposition];
    }
}

- (void)finishComposition
{
    marked_ = noRange;
    documentBeforeComposition_ = nil;
    mirror_.endComposition(toUTF8(document_), toUTF8Offset(document_, NSMaxRange(selection_)),
        toUTF8Offset(document_, selection_.location), fieldID_, pendingEvents_);
}

- (void)cancelComposition
{
    if (self.hasMarkedText) {
        document_ = documentBeforeComposition_;
        selection_ = selectionBeforeComposition_;
        [self finishComposition];
    }
}

- (void)discardComposition
{
    [self cancelComposition];
    // NOTE: A callback from discarding a session must not commit its text.
    discarding_ = true;
    [context_ discardMarkedText];
    discarding_ = false;
}

- (void)insertText:(id)value replacementRange:(NSRange)replacementRange
{
    if (!self.hasFocusedField || discarding_) {
        return;
    }
    NSString* text = filterControlCharacters(plainText(value));
    auto utf8 = toUTF8(text);
    if (!utf8.empty()) {
        [view_.keyboardInput enqueueText:utf8];
    }
    if (!usesInputMethod(purpose_)) {
        if (!utf8.empty()) {
            pendingEvents_.push_back(TextInputEvent{
                .kind = TextInputEventKind::Commit,
                .fieldID = fieldID_,
                .text = std::move(utf8),
            });
        }
        return;
    }

    NSRange target = replacementRange;
    if (target.location == NSNotFound) {
        if (utf8.empty()) {
            [self cancelComposition];
            return;
        }
        target = self.hasMarkedText ? marked_ : selection_;
    }
    target = clampRange(document_, target);
    document_ = [document_ stringByReplacingCharactersInRange:target withString:text];
    selection_ = NSMakeRange(target.location + text.length, 0);
    if (self.hasMarkedText) {
        [self finishComposition];
    }
    else {
        const auto caret = toUTF8Offset(document_, selection_.location);
        mirror_.applyEdit(toUTF8(document_), caret, caret, fieldID_, pendingEvents_);
    }
}

- (void)setMarkedText:(id)value selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange
{
    if ((self.inputContext == nil) || discarding_) {
        return;
    }
    NSString* text = filterControlCharacters(plainText(value));
    NSRange target;
    if (!self.hasMarkedText) {
        if (text.length == 0) {
            return;
        }
        documentBeforeComposition_ = document_;
        selectionBeforeComposition_ = selection_;
        target = selection_;
        if (replacementRange.location != NSNotFound) {
            target = clampRange(document_, replacementRange);
            if (!NSEqualRanges(target, selection_)) {
                mirror_.applyEdit(toUTF8(document_), toUTF8Offset(document_, NSMaxRange(target)),
                    toUTF8Offset(document_, target.location), fieldID_, pendingEvents_);
            }
        }
        marked_ = target;
    }
    else {
        target = marked_;
        if (replacementRange.location != NSNotFound) {
            const auto localRange = clampRange([document_ substringWithRange:marked_], replacementRange);
            target = NSMakeRange(marked_.location + localRange.location, localRange.length);
        }
    }

    document_ = [document_ stringByReplacingCharactersInRange:target withString:text];
    marked_.length = marked_.length - target.length + text.length;
    if (marked_.length == 0) {
        [self cancelComposition];
        return;
    }

    const auto localSelection = clampRange(text, selectedRange);
    selection_ = NSMakeRange(target.location + localSelection.location, localSelection.length);
    mirror_.applyComposition(toUTF8(document_), toUTF8Offset(document_, NSMaxRange(selection_)),
        toUTF8Offset(document_, selection_.location), fieldID_, pendingEvents_);
}

- (void)unmarkText
{
    if (self.hasMarkedText) {
        [self insertText:[document_ substringWithRange:marked_] replacementRange:noRange];
    }
}

- (BOOL)hasMarkedText
{
    return marked_.location != NSNotFound;
}

- (NSRange)markedRange
{
    return marked_;
}

- (NSRange)selectedRange
{
    return selection_;
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText
{
    return @[];
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actualRange
{
    if ((self.inputContext == nil) || (range.location > document_.length)) {
        return nil;
    }
    const auto clipped = clampRange(document_, range);
    if (actualRange != nullptr) {
        *actualRange = clipped;
    }
    return [[NSAttributedString alloc] initWithString:[document_ substringWithRange:clipped]];
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange
{
    if (actualRange != nullptr) {
        *actualRange = clampRange(document_, range);
    }
    return toScreenRect(view_, caretRect_);
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point
{
    if (NSPointInRect(point, toScreenRect(view_, caretRect_))) {
        return selection_.location;
    }
    return NSNotFound;
}

- (void)doCommandBySelector:(SEL)selector
{
    // NOTE: The GUI handles editing keys that AppKit passes back to the client.
    if ((selector == @selector(cancelOperation:)) && self.hasMarkedText) {
        [self discardComposition];
    }
}

@end

namespace pomdog::textinput::detail::cocoa {
namespace {

class TextInputServiceCocoa final : public TextInputService {
private:
    PomdogCocoaTextInput* client_ = nil;
    std::vector<TextInputEvent> events_;

public:
    explicit TextInputServiceCocoa(PomdogCocoaTextInput* client)
        : client_(client)
    {
    }

    ~TextInputServiceCocoa() override
    {
        [client_ clearFocusedField];
    }

    TextInputCapabilities getCapabilities() const noexcept override
    {
        return TextInputCapabilities{
            .committedText = FeatureSupport::Available,
            .composition = FeatureSupport::Available,
            .candidateWindowPosition = FeatureSupport::Available,
            .surroundingText = FeatureSupport::Available,
        };
    }

    void update() override
    {
        [client_ collectEvents:events_];
    }

    std::span<const TextInputEvent> getEvents() const noexcept override
    {
        return events_;
    }

    void setFocusedField(const TextFieldState& field) override
    {
        [client_ setFocusedField:field];
    }

    void clearFocusedField() override
    {
        [client_ clearFocusedField];
    }

    void setTextFieldAreas(std::span<const TextFieldArea>) override
    {
    }

    void showSoftwareKeyboard() override
    {
    }

    void hideSoftwareKeyboard() override
    {
    }

    SoftwareKeyboardState 
    getSoftwareKeyboardState() const noexcept override
    {
        return {};
    }
};

} // namespace

std::tuple<std::shared_ptr<TextInputService>, std::unique_ptr<Error>>
createTextInputServiceCocoa(const std::shared_ptr<GameHost>& gameHost)
{
    const auto window = std::dynamic_pointer_cast<pomdog::detail::cocoa::GameWindowCocoa>(gameHost->getWindow());
    if (window == nullptr) {
        return {nullptr, errors::make("the game host has no Cocoa window")};
    }
    NSView* nativeView = window->getView();
    if (![nativeView conformsToProtocol:@protocol(PomdogKeyboardView)]) {
        return {nullptr, errors::make("the Cocoa window has no keyboard view")};
    }
    auto* view = static_cast<NSView<PomdogKeyboardView>*>(nativeView);
    PomdogKeyboardInput* keyboard = view.keyboardInput;
    if (keyboard == nil) {
        return {nullptr, errors::make("the Cocoa keyboard view is not initialized")};
    }
    if (keyboard.textInputClient != nil) {
        return {nullptr, errors::make("the Cocoa window already has a text input service")};
    }
    PomdogCocoaTextInput* client = [[PomdogCocoaTextInput alloc] initWithView:view];
    keyboard.textInputClient = client;
    return {std::make_shared<TextInputServiceCocoa>(client), nullptr};
}

} // namespace pomdog::textinput::detail::cocoa
