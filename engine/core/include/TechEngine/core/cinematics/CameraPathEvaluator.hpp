#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <array>
#include <cstddef>
#include <span>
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

        struct Key {
            Entity entity;
            float time = 0.0f;
            CameraPathInterpolation interpolation = CameraPathInterpolation::Smooth;
            // Within 0 and 1, and together never above 1, whatever the component holds.
            float speedUp = 0.0f;
            float slowDown = 0.0f;
            Vec3 position = Vec3(0.0f);
            Quat rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
            float verticalFieldOfView = 60.0f;
            float exposure = 0.0f;
            Entity target;
            Vec3 targetPosition = Vec3(0.0f);
            // Cumulative curve length at each of the segment's samples, for the segment from this key to the next.
            std::array<float, ARC_LENGTH_SAMPLE_COUNT + 1> arcLengths{};
        };

        bool build(const Scene& scene, Entity path);

        std::size_t getKeyCount() const;

        std::span<const Key> getKeys() const;

        Quat getKeyRotation(const Key& key) const;

        float getStartTime() const;

        float getEndTime() const;

        bool evaluate(float time, CameraPathSample& out) const;

        bool crossesCut(float fromTime, float toTime) const;

        bool breaksAfter(std::size_t key) const;

        bool isLooping() const;

        float toPathTime(float time) const;

        // As a multiple of the segment's average speed: 1 with no ramp, 2 when the ramps fill the segment.
        static float getTopSpeed(float speedUp, float slowDown);

    private:
        std::vector<Key> m_keys;
        bool m_loop = false;
        bool m_keepHorizonLevel = true;

        bool hasNeighborBefore(std::size_t segment) const;

        bool hasNeighborAfter(std::size_t segment) const;

        bool getCurvePoints(std::size_t segment, std::array<Vec3, 4>& points) const;

        void buildArcLengths(std::size_t segment);

        float toCurveParameter(std::size_t segment, float alpha) const;

        Vec3 evaluatePosition(std::size_t segment, float alpha) const;

        float evaluateScalar(std::size_t segment, float alpha, float Key::* value) const;

        Quat evaluateRotation(std::size_t segment, float alpha, const Vec3& position) const;

        static void fitRamps(Key& key);

        static float ease(float speedUp, float slowDown, float alpha);

        static Quat levelHorizon(const Quat& rotation);

        static bool lookAt(const Vec3& from, const Vec3& target, Quat& out);

        static Vec3 evaluateCentripetal(const std::array<Vec3, 4>& points, float parameter);
    };
}
