#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <cstddef>
#include <string_view>
#include <vector>

namespace TechEngine {
    class Scene;

    struct Camera {
        static constexpr std::string_view tag = "TechEngine::Camera";

        // Degrees, not radians.
        float verticalFieldOfView = 60.0f;
        float nearPlane = 0.1f;
        float farPlane = 1000.0f;
        // EV100: the frame is scaled by 1 / (1.2 * 2^exposure), so 0 leaves it close to unscaled.
        float exposure = 0.0f;
        bool main = true;

        template<typename Archive>
        friend void visit(Archive& archive, Camera& value) {
            archive.field("verticalFieldOfView", value.verticalFieldOfView, {.tooltip = "Vertical, in degrees.", .min = 1.0f, .max = 179.0f, .speed = 0.5f});
            // A projection needs a near plane above zero and a far plane beyond it. The labels keep the first; nothing
            // keeps the second yet.
            archive.field("nearPlane", value.nearPlane, {.tooltip = "Metres. Nothing closer than this is drawn.", .min = 0.01f, .max = 1000.0f, .speed = 0.01f});
            archive.field("farPlane", value.farPlane, {.tooltip = "Metres. Nothing beyond this is drawn. Keep it beyond the near plane.", .min = 0.01f, .max = 100000.0f, .speed = 10.0f});
            archive.field("exposure", value.exposure, {.tooltip = "EV100. A higher value darkens the image; about 15 suits direct sunlight.", .min = -10.0f, .max = 20.0f, .speed = 0.1f});
            archive.field("main", value.main, {.tooltip = "The camera the game view and the runtime look through. Turning it on turns it off on every other camera."});
        }

        Mat4 getProjection(float aspect) const;

        // Warns only while warnedNone is false, and clears it when a main camera is found, so the
        // caller keeps one flag per view and a scene that loses its camera again warns again.
        static bool findMainCamera(const Scene& scene, Entity& camera, bool& warnedNone);

        // False, changing nothing, when camera has no Camera. Fills cleared with every other entity
        // whose main it turned off, so an editor can record each one in the same edit.
        static bool setMainCamera(Scene& scene, Entity camera, std::vector<Entity>& cleared);

        static std::size_t countMainCameras(const Scene& scene);

    private:
        static bool findMainCameraBelow(const Scene& scene, Entity entity, Entity& camera);
    };

}
