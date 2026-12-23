#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>

#include <string>
#include <string_view>

namespace TechEngine {
    // The text the project's TOML files hold an id as: 0x and 16 hexadecimal digits.
    std::string formatResourceId(ResourceId id);

    // Leaves out unchanged when the text is not in that form.
    bool parseResourceId(std::string_view text, ResourceId& out);
}
