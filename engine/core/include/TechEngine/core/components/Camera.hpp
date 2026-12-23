#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace TechEngine {
    class Scene;

    // Metres along the view direction.
    struct ClipPlanes {
        float nearPlane = 0.0f;
        float farPlane = 0.0f;
    };

    struct Camera {
        static constexpr std::string_view tag = "TechEngine::Camera";
        static constexpr float MIN_NEAR_PLANE = 0.01f;
        static constexpr float MAX_NEAR_PLANE = 1000.0f;
        static constexpr float MIN_FAR_PLANE = 0.02f;
        // A ratio, because a fixed distance rounds away once the near plane is large.
        static constexpr float MIN_FAR_TO_NEAR_RATIO = 1.01f;

        // Degrees, not radians.
        float verticalFieldOfView = 60.0f;
        // A scene file or code can put the far plane at or before the near one; only an edit in the inspector cannot.
        // Project and draw with getClipPlanes(), never with these.
        float nearPlane = 0.1f;
        float farPlane = 1000.0f;
        // EV100: the frame is scaled by 1 / (1.2 * 2^exposure), so 0 leaves it close to unscaled.
        float exposure = 0.0f;
        bool main = true;
        // Not saved and not shown. Whatever jumps the camera instead of moving it adds one, and render snaps to the
        // camera instead of blending whenever two packets disagree on the count, so a cut survives a dropped packet.
        std::uint32_t cutCount = 0;

        template<typename Archive>
        friend void visit(Archive& archive, Camera& value) {
            // A range applies only while its min is under its max, so both limits stop short of closing the other field's range.
            const float highestNear = std::clamp(value.farPlane / MIN_FAR_TO_NEAR_RATIO, MIN_FAR_PLANE / MIN_FAR_TO_NEAR_RATIO, MAX_NEAR_PLANE);
            const float lowestFar = std::clamp(value.nearPlane * MIN_FAR_TO_NEAR_RATIO, MIN_FAR_PLANE, MAX_NEAR_PLANE * MIN_FAR_TO_NEAR_RATIO);
            archive.field("verticalFieldOfView", value.verticalFieldOfView, {.tooltip = "Vertical, in degrees.", .min = 1.0f, .max = 179.0f, .speed = 0.5f});
            archive.field("nearPlane", value.nearPlane, {.tooltip = "Metres. Nothing closer than this is drawn. It stops just before the far plane.", .min = MIN_NEAR_PLANE, .max = highestNear, .speed = 0.01f});
            archive.field("farPlane", value.farPlane, {.tooltip = "Metres. Nothing beyond this is drawn. It stops 1% beyond the near plane.", .min = lowestFar, .max = 100000.0f, .speed = 10.0f});
            archive.field("exposure", value.exposure, {.tooltip = "EV100. A higher value darkens the image; about 15 suits direct sunlight.", .min = -10.0f, .max = 20.0f, .speed = 0.1f});
            archive.field("main", value.main, {.tooltip = "The camera the game view and the runtime look through. Turning it on turns it off on every other camera."});
        }

        ClipPlanes getClipPlanes() const;

        Mat4 getProjection(float aspect) const;

        // Warns only while warnedNone is false, and clears it when a main camera is found, so the
        // caller keeps one flag per view and a scene that loses its camera again warns again.
        static bool findMainCamera(const Scene& scene, Entity& camera, bool& warnedNone);
    };

}
