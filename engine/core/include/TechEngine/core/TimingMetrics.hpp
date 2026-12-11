#pragma once

#include <TechEngine/base/time/Clock.hpp>

#include <cstdint>

namespace TechEngine {
    struct SimulationTiming {
        std::uint64_t tick = 0;
        std::uint64_t timeline = 0;
        double ticksPerSecond = 0.0;
        double tickWorkDuration = 0.0;
        Clock::TimePoint sampledAt{};
    };

    // The draw counts are what one view draws. Every view that draws the scene draws the same list.
    struct RenderStats {
        std::uint32_t views = 0;
        std::uint32_t drawCommands = 0;
        std::uint32_t instances = 0;
        std::uint64_t triangles = 0;
        std::uint32_t lights = 0;
    };

    struct RenderTiming {
        std::uint64_t frame = 0;
        double framesPerSecond = 0.0;
        double frameInterval = 0.0;
        double renderWorkDuration = 0.0;
        Clock::TimePoint sampledAt{};
        RenderStats stats;
    };

    struct TimingMetrics {
        SimulationTiming simulation;
        bool renderingActive = false;
        RenderTiming render;
    };
}
