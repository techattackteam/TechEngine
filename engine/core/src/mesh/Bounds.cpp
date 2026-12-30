#include <TechEngine/core/mesh/Bounds.hpp>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <cmath>

namespace TechEngine {
    void Bounds::extend(const Vec3& point) {
        min = glm::min(min, point);
        max = glm::max(max, point);
    }

    void Bounds::extend(const Bounds& other) {
        min = glm::min(min, other.min);
        max = glm::max(max, other.max);
    }

    bool Bounds::isEmpty() const {
        return min.x > max.x || min.y > max.y || min.z > max.z;
    }

    bool Bounds::isFinite() const {
        for (int axis = 0; axis < 3; axis++) {
            if (!std::isfinite(min[axis]) || !std::isfinite(max[axis])) {
                return false;
            }
        }
        return true;
    }

    Vec3 Bounds::getCenter() const {
        return min * 0.5f + max * 0.5f;
    }

    float Bounds::getRadius() const {
        return glm::length(max * 0.5f - min * 0.5f);
    }

    Bounds Bounds::transformedBy(const Mat4& world) const {
        if (isEmpty()) {
            return {};
        }
        const Vec3 center = Vec3(world * Vec4(getCenter(), 1.0f));
        const Vec3 halfSize = max * 0.5f - min * 0.5f;
        const Vec3 worldHalfSize = glm::abs(Vec3(world[0])) * halfSize.x + glm::abs(Vec3(world[1])) * halfSize.y + glm::abs(Vec3(world[2])) * halfSize.z;
        Bounds result;
        result.min = center - worldHalfSize;
        result.max = center + worldHalfSize;
        return result;
    }
}
