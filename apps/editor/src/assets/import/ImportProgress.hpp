#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace TechEngine {
    inline constexpr std::size_t MODEL_READ_STEP = 0;
    inline constexpr std::size_t MODEL_BAKE_STEP = 1;
    inline constexpr std::size_t MODEL_ENCODE_STEP = 2;
    inline constexpr std::size_t MODEL_WRITE_STEP = 3;
    inline constexpr std::size_t MODEL_STEP_COUNT = 4;

    inline constexpr std::size_t SKY_DECODE_STEP = 0;
    inline constexpr std::size_t SKY_ENCODE_STEP = 1;
    inline constexpr std::size_t SKY_STEP_COUNT = 2;

    class ImportProgress {
    private:
        std::function<bool(std::string line, float fraction)> m_report;
        std::vector<std::size_t> m_itemCounts;

    public:
        // Reports nothing.
        ImportProgress() = default;

        // Each step is an equal share of the bar. report returns whether the task goes on.
        ImportProgress(std::size_t stepCount, std::function<bool(std::string line, float fraction)> report);

        void setItemCount(std::size_t step, std::size_t count);

        // "<verb> <name> (<index + 1> of <count>)", with the bar where the item starts. Returns whether the task goes on; a
        // progress that reports nothing always goes on.
        bool reportItem(std::size_t step, std::string_view verb, std::string_view name, std::size_t index) const;

        // "<verb> <name>", with the bar at stepFraction of the step, clamped to [0, 1]. Returns as reportItem() does.
        bool reportStep(std::size_t step, std::string_view verb, std::string_view name, float stepFraction) const;
    };
}
