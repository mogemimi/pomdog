// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <memory>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::clipboard {
class ClipboardService;
} // namespace pomdog::clipboard

namespace pomdog::clipboard::detail::cocoa {

[[nodiscard]] std::shared_ptr<ClipboardService>
createClipboardServiceCocoa();

} // namespace pomdog::clipboard::detail::cocoa
