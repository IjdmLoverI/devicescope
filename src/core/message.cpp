#include "core/message.h"

#include <string_view>

namespace ds {

std::string Message::english() const {
    std::string out;
    const std::string_view source = text;
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (source[i] == '%' && i + 1 < source.size() && source[i + 1] >= '1' &&
            source[i + 1] <= '9') {
            const auto index = static_cast<std::size_t>(source[i + 1] - '1');
            if (index < args.size()) {
                out += args[index];
                ++i;
                continue;
            }
        }
        out += source[i];
    }
    return out;
}

} // namespace ds
