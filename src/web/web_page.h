#pragma once

#include <string_view>

namespace ds {

/// Files of the page, put into the program at build time from src/web/page.
extern const std::string_view kPageHtml;
extern const std::string_view kPageCss;
extern const std::string_view kPageJs;

} // namespace ds
