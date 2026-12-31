#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>

#include <render/FrameView.hpp>
#include <render/LightList.hpp>

#include <cstddef>

namespace TechEngine {
    // A spot light whose -Z axis is scaled to nothing has no direction, and normalizing it would give NaN.
    static constexpr float MIN_AXIS_LENGTH_SQUARED = 1e-12f;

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
            gpuLight.position = Vec3(world[3]);
            gpuLight.inverseRangeSquared = 1.0f / (light.range * light.range);
            gpuLight.intensity = getPointIntensity(light.luminousPower) * light.color;
            gpuLight.boundsCenter = gpuLight.position;
            gpuLight.boundsRadius = light.range;
            m_lights.push_back(gpuLight);
        }
        for (std::size_t i = 0; i < packet->spotLights.size(); i++) {
            const SpotLight& light = packet->spotLights[i].light;
            const Mat4& world = frame.spotLightWorlds[i];
            const Vec3 axis = Vec3(world[2]);
            if (light.range <= 0.0f || glm::dot(axis, axis) < MIN_AXIS_LENGTH_SQUARED) {
                continue;
            }

            GpuLight gpuLight{};
            gpuLight.position = Vec3(world[3]);
            gpuLight.inverseRangeSquared = 1.0f / (light.range * light.range);
            gpuLight.direction = -glm::normalize(axis);
            const SpotCone cone = light.getCone();
            gpuLight.intensity = getSpotIntensity(light.luminousPower, cone) * light.color;
            gpuLight.coneScale = getConeScale(cone);
            gpuLight.coneOffset = getConeOffset(cone, gpuLight.coneScale);
            const LightBounds bounds = getSpotBounds(gpuLight.position, gpuLight.direction, light.range, cone);
            gpuLight.boundsCenter = bounds.center;
            gpuLight.boundsRadius = bounds.radius;
            m_lights.push_back(gpuLight);
        }
    }

    const std::vector<GpuLight>& LightList::getLights() const {
        return m_lights;
    }

    float LightList::getPointIntensity(const float luminousPower) {
        return luminousPower / (4.0f * glm::pi<float>());
    }

    float LightList::getSpotIntensity(const float luminousPower, const SpotCone& cone) {
        return luminousPower / (2.0f * glm::pi<float>() * (1.0f - glm::cos(glm::radians(cone.outerAngle))));
    }

    float LightList::getConeScale(const SpotCone& cone) {
        return 1.0f / (glm::cos(glm::radians(cone.innerAngle)) - glm::cos(glm::radians(cone.outerAngle)));
    }

    float LightList::getConeOffset(const SpotCone& cone, const float coneScale) {
        return -glm::cos(glm::radians(cone.outerAngle)) * coneScale;
    }

    LightBounds LightList::getSpotBounds(const Vec3& position, const Vec3& direction, const float range, const SpotCone& cone) {
        const float outerAngle = glm::radians(cone.outerAngle);
        float centerDistance = 0.0f;
        float radius = 0.0f;
        if (cone.outerAngle < 45.0f) {
            radius = range / (2.0f * glm::cos(outerAngle));
            centerDistance = radius;
        } else {
            radius = range * glm::sin(outerAngle);
            centerDistance = range * glm::cos(outerAngle);
        }
        return LightBounds{position + direction * centerDistance, radius};
    }
}
