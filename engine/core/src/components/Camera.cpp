#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <cstddef>
#include <vector>

namespace TechEngine {
    Mat4 Camera::getProjection(const float aspect) const {
        return glm::perspective(glm::radians(verticalFieldOfView), aspect, nearPlane, farPlane);
    }

    bool Camera::findMainCamera(const Scene& scene, Entity& camera, bool& warnedNone) {
        const bool found = ComponentFlag::findFirst(scene, &Camera::main, camera);
        if (!found) {
            if (!warnedNone) {
                TE_LOGGER_WARN("No entity has a Camera with main set");
                warnedNone = true;
            }
            return false;
        }
        warnedNone = false;
        return true;
    }

    bool Camera::setMainCamera(Scene& scene, const Entity camera, std::vector<Entity>& cleared) {
        if (!scene.isRegistered(componentTypeId<Camera>()) || !scene.contains(camera) || !scene.hasComponent<Camera>(camera)) {
            return false;
        }

        auto query = scene.query<Write<Camera>, Read<>>();
        query.each([&](const Entity entity, Camera& candidate) {
            if (entity == camera) {
                candidate.main = true;
            } else if (candidate.main) {
                candidate.main = false;
                cleared.push_back(entity);
            }
        });
        return true;
    }

    std::size_t Camera::countMainCameras(const Scene& scene) {
        return ComponentFlag::count(scene, &Camera::main);
    }
}
