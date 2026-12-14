#include <render/FrameView.hpp>
#include <render/LightList.hpp>

namespace TechEngine {
    void LightList::build(const FrameView& frame) {
        m_lights.clear();
        if (frame.packet == nullptr) {
            return;
        }
        const FramePacket* packet = frame.packet;
        for (std::size_t i = 0; i < packet->pointLights.size(); i++) {
            const PointLight& light = packet->pointLights[i].light;
            const Mat4& world = frame.pointLightWorlds[i];
            if (light.range <= 0.0f) {
                continue;
            }

            GpuLight gpuLight{};
            gpuLight.position = glm::vec3(world[3]);
            gpuLight.inverseRangeSquared = 1.0f / (light.range * light.range);
            gpuLight.intensity = getPointIntensity(light.luminousPower) * light.color;
            m_lights.push_back(gpuLight);
        }
        for (std::size_t i = 0; i < packet->spotLights.size(); i++) {
            const SpotLight& light = packet->spotLights[i].light;
            const Mat4& world = frame.spotLightWorlds[i];
            if (light.range <= 0.0f) {
                continue;
            }

            GpuLight gpuLight{};
            gpuLight.position = glm::vec3(world[3]);
            gpuLight.inverseRangeSquared = 1.0f / (light.range * light.range);
            gpuLight.direction = -glm::normalize(glm::vec3(world[2]));
            gpuLight.intensity = getSpotIntensity(light.luminousPower, light.outerConeAngle) * light.color;
            gpuLight.coneScale = getConeScale(light.innerConeAngle, light.outerConeAngle);
            gpuLight.coneOffset = getConeOffset(light.outerConeAngle, gpuLight.coneScale);
            m_lights.push_back(gpuLight);
        }
    }

    const std::vector<GpuLight>& LightList::getLights() const {
        return m_lights;
    }

    float LightList::getPointIntensity(const float luminousPower) {
        return luminousPower / (4.0f * glm::pi<float>());
    }

    float LightList::getSpotIntensity(const float luminousPower, const float outerConeAngle) {
        const float outer = glm::radians(glm::max(outerConeAngle, MIN_SPOT_OUTER_ANGLE));
        return luminousPower / (2.0f * glm::pi<float>() * (1.0f - glm::cos(outer)));
    }

    float LightList::getConeScale(const float innerConeAngle, const float outerConeAngle) {
        return 1.0f / glm::max(glm::cos(glm::radians(innerConeAngle)) - glm::cos(glm::radians(outerConeAngle)), 0.001f);
    }

    float LightList::getConeOffset(const float outerConeAngle, const float coneScale) {
        return -glm::cos(glm::radians(outerConeAngle)) * coneScale;
    }
}
