// Copyright mogemimi. Distributed under the MIT license.

#include "tests/experimental/devgui/devgui_test_harness.h"
#include "tests/testing/testing.h"
#include "pomdog/experimental/clipboard/clipboard_service.h"
#include "pomdog/experimental/devgui/devgui.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_BEGIN
#include <doctest/doctest.h>
#include <array>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_END

namespace clipboard = pomdog::clipboard;
namespace devgui = pomdog::devgui;
namespace textinput = pomdog::textinput;
using devgui_test::drawsText;
using devgui_test::Harness;
using pomdog::Color;
using pomdog::f32;
using pomdog::f64;
using pomdog::i32;
using pomdog::u32;
using pomdog::u64;
using pomdog::Vector2;
using namespace pomdog::devgui::literals;

// NOTE: See devgui_test_harness.h for the positions these tests rely on. Every
// widget here sits outside any window, in the property row at y = 6 to 26 whose
// control spans x = 321 to 792. Popups open 2 pixels below the control, at
// y = 28, with 8 and 6 pixels of padding.

namespace {

/// Records clipboard requests and reports the events that a test sets.
class FakeClipboardService final : public clipboard::ClipboardService {
public:
    clipboard::ClipboardCapabilities capabilities = {};
    std::vector<std::string> writes;
    std::vector<clipboard::ClipboardEvent> events;
    u64 lastWrite = 0;
    u64 lastRead = 0;
    i32 reads = 0;

    FakeClipboardService()
    {
        capabilities.writeText = clipboard::FeatureSupport::Available;
        capabilities.readText = clipboard::FeatureSupport::Available;
        capabilities.pasteEvents = clipboard::FeatureSupport::Unsupported;
    }

    FakeClipboardService(const FakeClipboardService&) = delete;
    FakeClipboardService& operator=(const FakeClipboardService&) = delete;
    FakeClipboardService(FakeClipboardService&&) = delete;
    FakeClipboardService& operator=(FakeClipboardService&&) = delete;

    ~FakeClipboardService() override = default;

    [[nodiscard]] clipboard::ClipboardCapabilities
    getCapabilities() const noexcept override
    {
        return capabilities;
    }

    void
    update() override
    {
    }

    [[nodiscard]] std::span<const clipboard::ClipboardEvent>
    getEvents() const noexcept override
    {
        return events;
    }

    u64
    requestWriteText(std::string_view text) override
    {
        writes.emplace_back(text);
        lastWrite = nextRequestID_++;
        return lastWrite;
    }

    u64
    requestReadText() override
    {
        reads += 1;
        lastRead = nextRequestID_++;
        return lastRead;
    }

private:
    u64 nextRequestID_ = 1;
};

[[nodiscard]] clipboard::ClipboardEvent
makeClipboardEvent(clipboard::ClipboardEventKind kind, u64 requestID, clipboard::ClipboardStatus status, std::string_view text)
{
    clipboard::ClipboardEvent event;
    event.kind = kind;
    event.requestID = requestID;
    event.status = status;
    event.text = text;
    return event;
}

} // namespace

TEST_CASE("devgui::combo")
{
    Harness h;
    constexpr std::array<std::string_view, 3> items = {{"Alpha", "Beta", "Gamma"}};
    i32 selected = 0;
    devgui::Response r;
    const auto build = [&](devgui::UI& ui) { r = devgui::combo(ui, "shape"_key, "Shape", selected, items); };

    h.frame(build);
    REQUIRE(drawsText(h.context.getDrawList(), "Alpha"));
    REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Gamma"));

    h.click(400.0f, 16.0f, build);
    REQUIRE(drawsText(h.context.getDrawList(), "Gamma"));

    SUBCASE("selects the clicked item")
    {
        // NOTE: Items are 20 pixels tall with 4 pixels between them, starting at
        // y = 34, so "Gamma" spans y = 82 to 102.
        h.moveTo(400.0f, 90.0f);
        h.frame(build);
        h.input.primaryButtonDown = true;
        h.frame(build);
        h.input.primaryButtonDown = false;
        h.frame(build);
        REQUIRE(r.changed);
        REQUIRE(selected == 2);

        h.frame(build);
        REQUIRE_FALSE(r.changed);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Beta"));
        REQUIRE(drawsText(h.context.getDrawList(), "Gamma"));
    }
    SUBCASE("closes when the box is clicked again")
    {
        h.click(400.0f, 16.0f, build);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Beta"));
        REQUIRE(selected == 0);
    }
}

TEST_CASE("devgui::colorEdit")
{
    // NOTE: The 40-pixel swatch at x = 321 opens a 260-pixel picker at
    // (321, 28). Its saturation and value square is at (329, 34, 220, 160)
    // and its hue bar at (555, 34, 18, 160).
    Harness h;
    auto value = Color{128, 128, 128, 255};
    devgui::Response r;
    const auto build = [&](devgui::UI& ui) { r = devgui::colorEdit(ui, "tint"_key, "Tint", value); };

    h.frame(build);
    REQUIRE(drawsText(h.context.getDrawList(), "#808080FF"));

    h.click(330.0f, 16.0f, build);

    // NOTE: Dragging past the top-right corner of the square selects full
    // saturation and value at the hue of gray, which is red.
    h.moveTo(400.0f, 100.0f);
    h.frame(build);
    h.input.primaryButtonDown = true;
    h.frame(build);
    h.moveTo(700.0f, 0.0f);
    h.frame(build);
    REQUIRE(r.changed);
    REQUIRE(value == Color{255, 0, 0, 255});
    h.input.primaryButtonDown = false;
    h.frame(build);

    SUBCASE("changes the hue")
    {
        // NOTE: A third of the way down the hue bar is green.
        h.moveTo(564.0f, 34.0f + 160.0f / 3.0f);
        h.frame(build);
        h.input.primaryButtonDown = true;
        h.frame(build);
        REQUIRE(value == Color{0, 255, 0, 255});
    }
    SUBCASE("keeps the hue at zero value")
    {
        h.click(564.0f, 34.0f + 160.0f / 3.0f, build);
        REQUIRE(value == Color{0, 255, 0, 255});

        // NOTE: Dragging to the bottom of the square makes black, from which
        // RGB alone cannot recover the hue. Moving back up restores green.
        h.moveTo(500.0f, 100.0f);
        h.frame(build);
        h.input.primaryButtonDown = true;
        h.frame(build);
        h.moveTo(700.0f, 300.0f);
        h.frame(build);
        REQUIRE(value == Color{0, 0, 0, 255});
        h.moveTo(700.0f, 0.0f);
        h.frame(build);
        REQUIRE(value == Color{0, 255, 0, 255});
    }
}

TEST_CASE("devgui::inputText")
{
    // NOTE: The field spans x = 321 to 792, and its text starts at x = 327.
    Harness h;
    std::string value;
    devgui::Response r;
    bool activated = false;
    bool deactivated = false;
    const auto build = [&](devgui::UI& ui) {
        r = devgui::inputText(ui, "name"_key, "Name", value, devgui::InputTextOptions{.placeholder = "Untitled", .purpose = textinput::TextInputPurpose::Text});
        activated = activated || r.activated;
        deactivated = deactivated || r.deactivated;
    };
    const auto type = [&](std::string_view text) {
        h.input.textInput = text;
        h.frame(build);
    };

    h.frame(build);
    REQUIRE(drawsText(h.context.getDrawList(), "Untitled"));

    h.click(400.0f, 16.0f, build);
    REQUIRE(activated);
    REQUIRE(r.active);
    REQUIRE(h.context.getInputCapture().keyboard);

    SUBCASE("edits text with typing and keys")
    {
        type("abc");
        REQUIRE(value == "abc");
        REQUIRE(r.changed);

        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value == "ab");

        h.pressKey(devgui::EditKey::LeftArrow, build);
        type("X");
        REQUIRE(value == "aXb");

        h.pressKey(devgui::EditKey::Home, build);
        h.pressKey(devgui::EditKey::Delete, build);
        REQUIRE(value == "Xb");
    }
    SUBCASE("ignores control characters in typed text")
    {
        type("a\bb\r\n");
        REQUIRE(value == "ab");
    }
    SUBCASE("keeps editing on character boundaries after an external value replacement")
    {
        type("ab");
        h.pressKey(devgui::EditKey::LeftArrow, build);

        // NOTE: U+732B, "cat" in Japanese. Offset 1 from the old ASCII value
        // lies inside this three-byte character and must move back to zero.
        const auto replaceValue = [&] {
            value = "\xE7\x8C\xAB";
            h.context.invalidate();
        };

        SUBCASE("inserts before the complete replacement character")
        {
            replaceValue();
            type("x");
            REQUIRE(value == "x\xE7\x8C\xAB");
        }
        SUBCASE("does not backspace through part of the replacement character")
        {
            replaceValue();
            h.pressKey(devgui::EditKey::Backspace, build);
            REQUIRE(value == "\xE7\x8C\xAB");
        }
        SUBCASE("deletes the complete replacement character")
        {
            replaceValue();
            h.pressKey(devgui::EditKey::Delete, build);
            REQUIRE(value.empty());
        }
        SUBCASE("clamps both ends of an old selection")
        {
            h.input.shiftDown = true;
            h.pressKey(devgui::EditKey::RightArrow, build);
            h.input.shiftDown = false;
            replaceValue();
            type("x");
            REQUIRE(value == "x\xE7\x8C\xAB");
        }
    }
    SUBCASE("replaces the selection")
    {
        type("hello");
        h.input.shiftDown = true;
        h.pressKey(devgui::EditKey::Home, build);
        h.input.shiftDown = false;
        type("bye");
        REQUIRE(value == "bye");

        h.input.shortcutDown = true;
        h.pressKey(devgui::EditKey::A, build);
        h.input.shortcutDown = false;
        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value.empty());
    }
    SUBCASE("erases a Thai character with its marks")
    {
        // NOTE: U+0E01 THAI CHARACTER KO KAI followed by U+0E35 THAI CHARACTER
        // SARA II, which sits above it.
        type("\xE0\xB8\x81\xE0\xB8\xB5");
        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value.empty());
    }
    SUBCASE("erases a decomposed kana and a keycap whole")
    {
        // NOTE: U+30AB KATAKANA LETTER KA with U+3099 COMBINING
        // KATAKANA-HIRAGANA VOICED SOUND MARK, then the keycap digit one: "1",
        // U+FE0F VARIATION SELECTOR-16, and U+20E3 COMBINING ENCLOSING KEYCAP.
        type("\xE3\x82\xAB\xE3\x82\x99"
             "1\xEF\xB8\x8F\xE2\x83\xA3");
        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value == "\xE3\x82\xAB\xE3\x82\x99");
        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value.empty());
    }
    SUBCASE("moves over a flag and deletes it whole")
    {
        // NOTE: The flags of Japan (U+1F1EF U+1F1F5) and the United States
        // (U+1F1FA U+1F1F8).
        type("\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8");
        h.pressKey(devgui::EditKey::LeftArrow, build);
        h.pressKey(devgui::EditKey::Delete, build);
        REQUIRE(value == "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5");
        h.pressKey(devgui::EditKey::Home, build);
        h.pressKey(devgui::EditKey::RightArrow, build);
        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value.empty());
    }
    SUBCASE("places the caret where clicked")
    {
        // NOTE: Each letter is 7 pixels wide, so x = 327 + 15 is nearest to the
        // boundary after "he".
        type("hello");
        h.click(342.0f, 16.0f, build);
        type("_");
        REQUIRE(value == "he_llo");
    }
    SUBCASE("repeats a held key")
    {
        type("abcdef");
        h.input.timeSeconds = 1.0;
        h.input.setKeyDown(devgui::EditKey::Backspace, true);
        h.frame(build);
        REQUIRE(value == "abcde");

        h.input.timeSeconds = 1.3;
        h.frame(build);
        REQUIRE(value == "abcde");

        // NOTE: The context wakes up for the first repeat.
        h.input.timeSeconds = 1.46;
        REQUIRE(h.context.needsUpdate(h.input));
        h.frame(build);
        REQUIRE(value == "abcd");

        h.input.timeSeconds = 1.5;
        h.frame(build);
        REQUIRE(value == "abc");
        h.input.setKeyDown(devgui::EditKey::Backspace, false);
        h.frame(build);
    }
    SUBCASE("keeps the text on Enter")
    {
        type("abc");
        h.pressKey(devgui::EditKey::Enter, build);
        REQUIRE(deactivated);
        REQUIRE_FALSE(r.active);
        REQUIRE(value == "abc");
        REQUIRE_FALSE(h.context.getInputCapture().keyboard);
    }
    SUBCASE("restores the text on Escape")
    {
        type("abc");
        h.pressKey(devgui::EditKey::Escape, build);
        REQUIRE(deactivated);
        REQUIRE(value.empty());
    }
    SUBCASE("loses focus to a press elsewhere")
    {
        type("abc");
        h.click(100.0f, 300.0f, build);
        REQUIRE(deactivated);
        REQUIRE(value == "abc");
        type("d");
        REQUIRE(value == "abc");
    }
    SUBCASE("does not treat an outside held Enter as a new key when focus returns")
    {
        type("abc");
        h.click(100.0f, 300.0f, build);
        REQUIRE_FALSE(r.active);

        const auto rebuild = [&] {
            const auto& context = h.context;
            const auto needed = context.needsUpdate(h.input);
            if (needed) {
                h.frame(build);
            }
            return needed;
        };

        h.input.setKeyDown(devgui::EditKey::Enter, true);
        REQUIRE(rebuild());
        REQUIRE_FALSE(r.active);
        const auto builtFrames = h.context.getFrameCount();
        h.input.timeSeconds = 1.0;
        REQUIRE_FALSE(rebuild());
        REQUIRE_FALSE(rebuild());
        REQUIRE(h.context.getFrameCount() == builtFrames);

        h.moveTo(400.0f, 16.0f);
        REQUIRE(rebuild());
        h.input.primaryButtonDown = true;
        REQUIRE(rebuild());
        REQUIRE(r.activated);
        REQUIRE(r.active);
        REQUIRE_FALSE(r.deactivated);

        h.input.primaryButtonDown = false;
        REQUIRE(rebuild());
        REQUIRE(r.active);
        h.input.setKeyDown(devgui::EditKey::Enter, false);
        REQUIRE(rebuild());
        REQUIRE(r.active);
        REQUIRE_FALSE(r.deactivated);
        h.input.setKeyDown(devgui::EditKey::Enter, true);
        REQUIRE(rebuild());
        REQUIRE_FALSE(r.active);
        REQUIRE(r.deactivated);
        REQUIRE(value == "abc");
    }
}

TEST_CASE("devgui::inputText with text input events")
{
    // NOTE: The field spans x = 321 to 792, and its text starts at x = 327.
    Harness h;
    std::string value;
    devgui::Response r;
    bool deactivated = false;
    const auto build = [&](devgui::UI& ui) {
        r = devgui::inputText(ui, "name"_key, "Name", value);
        deactivated = deactivated || r.deactivated;
    };

    h.click(400.0f, 16.0f, build);
    REQUIRE(r.active);
    const auto focused = h.context.getFocusedTextField();
    REQUIRE(focused.has_value());
    const auto id = focused->id;
    REQUIRE(id != 0);

    std::vector<textinput::TextInputEvent> events;
    const auto send = [&](std::initializer_list<textinput::TextInputEvent> list) {
        events.assign(list);
        h.input.textInputEvents = events;
        h.frame(build);
    };
    const auto makeEvent = [&](textinput::TextInputEventKind kind, std::string_view text) {
        textinput::TextInputEvent event;
        event.kind = kind;
        event.fieldID = id;
        event.text = text;
        return event;
    };
    const auto commit = [&](std::string_view text) {
        return makeEvent(textinput::TextInputEventKind::Commit, text);
    };
    const auto compose = [&](std::string_view text, u32 caret, u32 targetStart, u32 targetEnd) {
        auto event = makeEvent(textinput::TextInputEventKind::CompositionUpdate, text);
        event.caret = caret;
        event.targetStart = targetStart;
        event.targetEnd = targetEnd;
        return event;
    };
    const auto endComposition = [&] {
        return makeEvent(textinput::TextInputEventKind::CompositionEnd, {});
    };

    SUBCASE("reports the caret and the text of the focused field")
    {
        REQUIRE(focused->caretRect.x == doctest::Approx(327.0f));
        REQUIRE(focused->surroundingText.empty());

        send({commit("ab")});
        REQUIRE(r.changed);
        REQUIRE(value == "ab");
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->id == id);
        const std::string surroundingText{field->surroundingText};
        REQUIRE(surroundingText == "ab");
        REQUIRE(field->caret == 2);
        REQUIRE(field->anchor == 2);
        REQUIRE(field->caretRect.x == doctest::Approx(341.0f));

        h.pressKey(devgui::EditKey::Enter, build);
        REQUIRE_FALSE(h.context.getFocusedTextField().has_value());
    }
    SUBCASE("asks for a frame for text input events")
    {
        REQUIRE_FALSE(h.context.needsUpdate(h.input));
        events.assign({commit("a")});
        h.input.textInputEvents = events;
        REQUIRE(h.context.needsUpdate(h.input));
    }
    SUBCASE("shows the composition without changing the value")
    {
        send({commit("ab")});
        send({compose("xyz", 3, 1, 3)});
        REQUIRE_FALSE(r.changed);
        REQUIRE(value == "ab");
        REQUIRE(drawsText(h.context.getDrawList(), "xyz"));

        // NOTE: The candidate window goes next to the converted part, which
        // starts after "ab" and "x".
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        const std::string surroundingText{field->surroundingText};
        REQUIRE(surroundingText == "ab");
        REQUIRE(field->caretRect.x == doctest::Approx(348.0f));

        send({commit("XYZ"), endComposition()});
        REQUIRE(r.changed);
        REQUIRE(value == "abXYZ");
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "xyz"));
    }
    SUBCASE("leaves the Enter that confirms a composition to the input method")
    {
        send({compose("x", 1, 0, 1)});
        h.input.setKeyDown(devgui::EditKey::Enter, true);
        send({commit("X"), endComposition()});
        REQUIRE(r.active);
        REQUIRE_FALSE(deactivated);
        REQUIRE(value == "X");

        h.input.setKeyDown(devgui::EditKey::Enter, false);
        h.frame(build);
        REQUIRE(r.active);

        h.pressKey(devgui::EditKey::Enter, build);
        REQUIRE(deactivated);
        REQUIRE(value == "X");
    }
    SUBCASE("keeps the editing keys when a composition ends that never began")
    {
        send({commit("ab")});
        h.input.setKeyDown(devgui::EditKey::Backspace, true);
        send({endComposition()});
        h.input.setKeyDown(devgui::EditKey::Backspace, false);
        h.frame(build);
        REQUIRE(value == "a");
    }
    SUBCASE("leaves editing keys to the input method while it composes")
    {
        send({commit("ab")});
        send({compose("x", 1, 0, 1)});
        h.pressKey(devgui::EditKey::Backspace, build);
        REQUIRE(value == "ab");
        h.pressKey(devgui::EditKey::Escape, build);
        REQUIRE(r.active);
        REQUIRE(value == "ab");
    }
    SUBCASE("ignores events for another field")
    {
        auto other = commit("zz");
        other.fieldID = id + 1;
        send({other});
        REQUIRE_FALSE(r.changed);
        REQUIRE(value.empty());
    }
    SUBCASE("keeps the selection when a composition is canceled")
    {
        send({commit("abc")});
        h.input.shortcutDown = true;
        h.pressKey(devgui::EditKey::A, build);
        h.input.shortcutDown = false;

        send({compose("x", 1, 0, 1)});
        send({endComposition()});
        REQUIRE(value == "abc");
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->anchor == 0);
        REQUIRE(field->caret == 3);

        send({commit("z")});
        REQUIRE(value == "z");
    }
    SUBCASE("deletes text around the selection")
    {
        send({commit("abcd")});
        h.pressKey(devgui::EditKey::LeftArrow, build);

        auto deletion = makeEvent(textinput::TextInputEventKind::DeleteSurrounding, {});
        deletion.deleteBefore = 1;
        deletion.deleteAfter = 1;
        send({deletion, commit("X")});
        REQUIRE(value == "abX");
    }
    SUBCASE("selects what the service selects")
    {
        // NOTE: The offsets keep whole characters, so the selection never
        // splits the two-byte letter.
        send({commit("ab\u{00E9}d")});
        auto selection = makeEvent(textinput::TextInputEventKind::SetSelection, {});
        selection.caret = 1;
        selection.anchor = 4;
        send({selection});
        REQUIRE_FALSE(r.changed);
        auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->caret == 1);
        REQUIRE(field->anchor == 4);

        selection.caret = 3;
        selection.anchor = 3;
        send({selection, commit("X")});
        REQUIRE(value == "abX\u{00E9}d");
        field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->caret == 3);
    }
    SUBCASE("keeps the composition when a press elsewhere ends the editing")
    {
        send({commit("ab")});
        send({compose("xy", 2, 0, 2)});
        h.click(100.0f, 300.0f, build);
        REQUIRE(deactivated);
        REQUIRE(value == "abxy");
        REQUIRE_FALSE(h.context.getFocusedTextField().has_value());
    }
}

TEST_CASE("devgui::inputText selects words and lines")
{
    // NOTE: The text starts at x = 327, and each byte is 7 pixels wide, so the
    // "w" of "world" covers x = 369 to 376.
    Harness h;
    std::string value = "hello world";
    devgui::InputTextOptions options;
    devgui::Response r;
    const auto build = [&](devgui::UI& ui) { r = devgui::inputText(ui, "name"_key, "Name", value, options); };
    const auto press = [&](f32 x, f64 time) {
        h.moveTo(x, 16.0f);
        h.input.timeSeconds = time;
        h.input.primaryButtonDown = true;
        h.frame(build);
    };
    const auto release = [&] {
        h.input.primaryButtonDown = false;
        h.frame(build);
    };
    const auto requireSelection = [&](u32 anchor, u32 caret) {
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->anchor == anchor);
        REQUIRE(field->caret == caret);
    };
    h.frame(build);

    SUBCASE("a double click selects a word, and a drag extends it by words")
    {
        press(371.0f, 1.0);
        release();
        press(371.0f, 1.1);
        requireSelection(6, 11);

        h.moveTo(330.0f, 16.0f);
        h.frame(build);
        requireSelection(11, 0);
        release();
        requireSelection(11, 0);
    }
    SUBCASE("a triple click selects the line")
    {
        press(371.0f, 1.0);
        release();
        press(371.0f, 1.1);
        release();
        press(371.0f, 1.2);
        requireSelection(0, 11);
        release();
        requireSelection(0, 11);
    }
    SUBCASE("a double click selects a whole password")
    {
        options.purpose = textinput::TextInputPurpose::Password;
        press(371.0f, 1.0);
        release();
        press(371.0f, 1.1);
        release();
        h.input.textInput = "x";
        h.frame(build);
        REQUIRE(value == "x");
    }
}

TEST_CASE("devgui::inputText focus transfer")
{
    for (u32 scenario = 0; scenario < 4; ++scenario) {
        const auto source = scenario / 2;
        const bool commit = (scenario % 2) != 0;
        INFO("source field: ", source, ", commit: ", commit);
        Harness h;
        std::array<std::string, 2> values;
        std::array<devgui::Response, 2> responses;
        const auto build = [&](devgui::UI& ui) {
            for (u32 i = 0; i < values.size(); ++i) {
                responses[i] = devgui::inputText(ui, "field"_key.at(i), "Field", values[i]);
            }
        };
        h.frame(build);
        const auto target = 1 - source;
        h.click(330.0f, 16.0f + static_cast<f32>(source) * 24.0f, build);
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        const auto sourceID = field->id;

        textinput::TextInputEvent composition;
        composition.kind = textinput::TextInputEventKind::CompositionUpdate;
        composition.fieldID = sourceID;
        composition.text = "pending";
        composition.caret = 7;
        std::array events{composition};
        h.input.textInputEvents = events;
        h.frame(build);
        REQUIRE(values[source].empty());

        if (commit) {
            events[0].kind = textinput::TextInputEventKind::Commit;
            events[0].text = "confirmed";
            h.input.textInputEvents = events;
        }

        h.moveTo(330.0f, 16.0f + static_cast<f32>(target) * 24.0f);
        h.input.primaryButtonDown = true;
        h.frame(build);
        REQUIRE(values[source] == events[0].text);
        REQUIRE(values[target].empty());
        REQUIRE(responses[source].changed);
        REQUIRE(responses[source].deactivated);
        REQUIRE_FALSE(responses[source].active);
        REQUIRE(responses[target].activated);
        REQUIRE(responses[target].active);
        const auto newField = h.context.getFocusedTextField();
        REQUIRE(newField.has_value());
        REQUIRE(newField->id == responses[target].id.value);

        h.input.primaryButtonDown = false;
        h.frame(build);
        REQUIRE_FALSE(responses[source].changed);
        REQUIRE_FALSE(responses[source].deactivated);
        h.input.textInput = "new";
        h.frame(build);
        REQUIRE(values[target] == "new");
        REQUIRE(values[source] == events[0].text);
    }
}

TEST_CASE("devgui::inputText secondary focus transfer")
{
    for (u32 source = 0; source < 2; ++source) {
        INFO("source field: ", source);
        Harness h;
        auto clipboardService = std::make_shared<FakeClipboardService>();
        h.context.setClipboardService(clipboardService);
        std::array<std::string, 2> values;
        std::array<bool, 2> deactivated = {};
        std::array<devgui::Response, 2> responses;
        const auto build = [&](devgui::UI& ui) {
            for (u32 i = 0; i < values.size(); ++i) {
                responses[i] = devgui::inputText(ui, "field"_key.at(i), "Field", values[i]);
                deactivated[i] = deactivated[i] || responses[i].deactivated;
            }
        };
        h.frame(build);
        const auto target = 1 - source;
        h.click(330.0f, 16.0f + static_cast<f32>(source) * 24.0f, build);
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        textinput::TextInputEvent composition;
        composition.kind = textinput::TextInputEventKind::CompositionUpdate;
        composition.fieldID = field->id;
        composition.text = "pending";
        composition.caret = 7;
        const std::array events{composition};
        h.input.textInputEvents = events;
        h.frame(build);

        h.moveTo(330.0f, 16.0f + static_cast<f32>(target) * 24.0f);
        h.input.secondaryButtonDown = true;
        h.frame(build);
        h.input.secondaryButtonDown = false;
        h.frame(build);
        REQUIRE(h.context.needsUpdate(h.input));
        clipboardService->events.push_back(makeClipboardEvent(
            clipboard::ClipboardEventKind::Paste, 0, clipboard::ClipboardStatus::Succeeded, "pasted"));
        h.frame(build);
        clipboardService->events.clear();
        REQUIRE(values[source] == "pending");
        REQUIRE(values[target] == "pasted");
        REQUIRE(deactivated[source]);
        REQUIRE_FALSE(deactivated[target]);
        REQUIRE(responses[target].active);
    }
}

TEST_CASE("devgui::inputText purposes")
{
    // NOTE: The field spans x = 321 to 792, and its text starts at x = 327.
    // A password dot is round(14 * 0.6) = 8 pixels wide.
    Harness h;
    std::string value;
    auto purpose = textinput::TextInputPurpose::Text;
    const auto build = [&](devgui::UI& ui) {
        devgui::inputText(ui, "field"_key, "Field", value, devgui::InputTextOptions{.placeholder = {}, .purpose = purpose});
    };
    const auto type = [&](std::string_view text) {
        h.input.textInput = text;
        h.frame(build);
    };

    SUBCASE("hides a password and keeps it from the text input service")
    {
        purpose = textinput::TextInputPurpose::Password;
        h.click(400.0f, 16.0f, build);
        type("secret");
        REQUIRE(value == "secret");
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "secret"));

        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->purpose == textinput::TextInputPurpose::Password);
        REQUIRE(field->surroundingText.empty());
        REQUIRE(field->caret == 0);
        REQUIRE(field->caretRect.x == doctest::Approx(375.0f));

        h.pressKey(devgui::EditKey::Enter, build);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "secret"));
    }
    SUBCASE("places the caret between password dots")
    {
        purpose = textinput::TextInputPurpose::Password;
        value = "abcd";
        h.click(345.0f, 16.0f, build);
        type("X");
        REQUIRE(value == "abXcd");
    }
    SUBCASE("accepts only the characters of an integer")
    {
        purpose = textinput::TextInputPurpose::Integer;
        h.click(400.0f, 16.0f, build);
        type("-1a2.5");
        REQUIRE(value == "-125");

        // NOTE: U+FF13 and U+FF14, full-width 3 and 4, which input methods type.
        type("\xEF\xBC\x93\xEF\xBC\x94");
        REQUIRE(value == "-12534");
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->purpose == textinput::TextInputPurpose::Integer);
    }
    SUBCASE("accepts only the characters of a number")
    {
        purpose = textinput::TextInputPurpose::Number;
        h.click(400.0f, 16.0f, build);
        type("1.5e3x");
        REQUIRE(value == "1.5e3");
    }
    SUBCASE("passes other purposes to the text input service")
    {
        purpose = textinput::TextInputPurpose::Search;
        h.click(400.0f, 16.0f, build);
        type("abc");
        REQUIRE(value == "abc");
        const auto field = h.context.getFocusedTextField();
        REQUIRE(field.has_value());
        REQUIRE(field->purpose == textinput::TextInputPurpose::Search);
        const std::string surroundingText{field->surroundingText};
        REQUIRE(surroundingText == "abc");
    }
}

TEST_CASE("devgui::inputText clipboard")
{
    // NOTE: The field spans x = 321 to 792. Its context menu opens where the
    // pointer is released, at (400, 16), so its rows start at (408, 24): Cut at
    // y = 24, Copy at 48, Paste at 72, and Select All at 104 after the
    // separator.
    using clipboard::ClipboardEventKind;
    using clipboard::ClipboardStatus;

    Harness h;
    auto fake = std::make_shared<FakeClipboardService>();
    h.context.setClipboardService(fake);
    std::string value;
    devgui::Response r;
    auto purpose = textinput::TextInputPurpose::Text;
    const auto build = [&](devgui::UI& ui) {
        r = devgui::inputText(ui, "name"_key, "Name", value, devgui::InputTextOptions{.placeholder = {}, .purpose = purpose});
    };
    const auto type = [&](std::string_view text) {
        h.input.textInput = text;
        h.frame(build);
    };
    const auto shortcut = [&](devgui::EditKey key) {
        h.input.shortcutDown = true;
        h.pressKey(key, build);
        h.input.shortcutDown = false;
    };
    const auto deliver = [&](const clipboard::ClipboardEvent& event) {
        fake->events = {event};
        h.frame(build);
        fake->events.clear();
    };
    const auto openMenu = [&] {
        h.moveTo(400.0f, 16.0f);
        h.frame(build);
        h.input.secondaryButtonDown = true;
        h.frame(build);
        h.input.secondaryButtonDown = false;
        h.frame(build);

        // NOTE: The first frame measures the menu without showing it.
        h.frame(build);
    };

    h.click(400.0f, 16.0f, build);
    type("hello");

    SUBCASE("copies the selection")
    {
        shortcut(devgui::EditKey::A);
        shortcut(devgui::EditKey::C);
        REQUIRE(fake->writes.size() == 1);
        REQUIRE(fake->writes[0] == "hello");
        REQUIRE(value == "hello");
    }
    SUBCASE("copies nothing without a selection")
    {
        shortcut(devgui::EditKey::C);
        REQUIRE(fake->writes.empty());
    }
    SUBCASE("cuts the selection once the clipboard holds it")
    {
        shortcut(devgui::EditKey::A);
        shortcut(devgui::EditKey::X);
        REQUIRE(fake->writes.size() == 1);
        REQUIRE(value == "hello");

        deliver(makeClipboardEvent(ClipboardEventKind::WriteCompleted, fake->lastWrite, ClipboardStatus::Succeeded, {}));
        REQUIRE(r.changed);
        REQUIRE(value.empty());
    }
    SUBCASE("keeps the text when the cut fails")
    {
        shortcut(devgui::EditKey::A);
        shortcut(devgui::EditKey::X);
        deliver(makeClipboardEvent(ClipboardEventKind::WriteCompleted, fake->lastWrite, ClipboardStatus::Failed, {}));
        REQUIRE(value == "hello");
    }
    SUBCASE("keeps the text when it changed during the cut")
    {
        shortcut(devgui::EditKey::A);
        shortcut(devgui::EditKey::X);
        type("x");
        deliver(makeClipboardEvent(ClipboardEventKind::WriteCompleted, fake->lastWrite, ClipboardStatus::Succeeded, {}));
        REQUIRE(value == "x");
    }
    SUBCASE("pastes what the clipboard reads, with line breaks as spaces")
    {
        shortcut(devgui::EditKey::V);
        REQUIRE(fake->reads == 1);
        REQUIRE(value == "hello");

        deliver(makeClipboardEvent(ClipboardEventKind::ReadCompleted, fake->lastRead, ClipboardStatus::Succeeded, "a\nb"));
        REQUIRE(r.changed);
        REQUIRE(value == "helloa b");
    }
    SUBCASE("ignores a failed read")
    {
        shortcut(devgui::EditKey::V);
        deliver(makeClipboardEvent(ClipboardEventKind::ReadCompleted, fake->lastRead, ClipboardStatus::Denied, {}));
        REQUIRE(value == "hello");
    }
    SUBCASE("ignores a read that ends after the field lost focus")
    {
        shortcut(devgui::EditKey::V);
        h.pressKey(devgui::EditKey::Enter, build);
        h.click(400.0f, 16.0f, build);
        deliver(makeClipboardEvent(ClipboardEventKind::ReadCompleted, fake->lastRead, ClipboardStatus::Succeeded, "x"));
        REQUIRE(value == "hello");
    }
    SUBCASE("leaves the paste shortcut to platforms with paste events")
    {
        fake->capabilities.pasteEvents = clipboard::FeatureSupport::Available;
        shortcut(devgui::EditKey::V);
        REQUIRE(fake->reads == 0);

        deliver(makeClipboardEvent(ClipboardEventKind::Paste, 0, ClipboardStatus::Succeeded, "!"));
        REQUIRE(value == "hello!");
    }
    SUBCASE("applies the field's purpose to pasted text")
    {
        purpose = textinput::TextInputPurpose::Integer;
        shortcut(devgui::EditKey::A);
        shortcut(devgui::EditKey::V);
        deliver(makeClipboardEvent(ClipboardEventKind::ReadCompleted, fake->lastRead, ClipboardStatus::Succeeded, "12ab3"));
        REQUIRE(value == "123");
    }
    SUBCASE("keeps a password from the clipboard")
    {
        purpose = textinput::TextInputPurpose::Password;
        shortcut(devgui::EditKey::A);
        shortcut(devgui::EditKey::C);
        shortcut(devgui::EditKey::X);
        REQUIRE(fake->writes.empty());
        REQUIRE(value == "hello");
    }
    SUBCASE("asks for a frame for clipboard events")
    {
        REQUIRE_FALSE(h.context.needsUpdate(h.input));
        fake->events = {makeClipboardEvent(ClipboardEventKind::Paste, 0, ClipboardStatus::Succeeded, "!")};
        REQUIRE(h.context.needsUpdate(h.input));
        fake->events.clear();
    }
    SUBCASE("offers the commands in a context menu")
    {
        openMenu();
        REQUIRE(drawsText(h.context.getDrawList(), "Select All"));
        h.click(430.0f, 114.0f, build);
        REQUIRE(r.active);

        openMenu();
        h.click(430.0f, 58.0f, build);
        REQUIRE(r.active);
        REQUIRE(fake->writes.size() == 1);
        REQUIRE(fake->writes[0] == "hello");

        openMenu();
        h.click(430.0f, 82.0f, build);
        REQUIRE(fake->reads == 1);
    }
    SUBCASE("reads the clipboard for the menu's Paste even with paste events")
    {
        fake->capabilities.pasteEvents = clipboard::FeatureSupport::Available;
        openMenu();
        h.click(430.0f, 82.0f, build);
        REQUIRE(fake->reads == 1);
    }
    SUBCASE("gives focus to a field that the menu opens on")
    {
        h.pressKey(devgui::EditKey::Enter, build);
        REQUIRE_FALSE(r.active);
        openMenu();
        REQUIRE(r.active);
        h.click(430.0f, 114.0f, build);
        openMenu();
        h.click(430.0f, 58.0f, build);
        REQUIRE(r.active);
        REQUIRE(fake->writes.size() == 1);
        REQUIRE(fake->writes[0] == "hello");
    }
    SUBCASE("labels shortcuts with Command on Apple hosts")
    {
        h.input.shortcutUsesSuper = true;
        openMenu();
        REQUIRE(drawsText(h.context.getDrawList(), "Cmd+C"));
        REQUIRE(drawsText(h.context.getDrawList(), "Cmd+X"));
        REQUIRE(drawsText(h.context.getDrawList(), "Cmd+V"));
        REQUIRE(drawsText(h.context.getDrawList(), "Cmd+A"));
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Ctrl+C"));
    }
    SUBCASE("labels shortcuts with Control on other hosts")
    {
        h.input.shortcutUsesSuper = false;
        openMenu();
        REQUIRE(drawsText(h.context.getDrawList(), "Ctrl+C"));
        REQUIRE(drawsText(h.context.getDrawList(), "Ctrl+X"));
        REQUIRE(drawsText(h.context.getDrawList(), "Ctrl+V"));
        REQUIRE(drawsText(h.context.getDrawList(), "Ctrl+A"));
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Cmd+C"));
    }
}

TEST_CASE("devgui::inputTextWithSuggestions")
{
    // NOTE: The field spans x = 321 to 792. Its suggestions open 2 pixels below
    // it, so the first one spans y = 34 to 54 and the second y = 58 to 78.
    Harness h;
    constexpr std::array<std::string_view, 4> names = {{"Apple", "Apricot", "Banana", "Grape"}};
    std::string value;
    std::vector<std::string_view> matches;
    devgui::SuggestionResponse r;
    std::optional<std::size_t> chosen;
    const auto build = [&](devgui::UI& ui) {
        // NOTE: The application decides the suggestions from the value.
        matches.clear();
        if (!value.empty()) {
            for (const auto name : names) {
                if (name.find(value) != std::string_view::npos) {
                    matches.push_back(name);
                }
            }
        }
        r = devgui::inputTextWithSuggestions(ui, "search"_key, "Search", value, matches);
        if (r.chosen) {
            chosen = r.chosen;
        }
    };
    const auto type = [&](std::string_view text) {
        h.input.textInput = text;
        h.frame(build);
    };

    h.click(400.0f, 16.0f, build);
    REQUIRE(r.field.active);
    REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Apple"));

    // NOTE: The suggestions follow the text from the frame after it changes,
    // which the widget asks for.
    type("Ap");
    REQUIRE(h.context.needsUpdate(h.input));
    h.frame(build);
    REQUIRE(drawsText(h.context.getDrawList(), "Apple"));
    REQUIRE(drawsText(h.context.getDrawList(), "Apricot"));
    REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Grape"));

    SUBCASE("chooses the highlighted suggestion with Enter")
    {
        h.pressKey(devgui::EditKey::DownArrow, build);
        h.pressKey(devgui::EditKey::DownArrow, build);
        h.pressKey(devgui::EditKey::UpArrow, build);
        h.pressKey(devgui::EditKey::DownArrow, build);
        REQUIRE(value == "Ap");

        h.input.setKeyDown(devgui::EditKey::Enter, true);
        h.frame(build);
        REQUIRE(value == "Apricot");
        REQUIRE(r.chosen == std::optional<std::size_t>{1});
        REQUIRE(r.field.deactivated);
        h.input.setKeyDown(devgui::EditKey::Enter, false);
        h.frame(build);
        REQUIRE_FALSE(r.field.active);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Apple"));
    }
    SUBCASE("keeps the typed text on Enter without a highlight")
    {
        h.pressKey(devgui::EditKey::Enter, build);
        REQUIRE(value == "Ap");
        REQUIRE_FALSE(chosen);
        REQUIRE_FALSE(r.field.active);
    }
    SUBCASE("chooses a clicked suggestion")
    {
        h.click(400.0f, 44.0f, build);
        REQUIRE(value == "Apple");
        REQUIRE(chosen == std::optional<std::size_t>{0});
        REQUIRE_FALSE(r.field.active);
    }
    SUBCASE("closes the list on Escape and opens it again on typing")
    {
        h.pressKey(devgui::EditKey::Escape, build);
        REQUIRE(value == "Ap");
        REQUIRE(r.field.active);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Apple"));

        type("r");
        h.frame(build);
        REQUIRE(value == "Apr");
        REQUIRE(drawsText(h.context.getDrawList(), "Apricot"));
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Apple"));
    }
    SUBCASE("keeps the list open while the field is clicked")
    {
        h.click(330.0f, 16.0f, build);
        REQUIRE(r.field.active);
        REQUIRE(drawsText(h.context.getDrawList(), "Apple"));
        REQUIRE_FALSE(chosen);
    }
    SUBCASE("closes the list when a press ends the editing")
    {
        h.click(100.0f, 300.0f, build);
        REQUIRE_FALSE(r.field.active);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Apple"));
        REQUIRE(value == "Ap");
    }
}

TEST_CASE("devgui::inputTextWithSuggestions scrolls to the highlight")
{
    // NOTE: The list shows 8 of the 12 suggestions in 8 * 20 + 7 * 4 + 12 =
    // 200 pixels below the field, from y = 28 to 228. The tenth suggestion
    // starts at y = 34 + 9 * 24 = 250, out of view until the highlight reaches
    // it.
    Harness h;
    constexpr std::array<std::string_view, 12> names = {{
        "m00",
        "m01",
        "m02",
        "m03",
        "m04",
        "m05",
        "m06",
        "m07",
        "m08",
        "m09",
        "m10",
        "m11",
    }};
    std::string value;
    const auto build = [&](devgui::UI& ui) {
        const auto suggestions = value.empty() ? std::span<const std::string_view>{} : std::span<const std::string_view>{names};
        [[maybe_unused]] const auto r = devgui::inputTextWithSuggestions(ui, "search"_key, "Search", value, suggestions);
    };

    h.click(400.0f, 16.0f, build);
    h.input.textInput = "m";
    h.frame(build);
    h.frame(build);
    REQUIRE(drawsText(h.context.getDrawList(), "m07"));
    REQUIRE_FALSE(drawsText(h.context.getDrawList(), "m09"));

    for (i32 i = 0; i < 10; ++i) {
        h.pressKey(devgui::EditKey::DownArrow, build);
    }
    REQUIRE(drawsText(h.context.getDrawList(), "m09"));
    REQUIRE_FALSE(drawsText(h.context.getDrawList(), "m00"));
}

TEST_CASE("devgui::curveEditor")
{
    // NOTE: The 120-pixel graph spans x = 321 to 792 and y = 6 to 126. Its plot
    // is inset by 8 pixels: x = 329 to 784 and y = 14 to 118.
    Harness h;
    std::vector<devgui::CurvePoint> points = {{0.0f, 0.0f}, {1.0f, 1.0f}};
    devgui::Response r;
    const auto build = [&](devgui::UI& ui) {
        r = devgui::curveEditor(ui, "size"_key, "Size", points, devgui::CurveEditorOptions{.minY = 0.0f, .maxY = 1.0f, .height = 120.0f});
    };
    const auto press = [&](f32 x, f32 y, pomdog::f64 time) {
        h.input.timeSeconds = time;
        h.moveTo(x, y);
        h.frame(build);
        h.input.primaryButtonDown = true;
        h.frame(build);
        h.input.primaryButtonDown = false;
        h.frame(build);
    };

    SUBCASE("drags a point between its neighbors")
    {
        h.moveTo(329.0f, 118.0f);
        h.frame(build);
        h.input.primaryButtonDown = true;
        h.frame(build);
        h.moveTo(329.0f + 455.0f * 0.5f, 14.0f + 104.0f * 0.5f);
        h.frame(build);
        REQUIRE(r.changed);
        REQUIRE(points[0].x == doctest::Approx(0.5));
        REQUIRE(points[0].y == doctest::Approx(0.5));

        // NOTE: The point cannot pass its right neighbor at x = 1.
        h.moveTo(900.0f, 14.0f);
        h.frame(build);
        REQUIRE(points[0].x == doctest::Approx(1.0));
        h.input.primaryButtonDown = false;
        h.frame(build);
    }
    SUBCASE("adds a point on a double click")
    {
        press(329.0f + 455.0f * 0.25f, 14.0f + 104.0f * 0.25f, 1.0);
        REQUIRE(points.size() == 2);
        press(329.0f + 455.0f * 0.25f, 14.0f + 104.0f * 0.25f, 1.1);
        REQUIRE(points.size() == 3);
        REQUIRE(points[1].x == doctest::Approx(0.25));
        REQUIRE(points[1].y == doctest::Approx(0.75));
    }
    SUBCASE("removes a point on a double click")
    {
        press(784.0f, 14.0f, 1.0);
        press(784.0f, 14.0f, 1.1);
        REQUIRE(points.size() == 1);

        // NOTE: The last point stays.
        press(329.0f, 118.0f, 2.0);
        press(329.0f, 118.0f, 2.1);
        REQUIRE(points.size() == 1);
    }
}

TEST_CASE("devgui::tooltip")
{
    Harness h;
    std::string_view text = "Short tip";
    const auto build = [&](devgui::UI& ui) {
        const auto r = devgui::button(ui, "ok"_key, "OK");
        devgui::tooltip(ui, r, text);
    };

    h.input.timeSeconds = 10.0;
    h.moveTo(12.0f, 10.0f);
    h.frame(build);
    REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Short tip"));

    SUBCASE("appears after the delay without other input")
    {
        h.input.timeSeconds = 10.4;
        REQUIRE_FALSE(h.context.needsUpdate(h.input));
        h.input.timeSeconds = 10.5;
        REQUIRE(h.context.needsUpdate(h.input));
        h.frame(build);

        const auto& drawList = h.context.getDrawList();
        REQUIRE(drawsText(drawList, "Short tip"));

        // NOTE: The tooltip lies above everything else.
        const auto ranges = drawList.getRanges();
        REQUIRE_FALSE(ranges.empty());
        REQUIRE(ranges.back().depth == std::numeric_limits<u64>::max());
    }
    SUBCASE("wraps long text")
    {
        // NOTE: 320 pixels hold 45 characters.
        text = "The quick brown fox jumps over the lazy dog. The quick brown fox jumps again.";
        h.input.timeSeconds = 11.0;
        h.frame(build);
        const auto& drawList = h.context.getDrawList();
        REQUIRE(drawsText(drawList, "The quick brown fox jumps over the lazy dog."));
        REQUIRE(drawsText(drawList, "The quick brown fox jumps again."));
    }
    SUBCASE("hides when the pointer leaves")
    {
        h.input.timeSeconds = 11.0;
        h.frame(build);
        h.moveTo(500.0f, 500.0f);
        h.frame(build);
        REQUIRE_FALSE(drawsText(h.context.getDrawList(), "Short tip"));
    }
}
