#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace TechEngine {
    static constexpr float MIN_FIELD_OF_VIEW = 1.0f;
    static constexpr float MAX_FIELD_OF_VIEW = 179.0f;
    static constexpr float MIN_EXPOSURE = -10.0f;
    static constexpr float MAX_EXPOSURE = 20.0f;
    static constexpr float POSITION_EPSILON = 1e-5f;
    static constexpr float DIRECTION_EPSILON = 1e-4f;
    static const Vec3 WORLD_UP = Vec3(0.0f, 1.0f, 0.0f);
    static const Vec3 CAMERA_FORWARD = Vec3(0.0f, 0.0f, -1.0f);

    bool CameraPathEvaluator::build(const Scene& scene, const Entity path) {
        m_keys.clear();
        if (!scene.isRegistered(componentTypeId<CameraPath>()) || !scene.contains(path) || !scene.hasComponent<CameraPath>(path)) {
            return false;
        }
        const CameraPath& settings = scene.getComponent<CameraPath>(path);
        m_loop = settings.loop;
        m_keepHorizonLevel = settings.keepHorizonLevel;
        if (!scene.isRegistered(componentTypeId<CameraPathKey>())) {
            return true;
        }

        for (const Entity child: scene.getChildren(path)) {
            if (!scene.hasComponent<CameraPathKey>(child)) {
                continue;
            }
            const CameraPathKey& source = scene.getComponent<CameraPathKey>(child);
            const TransformValues& world = scene.getComponent<Transform>(child).getWorld();
            Key key;
            key.entity = child;
            key.time = source.time > 0.0f ? source.time : 0.0f;
            key.interpolation = source.interpolation;
            key.speedUp = source.speedUp;
            key.slowDown = source.slowDown;
            fitRamps(key);
            key.position = world.position;
            key.rotation = world.rotation;
            key.verticalFieldOfView = std::clamp(source.verticalFieldOfView, MIN_FIELD_OF_VIEW, MAX_FIELD_OF_VIEW);
            key.exposure = std::clamp(source.exposure, MIN_EXPOSURE, MAX_EXPOSURE);
            if (source.lookAtTarget.valid() && scene.contains(source.lookAtTarget)) {
                key.target = source.lookAtTarget;
                key.targetPosition = scene.getComponent<Transform>(source.lookAtTarget).getWorld().position;
            }
            m_keys.push_back(key);
        }

        std::ranges::stable_sort(m_keys, {}, &Key::time);
        for (std::size_t segment = 0; segment + 1 < m_keys.size(); segment++) {
            buildArcLengths(segment);
        }
        return true;
    }

    std::size_t CameraPathEvaluator::getKeyCount() const {
        return m_keys.size();
    }

    std::span<const CameraPathEvaluator::Key> CameraPathEvaluator::getKeys() const {
        return m_keys;
    }

    float CameraPathEvaluator::getStartTime() const {
        return m_keys.empty() ? 0.0f : m_keys.front().time;
    }

    float CameraPathEvaluator::getEndTime() const {
        return m_keys.empty() ? 0.0f : m_keys.back().time;
    }

    bool CameraPathEvaluator::evaluate(const float time, CameraPathSample& out) const {
        if (m_keys.empty()) {
            return false;
        }

        const float pathTime = toPathTime(time);
        const auto next = std::ranges::upper_bound(m_keys, pathTime, {}, &Key::time);
        const std::size_t segment = next == m_keys.begin() ? 0 : static_cast<std::size_t>(next - m_keys.begin()) - 1;
        const Key& from = m_keys[segment];
        if (segment + 1 >= m_keys.size() || from.interpolation == CameraPathInterpolation::Step) {
            out.position = from.position;
            out.rotation = getKeyRotation(from);
            out.verticalFieldOfView = from.verticalFieldOfView;
            out.exposure = from.exposure;
            return true;
        }

        const Key& to = m_keys[segment + 1];
        const float alpha = ease(from.speedUp, from.slowDown, std::clamp((pathTime - from.time) / (to.time - from.time), 0.0f, 1.0f));
        out.position = evaluatePosition(segment, alpha);
        out.rotation = evaluateRotation(segment, alpha, out.position);
        out.verticalFieldOfView = evaluateScalar(segment, alpha, &Key::verticalFieldOfView);
        out.exposure = evaluateScalar(segment, alpha, &Key::exposure);
        return true;
    }

    bool CameraPathEvaluator::crossesCut(const float fromTime, const float toTime) const {
        if (m_keys.size() < 2) {
            return false;
        }

        const float start = m_keys.front().time;
        const float duration = m_keys.back().time - start;
        if (m_loop && duration > 0.0f) {
            const float fromCycle = std::floor((fromTime - start) / duration);
            const float toCycle = std::floor((toTime - start) / duration);
            if (fromCycle != toCycle) {
                return true;
            }
        }

        const float fromOnPath = toPathTime(fromTime);
        const float toOnPath = toPathTime(toTime);
        const float lower = std::min(fromOnPath, toOnPath);
        const float upper = std::max(fromOnPath, toOnPath);
        for (std::size_t key = 0; key + 1 < m_keys.size(); key++) {
            const float cutTime = m_keys[key + 1].time;
            if (breaksAfter(key) && lower < cutTime && cutTime <= upper) {
                return true;
            }
        }
        return false;
    }

    bool CameraPathEvaluator::isLooping() const {
        return m_loop;
    }

    float CameraPathEvaluator::toPathTime(const float time) const {
        const float start = m_keys.front().time;
        const float end = m_keys.back().time;
        const float duration = end - start;
        if (m_loop && duration > 0.0f) {
            float offset = std::fmod(time - start, duration);
            if (offset < 0.0f) {
                offset += duration;
            }
            return start + offset;
        }
        return std::clamp(time, start, end);
    }

    float CameraPathEvaluator::getTopSpeed(const float speedUp, const float slowDown) {
        return 2.0f / (2.0f - speedUp - slowDown);
    }

    bool CameraPathEvaluator::breaksAfter(const std::size_t key) const {
        return m_keys[key].interpolation == CameraPathInterpolation::Step || m_keys[key + 1].time <= m_keys[key].time;
    }

    bool CameraPathEvaluator::hasNeighborBefore(const std::size_t segment) const {
        return segment > 0 && !breaksAfter(segment - 1);
    }

    bool CameraPathEvaluator::hasNeighborAfter(const std::size_t segment) const {
        return segment + 2 < m_keys.size() && !breaksAfter(segment + 1);
    }

    bool CameraPathEvaluator::getCurvePoints(const std::size_t segment, std::array<Vec3, 4>& points) const {
        const Vec3& start = m_keys[segment].position;
        const Vec3& end = m_keys[segment + 1].position;
        points[0] = hasNeighborBefore(segment) ? m_keys[segment - 1].position : 2.0f * start - end;
        points[1] = start;
        points[2] = end;
        points[3] = hasNeighborAfter(segment) ? m_keys[segment + 2].position : 2.0f * end - start;
        for (std::size_t i = 0; i + 1 < points.size(); i++) {
            if (glm::distance(points[i], points[i + 1]) <= POSITION_EPSILON) {
                return false;
            }
        }
        return true;
    }

    void CameraPathEvaluator::buildArcLengths(const std::size_t segment) {
        std::array<float, ARC_LENGTH_SAMPLE_COUNT + 1>& lengths = m_keys[segment].arcLengths;
        lengths.fill(0.0f);
        std::array<Vec3, 4> points{};
        if (m_keys[segment].interpolation != CameraPathInterpolation::Smooth || !getCurvePoints(segment, points)) {
            return;
        }

        Vec3 previous = points[1];
        for (std::size_t sample = 1; sample <= ARC_LENGTH_SAMPLE_COUNT; sample++) {
            const Vec3 current = evaluateCentripetal(points, static_cast<float>(sample) / static_cast<float>(ARC_LENGTH_SAMPLE_COUNT));
            lengths[sample] = lengths[sample - 1] + glm::distance(previous, current);
            previous = current;
        }
    }

    float CameraPathEvaluator::toCurveParameter(const std::size_t segment, const float alpha) const {
        const std::array<float, ARC_LENGTH_SAMPLE_COUNT + 1>& lengths = m_keys[segment].arcLengths;
        const float total = lengths.back();
        if (!(total > POSITION_EPSILON)) {
            return alpha;
        }

        const float distance = alpha * total;
        const auto upper = std::lower_bound(lengths.begin() + 1, lengths.end(), distance);
        if (upper == lengths.end()) {
            return 1.0f;
        }
        const std::size_t sample = static_cast<std::size_t>(upper - lengths.begin());
        const float before = lengths[sample - 1];
        const float span = *upper - before;
        const float within = span > 0.0f ? (distance - before) / span : 0.0f;
        return (static_cast<float>(sample - 1) + within) / static_cast<float>(ARC_LENGTH_SAMPLE_COUNT);
    }

    Vec3 CameraPathEvaluator::evaluatePosition(const std::size_t segment, const float alpha) const {
        if (m_keys[segment].interpolation == CameraPathInterpolation::Smooth) {
            std::array<Vec3, 4> points{};
            if (getCurvePoints(segment, points)) {
                return evaluateCentripetal(points, toCurveParameter(segment, alpha));
            }
        }
        return glm::mix(m_keys[segment].position, m_keys[segment + 1].position, alpha);
    }

    float CameraPathEvaluator::evaluateScalar(const std::size_t segment, const float alpha, float Key::* value) const {
        const float start = m_keys[segment].*value;
        const float end = m_keys[segment + 1].*value;
        if (m_keys[segment].interpolation != CameraPathInterpolation::Smooth) {
            return std::lerp(start, end, alpha);
        }

        const float before = hasNeighborBefore(segment) ? m_keys[segment - 1].*value : 2.0f * start - end;
        const float after = hasNeighborAfter(segment) ? m_keys[segment + 2].*value : 2.0f * end - start;
        const float squared = alpha * alpha;
        const float cubed = squared * alpha;
        const float curve = 0.5f * (2.0f * start + (end - before) * alpha + (2.0f * before - 5.0f * start + 4.0f * end - after) * squared + (3.0f * start - before - 3.0f * end + after) * cubed);
        return std::clamp(curve, std::min(start, end), std::max(start, end));
    }

    Quat CameraPathEvaluator::evaluateRotation(const std::size_t segment, const float alpha, const Vec3& position) const {
        const Key& from = m_keys[segment];
        const Key& to = m_keys[segment + 1];
        if (from.target.valid() && from.target == to.target) {
            Quat aimed;
            if (lookAt(position, from.targetPosition, aimed)) {
                return aimed;
            }
        }

        const Quat start = getKeyRotation(from);
        Quat end = getKeyRotation(to);
        if (glm::dot(start, end) < 0.0f) {
            end = -end;
        }
        const Quat blended = glm::normalize(glm::slerp(start, end, alpha));
        return m_keepHorizonLevel ? levelHorizon(blended) : blended;
    }

    Quat CameraPathEvaluator::getKeyRotation(const Key& key) const {
        Quat aimed;
        if (key.target.valid() && lookAt(key.position, key.targetPosition, aimed)) {
            return aimed;
        }
        return m_keepHorizonLevel ? levelHorizon(key.rotation) : key.rotation;
    }

    void CameraPathEvaluator::fitRamps(Key& key) {
        // Written so that a NaN becomes 0.
        key.speedUp = key.speedUp > 0.0f ? std::min(key.speedUp, 1.0f) : 0.0f;
        key.slowDown = key.slowDown > 0.0f ? std::min(key.slowDown, 1.0f) : 0.0f;
        const float total = key.speedUp + key.slowDown;
        if (total > 1.0f) {
            key.speedUp /= total;
            key.slowDown = 1.0f - key.speedUp;
        }
    }

    float CameraPathEvaluator::ease(const float speedUp, const float slowDown, const float alpha) {
        const float topSpeed = getTopSpeed(speedUp, slowDown);
        if (alpha < speedUp) {
            return topSpeed * alpha * alpha / (2.0f * speedUp);
        }
        const float left = 1.0f - alpha;
        if (left < slowDown) {
            return 1.0f - topSpeed * left * left / (2.0f * slowDown);
        }
        return topSpeed * (alpha - 0.5f * speedUp);
    }

    Quat CameraPathEvaluator::levelHorizon(const Quat& rotation) {
        const Vec3 forward = rotation * CAMERA_FORWARD;
        if (glm::length(glm::cross(forward, WORLD_UP)) < DIRECTION_EPSILON) {
            return rotation;
        }
        return glm::quatLookAt(glm::normalize(forward), WORLD_UP);
    }

    bool CameraPathEvaluator::lookAt(const Vec3& from, const Vec3& target, Quat& out) {
        const Vec3 direction = target - from;
        const float distance = glm::length(direction);
        if (distance <= POSITION_EPSILON) {
            return false;
        }
        const Vec3 forward = direction / distance;
        if (glm::length(glm::cross(forward, WORLD_UP)) < DIRECTION_EPSILON) {
            return false;
        }
        out = glm::quatLookAt(forward, WORLD_UP);
        return true;
    }

    Vec3 CameraPathEvaluator::evaluateCentripetal(const std::array<Vec3, 4>& points, const float parameter) {
        const float t0 = 0.0f;
        const float t1 = t0 + std::sqrt(glm::distance(points[0], points[1]));
        const float t2 = t1 + std::sqrt(glm::distance(points[1], points[2]));
        const float t3 = t2 + std::sqrt(glm::distance(points[2], points[3]));
        const float t = std::lerp(t1, t2, parameter);

        const Vec3 a1 = ((t1 - t) * points[0] + (t - t0) * points[1]) / (t1 - t0);
        const Vec3 a2 = ((t2 - t) * points[1] + (t - t1) * points[2]) / (t2 - t1);
        const Vec3 a3 = ((t3 - t) * points[2] + (t - t2) * points[3]) / (t3 - t2);
        const Vec3 b1 = ((t2 - t) * a1 + (t - t0) * a2) / (t2 - t0);
        const Vec3 b2 = ((t3 - t) * a2 + (t - t1) * a3) / (t3 - t1);
        return ((t2 - t) * b1 + (t - t1) * b2) / (t2 - t1);
    }
}
