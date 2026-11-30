// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#import <Foundation/NSGeometry.h>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

@class NSEvent;
@class NSView;

namespace pomdog {
class F32Rect2D;
class Point2D;
} // namespace pomdog

namespace pomdog::detail::cocoa {

/// Returns the mouse position in logical points from the top-left of the view.
[[nodiscard]] Point2D
toClientPoint(NSView* view, NSEvent* event) noexcept;

/// Converts a logical area from the top-left of the view to AppKit screen points.
[[nodiscard]] NSRect
toScreenRect(NSView* view, const F32Rect2D& rect) noexcept;

} // namespace pomdog::detail::cocoa
