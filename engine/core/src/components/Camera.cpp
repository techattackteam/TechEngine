#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <glm/gtc/matrix_transform.hpp>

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
}
