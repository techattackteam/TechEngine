#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <vector>

namespace TechEngine {
    struct FrameView;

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

    // Angles are in degrees, as the light components hold them.
    class LightList {
    private:
        std::vector<GpuLight> m_lights;

    public:
        static constexpr float MIN_SPOT_OUTER_ANGLE = 0.5f;

        // Point lights first, then spot lights. A light whose range is 0 reaches nothing and is left out, and so is a spot
        // light whose entity is scaled to 0 along Z.
        void build(const FrameView& frame);

        const std::vector<GpuLight>& getLights() const;

        static float getPointIntensity(float luminousPower);

        // An outer angle under MIN_SPOT_OUTER_ANGLE counts as that angle.
        static float getSpotIntensity(float luminousPower, float outerConeAngle);

        static float getConeScale(float innerConeAngle, float outerConeAngle);

        static float getConeOffset(float outerConeAngle, float coneScale);
    };
}
