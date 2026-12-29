#pragma once

#include <render/device/GpuZoneSite.hpp>

#include <cstdint>
#include <string_view>

namespace TechEngine {
    // The least that GL guarantees per axis, so both devices refuse the same counts whatever the driver allows.
    inline constexpr std::uint32_t MAX_DISPATCH_GROUPS = 65535;

    struct ComputePassDescription {
        std::string_view debugName{};
        const GpuZoneSite* gpuZone = nullptr;
    };
}
