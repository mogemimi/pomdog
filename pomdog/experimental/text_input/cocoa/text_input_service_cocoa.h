// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <memory>
#include <tuple>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog {
class Error;
class GameHost;
} // namespace pomdog

namespace pomdog::textinput {
class TextInputService;
} // namespace pomdog::textinput

namespace pomdog::textinput::detail::cocoa {

[[nodiscard]] std::tuple<std::shared_ptr<TextInputService>, std::unique_ptr<Error>>
createTextInputServiceCocoa(const std::shared_ptr<GameHost>& gameHost);

} // namespace pomdog::textinput::detail::cocoa
