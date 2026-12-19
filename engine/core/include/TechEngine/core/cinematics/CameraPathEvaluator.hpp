#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace TechEngine {
    class Scene;

    struct CameraPathSample {
        Vec3 position = Vec3(0.0f);
        Quat rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
        float verticalFieldOfView = 60.0f;
        float exposure = 0.0f;
    };

    class CameraPathEvaluator {
    public:
        static constexpr std::size_t ARC_LENGTH_SAMPLE_COUNT = 16;

        // Copies the keys' and targets' world transforms as they are now, so a path whose keys or targets move must be
        // built again. False, holding no keys, when path is not an entity with a CameraPath.
        bool build(const Scene& scene, Entity path);

        std::size_t getKeyCount() const;

        float getStartTime() const;

        float getEndTime() const;

        // False, leaving out unchanged, when the path has no keys.
        bool evaluate(float time, CameraPathSample& out) const;

        // True when the camera jumps somewhere between the two times instead of moving: a Step key's cut, two keys at
        // one time, or a loop starting again.
        bool crossesCut(float fromTime, float toTime) const;

        bool isLooping() const;

    private:
        struct Key {
            float time = 0.0f;
            CameraPathInterpolation interpolation = CameraPathInterpolation::Smooth;
            Vec3 position = Vec3(0.0f);
            Quat rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
            float verticalFieldOfView = 60.0f;
            float exposure = 0.0f;
            Entity target;
            Vec3 targetPosition = Vec3(0.0f);
            // Cumulative curve length at each of the segment's samples, for the segment from this key to the next.
            std::array<float, ARC_LENGTH_SAMPLE_COUNT + 1> arcLengths{};
        };

        std::vector<Key> m_keys;
        bool m_loop = false;
        bool m_keepHorizonLevel = true;

        float toPathTime(float time) const;

        bool breaksAfter(std::size_t key) const;

        bool hasNeighborBefore(std::size_t segment) const;

        bool hasNeighborAfter(std::size_t segment) const;

        bool getCurvePoints(std::size_t segment, std::array<Vec3, 4>& points) const;

        void buildArcLengths(std::size_t segment);

        float toCurveParameter(std::size_t segment, float alpha) const;

        Vec3 evaluatePosition(std::size_t segment, float alpha) const;

        float evaluateScalar(std::size_t segment, float alpha, float Key::* value) const;

        Quat evaluateRotation(std::size_t segment, float alpha, const Vec3& position) const;

        Quat getKeyRotation(const Key& key) const;

        static Quat levelHorizon(const Quat& rotation);

        static bool lookAt(const Vec3& from, const Vec3& target, Quat& out);

        static Vec3 evaluateCentripetal(const std::array<Vec3, 4>& points, float parameter);
    };
}
