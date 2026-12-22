#pragma once

#include <string>
#include <utility>
#include <vector>

/// Marks a text for the Qt translation tools without needing Qt in the core.
#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(context, text) text
#endif

namespace ds {

/// A text for people. The core keeps the English template and the arguments apart, so the
/// window can translate the template ("%1" marks the first argument) and logs stay in English.
struct Message {
    const char* text = "";
    std::vector<std::string> args;

    Message() = default;
    explicit Message(const char* templateText, std::vector<std::string> arguments = {})
        : text(templateText), args(std::move(arguments)) {}

    [[nodiscard]] bool empty() const { return *text == '\0'; }
    [[nodiscard]] std::string english() const;
};

} // namespace ds
