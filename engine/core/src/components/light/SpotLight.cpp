#include <TechEngine/core/components/light/SpotLight.hpp>

#include <algorithm>

namespace TechEngine {
    SpotCone SpotLight::getCone() const {
        const float outerAngle = std::clamp(outerConeAngle, MIN_OUTER_CONE_ANGLE, MAX_OUTER_CONE_ANGLE);
        const float innerAngle = std::clamp(innerConeAngle, 0.0f, outerAngle - MIN_CONE_FADE_ANGLE);
        return SpotCone{innerAngle, outerAngle};
    }
}
