// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/experimental/clipboard/cocoa/clipboard_service_cocoa.h"
#include "pomdog/experimental/clipboard/clipboard_service.h"
#include "pomdog/experimental/clipboard/line_breaks.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Cocoa/Cocoa.h>
#include <string>
#include <utility>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::clipboard::detail::cocoa {
namespace {

class ClipboardServiceCocoa final : public ClipboardService {
public:
    ClipboardCapabilities getCapabilities() const noexcept override
    {
        return ClipboardCapabilities{
            .writeText = FeatureSupport::Available,
            .readText = FeatureSupport::Available,
            .pasteEvents = FeatureSupport::Unsupported,
        };
    }

    void update() override
    {
        events_.clear();
        std::swap(events_, pendingEvents_);
    }

    std::span<const ClipboardEvent> getEvents() const noexcept override
    {
        return events_;
    }

    u64 requestWriteText(std::string_view text) override
    {
        ClipboardEvent event;
        event.kind = ClipboardEventKind::WriteCompleted;
        event.requestID = nextRequestID_++;
        event.status = ClipboardStatus::Failed;

        std::string normalized;
        appendWithLF(text, normalized);
        NSString* value = [[NSString alloc] initWithBytes:normalized.data()
                                                   length:normalized.size()
                                                 encoding:NSUTF8StringEncoding];
        NSPasteboard* pasteboard = NSPasteboard.generalPasteboard;
        if ((value != nil) && (pasteboard != nil)) {
            [pasteboard clearContents];
            if ([pasteboard writeObjects:@[ value ]]) {
                event.status = ClipboardStatus::Succeeded;
            }
        }

        pendingEvents_.push_back(std::move(event));
        return pendingEvents_.back().requestID;
    }

    u64 requestReadText() override
    {
        ClipboardEvent event;
        event.kind = ClipboardEventKind::ReadCompleted;
        event.requestID = nextRequestID_++;
        event.status = ClipboardStatus::Failed;

        NSPasteboard* pasteboard = NSPasteboard.generalPasteboard;
        if (pasteboard != nil) {
            NSString* value = [pasteboard stringForType:NSPasteboardTypeString];
            if (value == nil) {
                event.status = ClipboardStatus::NoText;
                if (@available(macOS 15.4, *)) {
                    if (pasteboard.accessBehavior == NSPasteboardAccessBehaviorAlwaysDeny) {
                        event.status = ClipboardStatus::Denied;
                    }
                }
            }
            else if (NSData* utf8 = [value dataUsingEncoding:NSUTF8StringEncoding]; utf8 != nil) {
                event.status = ClipboardStatus::Succeeded;
                if (utf8.length != 0) {
                    appendWithLF(std::string_view{static_cast<const char*>(utf8.bytes), utf8.length}, event.text);
                }
            }
        }

        pendingEvents_.push_back(std::move(event));
        return pendingEvents_.back().requestID;
    }

private:
    std::vector<ClipboardEvent> pendingEvents_;
    std::vector<ClipboardEvent> events_;
    u64 nextRequestID_ = 1;
};

} // namespace

std::shared_ptr<ClipboardService> createClipboardServiceCocoa()
{
    return std::make_shared<ClipboardServiceCocoa>();
}

} // namespace pomdog::clipboard::detail::cocoa
