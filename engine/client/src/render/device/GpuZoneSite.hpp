#pragma once

#if defined(TE_PROFILE_ENABLED)

#include <tracy/Tracy.hpp>

#include <cstdint>

namespace TechEngine {
    using GpuZoneSite = ::tracy::SourceLocationData;
}

// Declares a static record at the call site, so the GPU zone's name is a literal the device never copies. A pass
// description carries its address; the null device ignores it.
#define TE_PROFILER_GPU_SITE(variable, name) static constexpr ::TechEngine::GpuZoneSite variable{name, TracyFunction, TracyFile, static_cast<std::uint32_t>(TracyLine), 0}

#else

namespace TechEngine {
    struct GpuZoneSite {};
}

#define TE_PROFILER_GPU_SITE(variable, name)              \
    static constexpr ::TechEngine::GpuZoneSite variable { \
    }

#endif
