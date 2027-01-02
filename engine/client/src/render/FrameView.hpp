#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/platform/input/InputBuffer.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace TechEngine {
    // Also in engine/assets/client/shaders/forward/InstanceWorlds.comp.glsl.
    inline constexpr std::uint32_t NO_PREVIOUS_INSTANCE = std::numeric_limits<std::uint32_t>::max();

    struct FrameView {
        // These three point into the history, so the next acquire can free them.
        const FramePacket* packet = nullptr;
        // Null when packet has nothing to blend from.
        const FramePacket* previousPacket = nullptr;
        // One per instance of packet: its index in previousPacket's instances, or NO_PREVIOUS_INSTANCE.
        std::span<const std::uint32_t> previousInstances;
        // 0 is previousPacket and 1 is packet.
        float blend = 1.0f;

        std::array<float, 4> clearColor{};
        InputState input;
        bool hasCamera = false;
        PacketCamera camera;
        // Each holds one world per entry of the packet's list of the same name, in the same order.
        std::vector<Mat4> directionalLightWorlds;
        std::vector<Mat4> pointLightWorlds;
        std::vector<Mat4> spotLightWorlds;
    };
}
