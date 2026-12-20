#pragma once

#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>

#include <string_view>

namespace TechEngine {
    class Scene;

    // Its keys are its direct children that carry a CameraPathKey, played in the order of their times.
    struct CameraPath {
        static constexpr std::string_view tag = "TechEngine::CameraPath";

        bool active = true;
        bool loop = false;
        bool keepHorizonLevel = true;
        Entity camera;

        template<typename Archive>
        friend void visit(Archive& archive, CameraPath& value) {
            archive.field("active", value.active, {.tooltip = "The path the runtime plays. Turning it on turns it off on every other path."});
            archive.field("loop", value.loop, {.tooltip = "Starts again from the first key after the last one, instead of stopping on it."});
            archive.field("keepHorizonLevel", value.keepHorizonLevel, {.tooltip = "Keeps the horizon level along the path. Turn it off for a banked shot that rolls the camera."});
            archive.field("camera", value.camera, {.tooltip = "The camera the path moves. When empty, the path moves the scene's main camera."});
        }

        // path must be a live entity with a CameraPath.
        static bool findCamera(const Scene& scene, Entity path, Entity& camera, bool& warnedNone);

        // Puts path's keys in time order among its children and names each one Key #n by its place. Changes nothing when
        // path is not a live entity with a CameraPath, so a key outside any path keeps its place and its name.
        static void orderKeys(Scene& scene, Entity path);
    };
}
