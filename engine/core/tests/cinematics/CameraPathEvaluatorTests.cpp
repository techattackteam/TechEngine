#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <scene/SceneTestRegistry.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

using Catch::Approx;
using TechEngine::CameraPath;
using TechEngine::CameraPathEvaluator;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::CameraPathSample;
using TechEngine::ComponentRegistry;
using TechEngine::Entity;
using TechEngine::Quat;
using TechEngine::Scene;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;

static constexpr float POSITION_MARGIN = 1e-3f;

static ComponentRegistry& registerCameraPathComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag);
    return registry;
}

struct CameraPathScene {
    ComponentRegistry registry;
    Scene scene;
    Entity path;

    explicit CameraPathScene(const CameraPath& settings = {}) : scene(registerCameraPathComponents(registry)) {
        path = scene.createEntity();
        scene.addComponent<CameraPath>(path, settings);
    }

    Entity addKey(const float time, const Vec3& position, const CameraPathInterpolation interpolation = CameraPathInterpolation::Smooth, const Quat& rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f)) {
        CameraPathKey key;
        key.time = time;
        key.interpolation = interpolation;
        return addKey(key, position, rotation);
    }

    Entity addKey(const CameraPathKey& key, const Vec3& position, const Quat& rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f)) {
        const Entity entity = scene.createEntity();
        REQUIRE(scene.setParent(entity, path, scene.getChildren(path).size()));
        TransformValues local;
        local.position = position;
        local.rotation = rotation;
        REQUIRE(scene.getComponent<Transform>(entity).setLocal(local));
        scene.addComponent<CameraPathKey>(entity, key);
        return entity;
    }

    Entity addTarget(const Vec3& position) {
        const Entity entity = scene.createEntity();
        TransformValues local;
        local.position = position;
        REQUIRE(scene.getComponent<Transform>(entity).setLocal(local));
        return entity;
    }

    CameraPathEvaluator build() const {
        CameraPathEvaluator evaluator;
        REQUIRE(evaluator.build(scene, path));
        return evaluator;
    }
};

static CameraPathSample sampleAt(const CameraPathEvaluator& evaluator, const float time) {
    CameraPathSample sample;
    REQUIRE(evaluator.evaluate(time, sample));
    return sample;
}

static bool near(const Vec3& left, const Vec3& right, const float margin = POSITION_MARGIN) {
    return glm::distance(left, right) <= margin;
}

static bool isFinite(const CameraPathSample& sample) {
    for (int i = 0; i < 3; i++) {
        if (!std::isfinite(sample.position[i])) {
            return false;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!std::isfinite(sample.rotation[i])) {
            return false;
        }
    }
    return std::isfinite(sample.verticalFieldOfView) && std::isfinite(sample.exposure);
}

static Vec3 getForward(const Quat& rotation) {
    return rotation * Vec3(0.0f, 0.0f, -1.0f);
}

static float getRightTilt(const Quat& rotation) {
    return (rotation * Vec3(1.0f, 0.0f, 0.0f)).y;
}

static Quat fromYawPitchRoll(const float yaw, const float pitch, const float roll) {
    return Transform::fromEulerDegrees(Vec3(0.0f, yaw, 0.0f)) * Transform::fromEulerDegrees(Vec3(pitch, 0.0f, 0.0f)) * Transform::fromEulerDegrees(Vec3(0.0f, 0.0f, roll));
}

TEST_CASE("an entity without a CameraPath does not build, and a path with no keys evaluates nothing", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathEvaluator evaluator;

    CHECK_FALSE(evaluator.build(fixture.scene, fixture.scene.createEntity()));
    CHECK_FALSE(evaluator.build(fixture.scene, Entity{}));
    CHECK(evaluator.getKeyCount() == 0);

    REQUIRE(evaluator.build(fixture.scene, fixture.path));
    CHECK(evaluator.getKeyCount() == 0);
    CameraPathSample sample;
    sample.position = Vec3(7.0f);
    CHECK_FALSE(evaluator.evaluate(1.0f, sample));
    CHECK(sample.position == Vec3(7.0f));
    CHECK_FALSE(evaluator.crossesCut(0.0f, 10.0f));
}

TEST_CASE("a child without a CameraPathKey is not a key, and a rebuild forgets the previous path", "[core][camera][path]") {
    CameraPathScene fixture;
    fixture.addKey(1.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity plain = fixture.scene.createEntity();
    REQUIRE(fixture.scene.setParent(plain, fixture.path, 1));
    const CameraPathEvaluator evaluator = fixture.build();
    CHECK(evaluator.getKeyCount() == 1);

    CameraPathScene other;
    CameraPathEvaluator reused = fixture.build();
    REQUIRE(reused.build(other.scene, other.path));
    CHECK(reused.getKeyCount() == 0);
}

TEST_CASE("a single key holds its pose and lens at every time", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathKey key;
    key.time = 2.0f;
    key.verticalFieldOfView = 40.0f;
    key.exposure = 8.0f;
    const Quat rotation = fromYawPitchRoll(30.0f, -10.0f, 0.0f);
    fixture.addKey(key, Vec3(1.0f, 2.0f, 3.0f), rotation);
    const CameraPathEvaluator evaluator = fixture.build();

    for (const float time: {-5.0f, 0.0f, 2.0f, 9.0f}) {
        const CameraPathSample sample = sampleAt(evaluator, time);
        CHECK(near(sample.position, Vec3(1.0f, 2.0f, 3.0f)));
        CHECK(std::abs(glm::dot(sample.rotation, rotation)) == Approx(1.0f));
        CHECK(sample.verticalFieldOfView == 40.0f);
        CHECK(sample.exposure == 8.0f);
    }
    CHECK(evaluator.getStartTime() == 2.0f);
    CHECK(evaluator.getEndTime() == 2.0f);
    CHECK_FALSE(evaluator.crossesCut(0.0f, 5.0f));
}

TEST_CASE("a key's pose is its world transform, so moving the path moves every key", "[core][camera][path]") {
    CameraPathScene fixture;
    TransformValues pathLocal;
    pathLocal.position = Vec3(5.0f, 0.0f, 0.0f);
    REQUIRE(fixture.scene.getComponent<Transform>(fixture.path).setLocal(pathLocal));
    fixture.addKey(0.0f, Vec3(1.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(1.0f, Vec3(3.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK(near(sampleAt(evaluator, 0.0f).position, Vec3(6.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 0.5f).position, Vec3(7.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 1.0f).position, Vec3(8.0f, 0.0f, 0.0f)));
}

TEST_CASE("a linear segment moves in a straight line at an even speed and blends the lens evenly", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathKey first;
    first.time = 0.0f;
    first.interpolation = CameraPathInterpolation::Linear;
    first.verticalFieldOfView = 40.0f;
    first.exposure = 2.0f;
    CameraPathKey second;
    second.time = 2.0f;
    second.verticalFieldOfView = 80.0f;
    second.exposure = 10.0f;
    fixture.addKey(first, Vec3(0.0f));
    fixture.addKey(second, Vec3(10.0f, 0.0f, 0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK(near(sampleAt(evaluator, 0.5f).position, Vec3(2.5f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 1.5f).position, Vec3(7.5f, 0.0f, 0.0f)));
    CHECK(sampleAt(evaluator, 1.0f).verticalFieldOfView == Approx(60.0f));
    CHECK(sampleAt(evaluator, 1.0f).exposure == Approx(6.0f));
    CHECK(sampleAt(evaluator, 0.5f).verticalFieldOfView == Approx(50.0f));
}

static CameraPathEvaluator buildEasedPath(const float speedUp, const float slowDown, const CameraPathInterpolation interpolation) {
    CameraPathScene fixture;
    CameraPathKey first;
    first.interpolation = interpolation;
    first.speedUp = speedUp;
    first.slowDown = slowDown;
    first.verticalFieldOfView = 40.0f;
    first.exposure = 0.0f;
    CameraPathKey second;
    second.time = 2.0f;
    second.verticalFieldOfView = 80.0f;
    second.exposure = 10.0f;
    fixture.addKey(first, Vec3(0.0f));
    fixture.addKey(second, Vec3(10.0f, 0.0f, 0.0f), fromYawPitchRoll(80.0f, 0.0f, 0.0f));
    return fixture.build();
}

TEST_CASE("a segment's ramps start and end on its keys, never move back, and reach their top speed between them", "[core][camera][path]") {
    struct Expected {
        float speedUp;
        float slowDown;
        float middle;
        float startSlope;
        float middleSlope;
        float endSlope;
    };
    const std::vector<Expected> cases = {
        {0.0f, 0.0f, 0.5f, 1.0f, 1.0f, 1.0f},
        {1.0f, 0.0f, 0.25f, 0.0f, 1.0f, 2.0f},
        {0.0f, 1.0f, 0.75f, 2.0f, 1.0f, 0.0f},
        {0.5f, 0.0f, 1.0f / 3.0f, 0.0f, 4.0f / 3.0f, 4.0f / 3.0f},
        {0.25f, 0.25f, 0.5f, 0.0f, 4.0f / 3.0f, 0.0f},
        {0.1f, 0.3f, 0.5625f, 0.0f, 1.25f, 0.0f},
    };
    for (const CameraPathInterpolation interpolation: {CameraPathInterpolation::Linear, CameraPathInterpolation::Smooth}) {
        for (const Expected& expected: cases) {
            INFO("interpolation " << static_cast<int>(interpolation) << ", ramps " << expected.speedUp << " and " << expected.slowDown);
            const CameraPathEvaluator evaluator = buildEasedPath(expected.speedUp, expected.slowDown, interpolation);
            const auto progressAt = [&](const float fraction) {
                return sampleAt(evaluator, 2.0f * fraction).position.x / 10.0f;
            };

            CHECK(progressAt(0.0f) == Approx(0.0f).margin(1e-4));
            CHECK(progressAt(0.5f) == Approx(expected.middle).margin(1e-4));
            CHECK(progressAt(1.0f) == Approx(1.0f).margin(1e-4));

            const float step = 0.01f;
            CHECK((progressAt(step) - progressAt(0.0f)) / step == Approx(expected.startSlope).margin(0.07));
            CHECK((progressAt(0.5f + step) - progressAt(0.5f - step)) / (2.0f * step) == Approx(expected.middleSlope).margin(0.01));
            CHECK((progressAt(1.0f) - progressAt(1.0f - step)) / step == Approx(expected.endSlope).margin(0.05));

            float previous = progressAt(0.0f);
            for (int i = 1; i <= 50; i++) {
                const float current = progressAt(static_cast<float>(i) / 50.0f);
                CHECK(current > previous);
                previous = current;
            }
        }
    }
}

TEST_CASE("ramps out of range, not a number or longer than the segment are fitted into it", "[core][camera][path]") {
    const auto rampsOf = [](const float speedUp, const float slowDown) {
        const CameraPathEvaluator evaluator = buildEasedPath(speedUp, slowDown, CameraPathInterpolation::Linear);
        for (int i = 0; i <= 20; i++) {
            REQUIRE(isFinite(sampleAt(evaluator, static_cast<float>(i) / 10.0f)));
        }
        return evaluator.getKeys()[0];
    };
    const CameraPathEvaluator::Key both = rampsOf(1.0f, 1.0f);
    CHECK(both.speedUp == 0.5f);
    CHECK(both.slowDown == 0.5f);
    const CameraPathEvaluator::Key uneven = rampsOf(0.9f, 0.3f);
    CHECK(uneven.speedUp == Approx(0.75f));
    CHECK(uneven.slowDown == Approx(0.25f));
    const CameraPathEvaluator::Key outside = rampsOf(-2.0f, 5.0f);
    CHECK(outside.speedUp == 0.0f);
    CHECK(outside.slowDown == 1.0f);
    const CameraPathEvaluator::Key broken = rampsOf(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN());
    CHECK(broken.speedUp == 0.0f);
    CHECK(broken.slowDown == 0.0f);
}

TEST_CASE("a ramp slows the rotation and the lens with the position", "[core][camera][path]") {
    const CameraPathEvaluator evaluator = buildEasedPath(1.0f, 0.0f, CameraPathInterpolation::Linear);

    const CameraPathSample middle = sampleAt(evaluator, 1.0f);
    CHECK(near(middle.position, Vec3(2.5f, 0.0f, 0.0f)));
    CHECK(near(getForward(middle.rotation), getForward(fromYawPitchRoll(20.0f, 0.0f, 0.0f))));
    CHECK(middle.verticalFieldOfView == Approx(50.0f));
    CHECK(middle.exposure == Approx(2.5f));
}

TEST_CASE("a key's ramps shape only the segment that starts at it, and a step key ignores them", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathKey key;
    key.interpolation = CameraPathInterpolation::Linear;
    key.speedUp = 1.0f;
    fixture.addKey(key, Vec3(0.0f));
    key.time = 1.0f;
    key.speedUp = 0.0f;
    fixture.addKey(key, Vec3(10.0f, 0.0f, 0.0f));
    key.time = 2.0f;
    key.interpolation = CameraPathInterpolation::Step;
    key.speedUp = 0.5f;
    key.slowDown = 0.5f;
    fixture.addKey(key, Vec3(20.0f, 0.0f, 0.0f));
    key.time = 3.0f;
    key.speedUp = 0.0f;
    key.slowDown = 1.0f;
    fixture.addKey(key, Vec3(30.0f, 0.0f, 0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK(near(sampleAt(evaluator, 0.5f).position, Vec3(2.5f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 1.0f).position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 1.5f).position, Vec3(15.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 2.5f).position, Vec3(20.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 3.0f).position, Vec3(30.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 9.0f).position, Vec3(30.0f, 0.0f, 0.0f)));
}

TEST_CASE("a smooth path passes through every key at its time, curves between them and has no kink at a key", "[core][camera][path]") {
    CameraPathScene fixture;
    const std::vector<Vec3> positions = {Vec3(0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 10.0f), Vec3(20.0f, 5.0f, 10.0f)};
    for (std::size_t i = 0; i < positions.size(); i++) {
        fixture.addKey(static_cast<float>(i), positions[i]);
    }
    const CameraPathEvaluator evaluator = fixture.build();

    for (std::size_t i = 0; i < positions.size(); i++) {
        INFO("key " << i);
        CHECK(near(sampleAt(evaluator, static_cast<float>(i)).position, positions[i]));
    }

    const Vec3 middle = sampleAt(evaluator, 1.5f).position;
    CHECK(glm::distance(middle, Vec3(10.0f, 0.0f, 5.0f)) > 0.05f);

    const float step = 0.01f;
    const Vec3 before = sampleAt(evaluator, 1.0f - step).position;
    const Vec3 at = sampleAt(evaluator, 1.0f).position;
    const Vec3 after = sampleAt(evaluator, 1.0f + step).position;
    CHECK(glm::dot(glm::normalize(at - before), glm::normalize(after - at)) > 0.95f);
}

TEST_CASE("a smooth curved segment moves at an even speed even when its keys are unevenly spaced", "[core][camera][path]") {
    CameraPathScene fixture;
    fixture.addKey(0.0f, Vec3(0.0f));
    fixture.addKey(1.0f, Vec3(1.0f, 0.0f, 0.0f));
    fixture.addKey(2.0f, Vec3(12.0f, 0.0f, 9.0f));
    fixture.addKey(3.0f, Vec3(12.5f, 0.0f, 9.5f));
    const CameraPathEvaluator evaluator = fixture.build();

    constexpr int STEPS = 40;
    std::vector<float> distances;
    Vec3 previous = sampleAt(evaluator, 1.0f).position;
    for (int i = 1; i <= STEPS; i++) {
        const Vec3 current = sampleAt(evaluator, 1.0f + static_cast<float>(i) / STEPS).position;
        distances.push_back(glm::distance(previous, current));
        previous = current;
    }
    const auto [shortest, longest] = std::ranges::minmax(distances);
    REQUIRE(shortest > 0.0f);
    // Stepping the curve parameter evenly instead gives a ratio above 3 on this segment.
    CHECK(longest / shortest < 1.2f);
}

TEST_CASE("a step key holds its pose until the next key's time and then cuts to it", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathKey held;
    held.time = 0.0f;
    held.interpolation = CameraPathInterpolation::Step;
    held.verticalFieldOfView = 30.0f;
    CameraPathKey next;
    next.time = 1.0f;
    next.verticalFieldOfView = 90.0f;
    fixture.addKey(held, Vec3(0.0f));
    fixture.addKey(next, Vec3(10.0f, 0.0f, 0.0f));
    fixture.addKey(2.0f, Vec3(20.0f, 0.0f, 0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK(near(sampleAt(evaluator, 0.99f).position, Vec3(0.0f)));
    CHECK(sampleAt(evaluator, 0.99f).verticalFieldOfView == 30.0f);
    CHECK(near(sampleAt(evaluator, 1.0f).position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(sampleAt(evaluator, 1.0f).verticalFieldOfView == 90.0f);

    CHECK(evaluator.crossesCut(0.9f, 1.0f));
    CHECK(evaluator.crossesCut(0.5f, 1.5f));
    CHECK(evaluator.crossesCut(1.5f, 0.5f));
    CHECK_FALSE(evaluator.crossesCut(0.2f, 0.5f));
    CHECK_FALSE(evaluator.crossesCut(1.0f, 1.5f));
    CHECK_FALSE(evaluator.crossesCut(1.2f, 2.0f));
}

TEST_CASE("the spline does not curve toward a key across a step on either side", "[core][camera][path]") {
    CameraPathScene fixture;
    fixture.addKey(0.0f, Vec3(0.0f));
    fixture.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    fixture.addKey(2.0f, Vec3(10.0f, 0.0f, 50.0f));
    fixture.addKey(3.0f, Vec3(20.0f, 0.0f, 50.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    for (int i = 0; i <= 10; i++) {
        const float alpha = static_cast<float>(i) / 10.0f;
        INFO("alpha " << alpha);
        const Vec3 beforeCut = sampleAt(evaluator, alpha).position;
        CHECK(std::abs(beforeCut.z) < POSITION_MARGIN);
        CHECK(std::abs(beforeCut.y) < POSITION_MARGIN);
        const Vec3 afterCut = sampleAt(evaluator, 2.0f + alpha).position;
        CHECK(std::abs(afterCut.z - 50.0f) < POSITION_MARGIN);
        CHECK(std::abs(afterCut.y) < POSITION_MARGIN);
    }

    CameraPathScene unbroken;
    unbroken.addKey(0.0f, Vec3(0.0f));
    unbroken.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f));
    unbroken.addKey(2.0f, Vec3(10.0f, 0.0f, 50.0f));
    CHECK(std::abs(sampleAt(unbroken.build(), 0.5f).position.z) > 0.1f);
}

TEST_CASE("uneven key spacing in time and space never overshoots or produces a NaN", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathKey key;
    const std::vector<float> times = {0.0f, 0.001f, 10.0f, 10.5f, 10.5001f};
    const std::vector<Vec3> positions = {Vec3(0.0f), Vec3(0.01f, 0.0f, 0.0f), Vec3(100.0f, 0.0f, 0.0f), Vec3(100.02f, 0.0f, 0.0f), Vec3(100.02f, 0.0f, 0.0f)};
    const std::vector<float> fields = {20.0f, 170.0f, 21.0f, 179.0f, 1.0f};
    const std::vector<float> exposures = {-10.0f, 20.0f, 0.0f, 19.0f, -9.0f};
    for (std::size_t i = 0; i < times.size(); i++) {
        key.time = times[i];
        key.verticalFieldOfView = fields[i];
        key.exposure = exposures[i];
        fixture.addKey(key, positions[i]);
    }
    const CameraPathEvaluator evaluator = fixture.build();

    for (int i = 0; i <= 2000; i++) {
        const float time = 10.6f * static_cast<float>(i) / 2000.0f;
        INFO("time " << time);
        const CameraPathSample sample = sampleAt(evaluator, time);
        REQUIRE(isFinite(sample));
        CHECK(sample.position.x >= -POSITION_MARGIN);
        CHECK(sample.position.x <= 100.02f + POSITION_MARGIN);
        CHECK(std::abs(sample.position.y) < POSITION_MARGIN);
        CHECK(std::abs(sample.position.z) < POSITION_MARGIN);

        const auto segment = std::ranges::upper_bound(times, std::min(time, times.back())) - times.begin();
        const std::size_t from = std::clamp<std::size_t>(static_cast<std::size_t>(segment), 1, times.size() - 1) - 1;
        CHECK(sample.verticalFieldOfView >= std::min(fields[from], fields[from + 1]) - 1e-3f);
        CHECK(sample.verticalFieldOfView <= std::max(fields[from], fields[from + 1]) + 1e-3f);
        CHECK(sample.exposure >= std::min(exposures[from], exposures[from + 1]) - 1e-3f);
        CHECK(sample.exposure <= std::max(exposures[from], exposures[from + 1]) + 1e-3f);
    }
}

TEST_CASE("a key's lens outside the Camera's range is clamped into it", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathKey wide;
    wide.verticalFieldOfView = 500.0f;
    wide.exposure = -50.0f;
    CameraPathKey narrow;
    narrow.time = 1.0f;
    narrow.verticalFieldOfView = -5.0f;
    narrow.exposure = 90.0f;
    fixture.addKey(wide, Vec3(0.0f));
    fixture.addKey(narrow, Vec3(1.0f, 0.0f, 0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK(sampleAt(evaluator, 0.0f).verticalFieldOfView == 179.0f);
    CHECK(sampleAt(evaluator, 0.0f).exposure == -10.0f);
    CHECK(sampleAt(evaluator, 1.0f).verticalFieldOfView == 1.0f);
    CHECK(sampleAt(evaluator, 1.0f).exposure == 20.0f);
    for (int i = 0; i <= 10; i++) {
        const CameraPathSample sample = sampleAt(evaluator, static_cast<float>(i) / 10.0f);
        CHECK(sample.verticalFieldOfView >= 1.0f);
        CHECK(sample.verticalFieldOfView <= 179.0f);
        CHECK(sample.exposure >= -10.0f);
        CHECK(sample.exposure <= 20.0f);
    }
}

TEST_CASE("keepHorizonLevel removes the roll that blending a yaw and a pitch adds between keys", "[core][camera][path]") {
    const Quat start = fromYawPitchRoll(0.0f, -40.0f, 0.0f);
    const Quat end = fromYawPitchRoll(120.0f, 40.0f, 0.0f);

    CameraPath level;
    CameraPathScene levelled(level);
    levelled.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth, start);
    levelled.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Smooth, end);
    const CameraPathEvaluator levelledEvaluator = levelled.build();

    CameraPath banked;
    banked.keepHorizonLevel = false;
    CameraPathScene unlevelled(banked);
    unlevelled.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth, start);
    unlevelled.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Smooth, end);
    const CameraPathEvaluator unlevelledEvaluator = unlevelled.build();

    float largestUnlevelledTilt = 0.0f;
    for (int i = 0; i <= 20; i++) {
        const float time = static_cast<float>(i) / 20.0f;
        INFO("time " << time);
        const CameraPathSample levelledSample = sampleAt(levelledEvaluator, time);
        const CameraPathSample unlevelledSample = sampleAt(unlevelledEvaluator, time);
        CHECK(std::abs(getRightTilt(levelledSample.rotation)) < 1e-4f);
        CHECK(glm::dot(getForward(levelledSample.rotation), getForward(unlevelledSample.rotation)) == Approx(1.0f).margin(1e-4));
        largestUnlevelledTilt = std::max(largestUnlevelledTilt, std::abs(getRightTilt(unlevelledSample.rotation)));
    }
    CHECK(largestUnlevelledTilt > 0.05f);
}

TEST_CASE("with keepHorizonLevel off, a key's intentional roll is kept, and with it on the key is levelled", "[core][camera][path]") {
    const Quat rolled = fromYawPitchRoll(10.0f, 0.0f, 25.0f);
    const Quat turned = fromYawPitchRoll(20.0f, 0.0f, 25.0f);

    CameraPath banked;
    banked.keepHorizonLevel = false;
    CameraPathScene unlevelled(banked);
    unlevelled.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Linear, rolled);
    unlevelled.addKey(1.0f, Vec3(1.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear, turned);
    const CameraPathEvaluator unlevelledEvaluator = unlevelled.build();
    const float expectedTilt = std::sin(glm::radians(25.0f));
    CHECK(std::abs(getRightTilt(sampleAt(unlevelledEvaluator, 0.0f).rotation)) == Approx(expectedTilt).margin(1e-4));
    CHECK(std::abs(getRightTilt(sampleAt(unlevelledEvaluator, 0.5f).rotation)) == Approx(expectedTilt).margin(1e-3));

    CameraPathScene levelled;
    levelled.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Linear, rolled);
    levelled.addKey(1.0f, Vec3(1.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear, turned);
    CHECK(std::abs(getRightTilt(sampleAt(levelled.build(), 0.0f).rotation)) < 1e-4f);
}

TEST_CASE("a key with a look-at target aims at it, whatever the key's own rotation", "[core][camera][path]") {
    CameraPathScene fixture;
    const Entity target = fixture.addTarget(Vec3(5.0f, 2.0f, -20.0f));
    CameraPathKey key;
    key.lookAtTarget = target;
    fixture.addKey(key, Vec3(0.0f), fromYawPitchRoll(170.0f, 30.0f, 0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    const CameraPathSample sample = sampleAt(evaluator, 0.0f);
    const Vec3 expected = glm::normalize(Vec3(5.0f, 2.0f, -20.0f));
    CHECK(glm::dot(getForward(sample.rotation), expected) == Approx(1.0f).margin(1e-4));
    CHECK(std::abs(getRightTilt(sample.rotation)) < 1e-4f);
}

TEST_CASE("keys that share a look-at target orbit it with the target dead centre, and a missing target falls back to the key's rotation", "[core][camera][path]") {
    CameraPathScene fixture;
    const Vec3 centre = Vec3(3.0f, 1.0f, -2.0f);
    const Entity target = fixture.addTarget(centre);
    CameraPathKey key;
    key.lookAtTarget = target;
    const float radius = 10.0f;
    for (int i = 0; i < 5; i++) {
        const float angle = glm::radians(90.0f * static_cast<float>(i));
        key.time = static_cast<float>(i);
        fixture.addKey(key, centre + Vec3(radius * std::cos(angle), 2.0f, radius * std::sin(angle)));
    }
    const CameraPathEvaluator evaluator = fixture.build();

    for (int i = 0; i <= 40; i++) {
        const float time = 4.0f * static_cast<float>(i) / 40.0f;
        INFO("time " << time);
        const CameraPathSample sample = sampleAt(evaluator, time);
        const Vec3 toTarget = glm::normalize(centre - sample.position);
        CHECK(glm::dot(getForward(sample.rotation), toTarget) == Approx(1.0f).margin(1e-4));
        const Vec3 flat = Vec3(sample.position.x - centre.x, 0.0f, sample.position.z - centre.z);
        CHECK(glm::length(flat) > radius * 0.6f);
    }

    CameraPathScene missing;
    CameraPathKey lost;
    lost.lookAtTarget = Entity{12345, 0};
    const Quat rotation = fromYawPitchRoll(45.0f, 0.0f, 0.0f);
    missing.addKey(lost, Vec3(0.0f), rotation);
    CHECK(std::abs(glm::dot(sampleAt(missing.build(), 0.0f).rotation, rotation)) == Approx(1.0f));
}

TEST_CASE("a looping path wraps to its first key and counts the wrap as a cut, and a path that does not loop stops on its last key", "[core][camera][path]") {
    CameraPath looping;
    looping.loop = true;
    CameraPathScene loop(looping);
    loop.addKey(1.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    loop.addKey(3.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator loopEvaluator = loop.build();

    CHECK(near(sampleAt(loopEvaluator, 1.5f).position, Vec3(2.5f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(loopEvaluator, 3.5f).position, Vec3(2.5f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(loopEvaluator, 7.5f).position, Vec3(2.5f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(loopEvaluator, 0.5f).position, Vec3(7.5f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(loopEvaluator, 3.0f).position, Vec3(0.0f)));
    CHECK(loopEvaluator.crossesCut(2.9f, 3.1f));
    CHECK(loopEvaluator.crossesCut(2.9f, 3.0f));
    CHECK_FALSE(loopEvaluator.crossesCut(3.1f, 4.9f));
    CHECK_FALSE(loopEvaluator.crossesCut(1.0f, 2.9f));

    CameraPathScene once;
    once.addKey(1.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    once.addKey(3.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator onceEvaluator = once.build();
    CHECK(near(sampleAt(onceEvaluator, 0.0f).position, Vec3(0.0f)));
    CHECK(near(sampleAt(onceEvaluator, 3.5f).position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(onceEvaluator, 100.0f).position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK_FALSE(onceEvaluator.crossesCut(2.9f, 3.1f));
    CHECK_FALSE(onceEvaluator.crossesCut(0.0f, 100.0f));
}

TEST_CASE("keys play in time order, two keys at one time cut to the later child, and a negative time counts as zero", "[core][camera][path]") {
    CameraPathScene fixture;
    fixture.addKey(2.0f, Vec3(20.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(1.0f, Vec3(10.0f, 5.0f, 0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(-3.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK(evaluator.getKeyCount() == 4);
    CHECK(evaluator.getStartTime() == 0.0f);
    CHECK(evaluator.getEndTime() == 2.0f);
    CHECK(near(sampleAt(evaluator, 0.5f).position, Vec3(5.0f, 0.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 1.0f).position, Vec3(10.0f, 5.0f, 0.0f)));
    CHECK(near(sampleAt(evaluator, 1.5f).position, Vec3(15.0f, 2.5f, 0.0f)));
    CHECK(evaluator.crossesCut(0.9f, 1.0f));
    CHECK_FALSE(evaluator.crossesCut(1.0f, 2.0f));
    CHECK_FALSE(evaluator.crossesCut(0.0f, 0.9f));
}

TEST_CASE("getKeys lists the keys in time order with their entities, their own world pose and their interpolation", "[core][camera][path]") {
    CameraPathScene fixture;
    const Quat turned = glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f));
    const Entity late = fixture.addKey(2.0f, Vec3(20.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const Entity early = fixture.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Step, turned);
    const Entity middle = fixture.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    const auto keys = evaluator.getKeys();
    REQUIRE(keys.size() == 3);
    CHECK(keys[0].entity == early);
    CHECK(keys[1].entity == middle);
    CHECK(keys[2].entity == late);
    CHECK(keys[0].interpolation == CameraPathInterpolation::Step);
    CHECK(keys[2].interpolation == CameraPathInterpolation::Linear);
    CHECK(near(keys[1].position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(std::abs(glm::dot(keys[0].rotation, turned)) == Approx(1.0f));
}

TEST_CASE("getKeys gives the key's own rotation, while getKeyRotation and evaluate aim a look-at key at its target", "[core][camera][path]") {
    CameraPathScene fixture;
    const Entity target = fixture.addTarget(Vec3(10.0f, 0.0f, 0.0f));
    CameraPathKey key;
    key.lookAtTarget = target;
    fixture.addKey(key, Vec3(0.0f));
    const CameraPathEvaluator evaluator = fixture.build();

    REQUIRE(evaluator.getKeys().size() == 1);
    CHECK(std::abs(glm::dot(evaluator.getKeys()[0].rotation, Quat(1.0f, 0.0f, 0.0f, 0.0f))) == Approx(1.0f));
    const Vec3 forward = sampleAt(evaluator, 0.0f).rotation * Vec3(0.0f, 0.0f, -1.0f);
    CHECK(near(forward, Vec3(1.0f, 0.0f, 0.0f)));
    const Vec3 keyForward = evaluator.getKeyRotation(evaluator.getKeys()[0]) * Vec3(0.0f, 0.0f, -1.0f);
    CHECK(near(keyForward, Vec3(1.0f, 0.0f, 0.0f)));
}

TEST_CASE("a rebuild replaces the keys getKeys lists, and a path with no keys lists none", "[core][camera][path]") {
    CameraPathScene fixture;
    CameraPathEvaluator evaluator;
    REQUIRE(evaluator.build(fixture.scene, fixture.path));
    CHECK(evaluator.getKeys().empty());

    const Entity only = fixture.addKey(0.0f, Vec3(1.0f, 2.0f, 3.0f));
    REQUIRE(evaluator.build(fixture.scene, fixture.path));
    REQUIRE(evaluator.getKeys().size() == 1);
    CHECK(evaluator.getKeys()[0].entity == only);

    CHECK_FALSE(evaluator.build(fixture.scene, only));
    CHECK(evaluator.getKeys().empty());
}

TEST_CASE("toPathTime wraps a looping path's time into its keys' span and clamps a path that does not loop", "[core][camera][path]") {
    CameraPath looping;
    looping.loop = true;
    CameraPathScene loop(looping);
    loop.addKey(1.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    loop.addKey(3.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator loopEvaluator = loop.build();
    CHECK(loopEvaluator.toPathTime(2.0f) == Approx(2.0f));
    CHECK(loopEvaluator.toPathTime(3.5f) == Approx(1.5f));
    CHECK(loopEvaluator.toPathTime(7.5f) == Approx(1.5f));
    CHECK(loopEvaluator.toPathTime(0.5f) == Approx(2.5f));
    CHECK(loopEvaluator.toPathTime(3.0f) == Approx(1.0f));

    CameraPathScene once;
    once.addKey(1.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    once.addKey(3.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator onceEvaluator = once.build();
    CHECK(onceEvaluator.toPathTime(0.0f) == 1.0f);
    CHECK(onceEvaluator.toPathTime(2.0f) == 2.0f);
    CHECK(onceEvaluator.toPathTime(100.0f) == 3.0f);
}

TEST_CASE("breaksAfter is true after a Step key and between two keys at one time, where crossesCut sees no time to cross", "[core][camera][path]") {
    CameraPathScene fixture;
    fixture.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth);
    fixture.addKey(1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(2.0f, Vec3(20.0f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    fixture.addKey(3.0f, Vec3(30.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(3.0f, Vec3(30.0f, 5.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator evaluator = fixture.build();

    CHECK_FALSE(evaluator.breaksAfter(0));
    CHECK_FALSE(evaluator.breaksAfter(1));
    CHECK(evaluator.breaksAfter(2));
    CHECK(evaluator.breaksAfter(3));
    CHECK(evaluator.crossesCut(2.0f, 3.0f));
    CHECK_FALSE(evaluator.crossesCut(3.0f, 3.0f));
}

TEST_CASE("getKeyRotation levels a rolled key when the path keeps the horizon level, and keeps the roll when it does not", "[core][camera][path]") {
    const Quat rolled = glm::angleAxis(glm::radians(30.0f), Vec3(0.0f, 0.0f, -1.0f));

    CameraPathScene level;
    level.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth, rolled);
    const CameraPathEvaluator levelled = level.build();
    REQUIRE(levelled.getKeys().size() == 1);
    const Vec3 levelledUp = levelled.getKeyRotation(levelled.getKeys()[0]) * Vec3(0.0f, 1.0f, 0.0f);
    CHECK(near(levelledUp, Vec3(0.0f, 1.0f, 0.0f)));

    CameraPath banked;
    banked.keepHorizonLevel = false;
    CameraPathScene roll{banked};
    roll.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth, rolled);
    const CameraPathEvaluator kept = roll.build();
    REQUIRE(kept.getKeys().size() == 1);
    CHECK(std::abs(glm::dot(kept.getKeyRotation(kept.getKeys()[0]), rolled)) == Approx(1.0f));
}

TEST_CASE("getKeyRotation gives the earlier of two keys at one time its own aim, which evaluate never reaches", "[core][camera][path]") {
    CameraPathScene fixture;
    const Entity target = fixture.addTarget(Vec3(0.0f, 0.0f, 10.0f));
    CameraPathKey aimed;
    aimed.time = 1.0f;
    aimed.lookAtTarget = target;
    fixture.addKey(0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    fixture.addKey(aimed, Vec3(0.0f));
    fixture.addKey(1.0f, Vec3(5.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const CameraPathEvaluator evaluator = fixture.build();

    REQUIRE(evaluator.getKeys().size() == 3);
    const Vec3 earlierForward = evaluator.getKeyRotation(evaluator.getKeys()[1]) * Vec3(0.0f, 0.0f, -1.0f);
    CHECK(near(earlierForward, Vec3(0.0f, 0.0f, 1.0f)));
    const Vec3 evaluatedForward = sampleAt(evaluator, 1.0f).rotation * Vec3(0.0f, 0.0f, -1.0f);
    CHECK(near(evaluatedForward, Vec3(0.0f, 0.0f, -1.0f)));
}
