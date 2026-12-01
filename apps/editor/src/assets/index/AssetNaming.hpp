#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>

namespace TechEngine {
    class AssetNaming {
    public:
        static bool isValidName(std::string_view name);

        static std::string_view stemOf(std::string_view path);

        static std::string_view folderOf(std::string_view path);

        static bool isAtOrUnder(std::string_view path, std::string_view root);

        static std::string join(std::string_view folder, std::string_view name);

        static std::string withSuffix(std::string_view name, std::uint32_t suffix);

        static std::error_code claimFirstFree(const std::function<std::string(std::uint32_t suffix)>& candidate, const std::function<std::error_code(const std::string& path)>& create, std::string& out);
    };
}
