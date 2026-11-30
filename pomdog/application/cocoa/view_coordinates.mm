// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/application/cocoa/view_coordinates.h"
#include "pomdog/math/f32_rect2d.h"
#include "pomdog/math/point2d.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Cocoa/Cocoa.h>
#include <cmath>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::detail::cocoa {

Point2D
toClientPoint(NSView* view, NSEvent* event) noexcept
{
    const NSPoint point = [view convertPoint:event.locationInWindow fromView:nil];
    const NSRect bounds = view.bounds;
    CGFloat y = NSMaxY(bounds) - point.y;
    if (view.isFlipped) {
        y = point.y - NSMinY(bounds);
    }
    return Point2D{
        static_cast<i32>(std::floor(point.x - NSMinX(bounds))),
        static_cast<i32>(std::floor(y)),
    };
}

NSRect
toScreenRect(NSView* view, const F32Rect2D& rect) noexcept
{
    NSWindow* window = view.window;
    if (window == nil) {
        return NSZeroRect;
    }

    const NSRect bounds = view.bounds;
    const auto x = static_cast<CGFloat>(rect.x);
    const auto y = static_cast<CGFloat>(rect.y);
    const auto width = static_cast<CGFloat>(rect.width);
    const auto height = static_cast<CGFloat>(rect.height);
    NSRect viewRect = NSMakeRect(NSMinX(bounds) + x, NSMaxY(bounds) - y - height, width, height);
    if (view.isFlipped) {
        viewRect.origin.y = NSMinY(bounds) + y;
    }
    return [window convertRectToScreen:[view convertRect:viewRect toView:nil]];
}

} // namespace pomdog::detail::cocoa
