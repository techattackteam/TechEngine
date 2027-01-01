#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>

#include <render/LightBins.hpp>
#include <render/LightList.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace TechEngine {
    void LightBins::build(const std::span<const GpuLight> lights, const PacketCamera& camera) {
        m_masks.assign(static_cast<std::size_t>(BIN_COUNT) * getWordCount(lights.size()), 0);
        const ClipPlanes clipPlanes = camera.settings.getClipPlanes();
        m_scale = static_cast<float>(BIN_COUNT) / glm::log2(clipPlanes.farPlane / clipPlanes.nearPlane);
        m_offset = -glm::log2(clipPlanes.nearPlane) * m_scale;

        const Mat4 view = glm::inverse(camera.world);
        const std::uint32_t wordCount = getWordCount(lights.size());
        for (std::size_t i = 0; i < lights.size(); i++) {
            const GpuLight& light = lights[i];
            const float depth = -(view * Vec4(light.boundsCenter, 1.0f)).z;
            const float reach = light.boundsRadius * glm::length(Vec3(view[0][2], view[1][2], view[2][2]));
            const float nearest = depth - reach;
            const float farthest = depth + reach;

            if (farthest < clipPlanes.nearPlane || nearest > clipPlanes.farPlane) {
                continue;
            }

            const std::uint32_t nearestBin = findBin(nearest * 0.99999f);
            const std::uint32_t farthestBin = findBin(farthest * 1.00001f);
            for (std::uint32_t bin = nearestBin; bin <= farthestBin; bin++) {
                const std::uint32_t wordIndex = bin * wordCount + static_cast<std::uint32_t>(i / 32);
                const std::uint32_t bitIndex = static_cast<std::uint32_t>(i % 32);
                m_masks[wordIndex] |= (1u << bitIndex);
            }
        }
    }

    const std::vector<std::uint32_t>& LightBins::getMasks() const {
        return m_masks;
    }

    float LightBins::getScale() const {
        return m_scale;
    }

    float LightBins::getOffset() const {
        return m_offset;
    }

    std::uint32_t LightBins::findBin(const float viewDepth) const {
        const float bin = glm::log2(std::max(viewDepth, MIN_VIEW_DEPTH)) * m_scale + m_offset;
        return static_cast<std::uint32_t>(glm::clamp(bin, 0.0f, static_cast<float>(BIN_COUNT - 1)));
    }

    std::uint32_t LightBins::getWordCount(const std::size_t lightCount) {
        return static_cast<std::uint32_t>((lightCount + 31) / 32);
    }
}
