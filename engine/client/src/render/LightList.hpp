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
        // 4. block --- 16 bytes ---
        Vec3 boundsCenter = Vec3(0.0f);
        float boundsRadius = 0.0f;
    };

    static_assert(sizeof(GpuLight) == 64, "a light is four vec4s in the shader's std430 buffer");

    // In world space. The light is 0 everywhere outside it.
    struct LightBounds {
        Vec3 center = Vec3(0.0f);
        float radius = 0.0f;
    };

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

        // The tightest sphere around the cone and its rounded end. The direction must be a unit vector.
        static LightBounds getSpotBounds(const Vec3& position, const Vec3& direction, float range, const SpotCone& cone);
    };
}
