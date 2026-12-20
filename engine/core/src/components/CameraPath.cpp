#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace TechEngine {
    bool CameraPath::findCamera(const Scene& scene, const Entity path, Entity& camera, bool& warnedNone) {
        const Entity named = scene.getComponent<CameraPath>(path).camera;
        if (named.valid() && scene.contains(named) && scene.hasComponent<Camera>(named)) {
            camera = named;
            return true;
        }
        return Camera::findMainCamera(scene, camera, warnedNone);
    }

    void CameraPath::orderKeys(Scene& scene, const Entity path) {
        CameraPathEvaluator evaluator;
        if (!evaluator.build(scene, path)) {
            return;
        }
        const std::span<const CameraPathEvaluator::Key> keys = evaluator.getKeys();

        std::vector<Entity> order = scene.getChildren(path);
        std::size_t nextKey = 0;
        for (Entity& child: order) {
            if (scene.hasComponent<CameraPathKey>(child)) {
                child = keys[nextKey].entity;
                nextKey++;
            }
        }

        // Every child is placed, not only the keys: a key moved out from in front of a placed one would shift it.
        for (std::size_t position = 0; position < order.size(); position++) {
            const bool moved = scene.reorderChild(order[position], position);
            if (!moved) {
                TE_LOGGER_WARN("Camera path {0} could not move entity {1} to child {2}, so its keys are not in time order", path, order[position], position);
                return;
            }
        }

        for (std::size_t i = 0; i < keys.size(); i++) {
            scene.getComponent<Name>(keys[i].entity).value = "Key #" + std::to_string(i + 1);
        }
    }
}
