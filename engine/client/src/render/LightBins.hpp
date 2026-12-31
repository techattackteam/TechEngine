#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace TechEngine {
    struct GpuLight;
    struct PacketCamera;

    class LightBins {
    public:
        // Also in engine/assets/client/shaders/lighting/LightMasks.glsl, with the layout of the masks.
        static constexpr std::uint32_t BIN_COUNT = 256;
        static constexpr float MIN_VIEW_DEPTH = 1e-6f;

    private:
        std::vector<std::uint32_t> m_masks;
        float m_scale = 0.0f;
        float m_offset = 0.0f;

    public:
        void build(std::span<const GpuLight> lights, const PacketCamera& camera);

        // Bin by bin, getWordCount words each. Bit i % 32 of word i / 32 is light i.
        const std::vector<std::uint32_t>& getMasks() const;

        float getScale() const;

        float getOffset() const;

        // The view depth is 1 / gl_FragCoord.w in the forward shader, which finds its bin the same way. It is in metres only when
        // the camera's entity is not scaled.
        std::uint32_t findBin(float viewDepth) const;

        static std::uint32_t getWordCount(std::size_t lightCount);
    };
}
