#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/scene/Scene.hpp>

namespace TechEngine {
    bool CameraPath::findCamera(const Scene& scene, const Entity path, Entity& camera, bool& warnedNone) {
        const Entity named = scene.getComponent<CameraPath>(path).camera;
        if (named.valid() && scene.contains(named) && scene.hasComponent<Camera>(named)) {
            camera = named;
            return true;
        }
        return Camera::findMainCamera(scene, camera, warnedNone);
    }
}
