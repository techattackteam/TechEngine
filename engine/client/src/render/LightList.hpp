#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <vector>

namespace TechEngine {
    struct FrameView;
    struct SpotCone;

    struct GpuLight {
        // 1. block --- 16 bytes ---
        Vec3 position = Vec3(0.0f);
        float inverseRangeSquared = 0.0f;
        // 2. block --- 16 bytes ---
        Vec3 intensity = Vec3(0.0f);
        // A point light keeps a scale of 0 and an offset of 1, so its cone term is 1 and the loop needs no branch.
        float coneScale = 0.0f;
        // 3. block --- 16 bytes ---
        Vec3 direction = Vec3(0.0f, 0.0f, -1.0f);
        float coneOffset = 1.0f;
    };

    static_assert(sizeof(GpuLight) == 48, "a light is three vec4s in the shader's std430 buffer");

    class LightList {
    private:
        std::vector<GpuLight> m_lights;

    public:
        // Point lights first, then spot lights. A light whose range is 0 reaches nothing and is left out, and so is a spot
        // light whose entity is scaled to 0 along Z.
        void build(const FrameView& frame);

        const std::vector<GpuLight>& getLights() const;

        static float getPointIntensity(float luminousPower);

        // A cone with no width divides by zero here, so it must come from SpotLight::getCone().
        static float getSpotIntensity(float luminousPower, const SpotCone& cone);

        static float getConeScale(const SpotCone& cone);

        static float getConeOffset(const SpotCone& cone, float coneScale);
    };
}
