#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include "TechEngine/core/cinematics/CameraPathEvaluator.hpp"
#include "TechEngine/core/components/Name.hpp"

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
        for (std::size_t i = 0; i < keys.size(); i++) {
            const CameraPathEvaluator::Key& key = keys[i];
            scene.reorderChild(key.entity, i);
            scene.getComponent<Name>(key.entity).value = "Key #" + std::to_string(i + 1);
        }
    }
}
