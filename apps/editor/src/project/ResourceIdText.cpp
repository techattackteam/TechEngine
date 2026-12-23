#include <project/ResourceIdText.hpp>

#include <charconv>
#include <cstdint>
#include <format>
#include <system_error>

namespace TechEngine {
    std::string formatResourceId(const ResourceId id) {
        return std::format("{:#018x}", id.value());
    }

    bool parseResourceId(const std::string_view text, ResourceId& out) {
        if (text.size() != 18 || !text.starts_with("0x")) {
            return false;
        }
        std::uint64_t value = 0;
        const char* const digitsEnd = text.data() + text.size();
        const std::from_chars_result parsed = std::from_chars(text.data() + 2, digitsEnd, value, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != digitsEnd) {
            return false;
        }
        out = ResourceId(value);
        return true;
    }
}
