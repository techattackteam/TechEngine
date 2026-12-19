#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/cinematics/CameraPathSystem.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/events/EventRegistry.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/systems/Schedule.hpp>
#include <TechEngine/core/systems/SerialExecutor.hpp>
#include <TechEngine/core/systems/TaskGraph.hpp>
#include <TechEngine/platform/input/InputState.hpp>
#include <TechEngine/platform/input/Key.hpp>
#include <TechEngine/testing/EngineServices.hpp>
#include <TechEngine/testing/NoOpTickBarrier.hpp>

#include <scene/SceneTestRegistry.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>

#include <cstdint>

using Catch::Approx;
using TechEngine::Camera;
using TechEngine::CameraPath;
using TechEngine::CameraPathEvaluator;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::CameraPathSample;
using TechEngine::CameraPathSystem;
using TechEngine::ComponentRegistry;
using TechEngine::Entity;
using TechEngine::Key;
using TechEngine::Scene;
using TechEngine::Schedule;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;

static constexpr float POSITION_MARGIN = 1e-3f;
static constexpr float TIME_MARGIN = 1e-4f;
static const Vec3 CAMERA_START{5.0f, 5.0f, 5.0f};

static ComponentRegistry& registerCameraPathSystemComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<Camera, &Camera::main>(Camera::tag);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag);
    return registry;
}

static Schedule& addCameraPathSystem(Schedule& schedule) {
    schedule.add<CameraPathSystem>();
    return schedule;
}

static bool near(const Vec3& left, const Vec3& right) {
    return glm::distance(left, right) <= POSITION_MARGIN;
}

class CameraPathSystemFixture : public TechEngineTests::EngineServices {
public:
    ComponentRegistry registry;
    TechEngine::EventRegistry events;
    Scene scene;
    Schedule schedule;
    TechEngine::TaskGraph graph;
    TechEngine::SerialExecutor executor;
    TechEngineTests::NoOpTickBarrier barrier;
    Entity camera;
    std::uint64_t sequence = 0;

    CameraPathSystemFixture() : scene(registerCameraPathSystemComponents(registry)), schedule(registry), graph(addCameraPathSystem(schedule), events), executor(graph) {
        camera = addCamera(CAMERA_START, true);
    }

    Entity addCamera(const Vec3& position, const bool main) {
        const Entity entity = scene.createEntity();
        TransformValues local;
        local.position = position;
        REQUIRE(scene.getComponent<Transform>(entity).setLocal(local));
        Camera settings;
        settings.main = main;
        scene.addComponent<Camera>(entity, settings);
        return entity;
    }

    Entity addPath(const CameraPath& settings = {}) {
        const Entity entity = scene.createEntity();
        scene.addComponent<CameraPath>(entity, settings);
        return entity;
    }

    Entity addKey(const Entity path, const CameraPathKey& key, const Vec3& position) {
        const Entity entity = scene.createEntity();
        REQUIRE(scene.setParent(entity, path, scene.getChildren(path).size()));
        TransformValues local;
        local.position = position;
        REQUIRE(scene.getComponent<Transform>(entity).setLocal(local));
        scene.addComponent<CameraPathKey>(entity, key);
        return entity;
    }

    Entity addKey(const Entity path, const float time, const Vec3& position, const CameraPathInterpolation interpolation = CameraPathInterpolation::Linear) {
        CameraPathKey key;
        key.time = time;
        key.interpolation = interpolation;
        return addKey(path, key, position);
    }

    Entity addMeterPerTickPath(const CameraPath& settings = {}) {
        const Entity path = addPath(settings);
        addKey(path, 0.0f, Vec3(0.0f));
        addKey(path, 1.0f, Vec3(60.0f, 0.0f, 0.0f));
        return path;
    }

    void press(const Key key) {
        capture(TechEngine::InputEvent{.kind = TechEngine::InputKind::Key, .key = key, .pressed = true});
    }

    void release(const Key key) {
        capture(TechEngine::InputEvent{.kind = TechEngine::InputKind::Key, .key = key, .pressed = false});
    }

    void tap(const Key key) {
        press(key);
        release(key);
    }

    void runTick() {
        executor.execute(scene, context, barrier);
        input.events.clear();
        input.recovered = false;
        context.tick++;
    }

    void runTicks(const int count) {
        for (int i = 0; i < count; i++) {
            runTick();
        }
    }

    const CameraPathSystem& system() const {
        return static_cast<const CameraPathSystem&>(*schedule.getEntries()[0].system);
    }

    Vec3 positionOf(const Entity entity) const {
        return scene.getComponent<Transform>(entity).getWorld().position;
    }

    const Camera& settingsOf(const Entity entity) const {
        return scene.getComponent<Camera>(entity);
    }

    CameraPathSample expected(const Entity path, const float time) const {
        CameraPathEvaluator evaluator;
        REQUIRE(evaluator.build(scene, path));
        CameraPathSample sample;
        REQUIRE(evaluator.evaluate(time, sample));
        return sample;
    }

    float step() const {
        return static_cast<float>(context.fixedDeltaTime);
    }

private:
    void capture(TechEngine::InputEvent event) {
        event.sequence = ++sequence;
        input.held.apply(event);
        input.events.push_back(event);
    }
};

TEST_CASE("the first tick puts the main camera on the active path's first key, paused, as one cut", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    const Entity path = fixture.addMeterPerTickPath();

    fixture.runTick();

    CHECK(fixture.system().getPath() == path);
    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(fixture.system().getTime() == Approx(0.0f).margin(TIME_MARGIN));
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(0.0f)));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 1);

    fixture.runTicks(3);

    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(0.0f)));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 1);
}

TEST_CASE("Space plays the path one fixed step per tick, starting in the tick that reads it", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    const Entity path = fixture.addMeterPerTickPath();
    fixture.runTick();

    fixture.tap(Key::Space);
    fixture.runTick();

    REQUIRE(fixture.system().isPlaying());
    CHECK(fixture.system().getTime() == Approx(fixture.step()).margin(TIME_MARGIN));
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(1.0f, 0.0f, 0.0f)));

    fixture.runTicks(2);

    CHECK(fixture.system().getTime() == Approx(3.0f * fixture.step()).margin(TIME_MARGIN));
    CHECK(near(fixture.positionOf(fixture.camera), fixture.expected(path, 3.0f * fixture.step()).position));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 1);
}

TEST_CASE("a second Space pauses, and the camera holds where it stopped", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    fixture.addMeterPerTickPath();
    fixture.runTick();
    fixture.tap(Key::Space);
    fixture.runTicks(3);
    REQUIRE(near(fixture.positionOf(fixture.camera), Vec3(3.0f, 0.0f, 0.0f)));

    fixture.tap(Key::Space);
    fixture.runTick();

    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(3.0f, 0.0f, 0.0f)));

    fixture.runTicks(2);

    CHECK(near(fixture.positionOf(fixture.camera), Vec3(3.0f, 0.0f, 0.0f)));
    CHECK(fixture.system().getTime() == Approx(3.0f * fixture.step()).margin(TIME_MARGIN));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 1);
}

TEST_CASE("holding Space toggles once, not once per tick, and its release toggles nothing", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    fixture.addMeterPerTickPath();
    fixture.runTick();

    fixture.press(Key::Space);
    fixture.runTicks(4);
    CHECK(fixture.system().isPlaying());

    fixture.release(Key::Space);
    fixture.runTick();
    CHECK(fixture.system().isPlaying());
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(5.0f, 0.0f, 0.0f)));
}

TEST_CASE("a path that does not loop stops on its last key, and Space then plays it again from the first key as a cut", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    const Entity path = fixture.addPath();
    fixture.addKey(path, 0.0f, Vec3(0.0f));
    fixture.addKey(path, 0.05f, Vec3(3.0f, 0.0f, 0.0f));
    fixture.runTick();
    fixture.tap(Key::Space);
    fixture.runTicks(5);

    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(fixture.system().getTime() == Approx(0.05f).margin(TIME_MARGIN));
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(3.0f, 0.0f, 0.0f)));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 1);

    fixture.tap(Key::Space);
    fixture.runTick();

    CHECK(fixture.system().isPlaying());
    CHECK(fixture.system().getTime() <= fixture.step() + TIME_MARGIN);
    CHECK(fixture.positionOf(fixture.camera).x < 3.0f);
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 2);
}

TEST_CASE("a looping path keeps playing past its last key, and each wrap counts one cut", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    CameraPath settings;
    settings.loop = true;
    const Entity path = fixture.addPath(settings);
    fixture.addKey(path, 0.0f, Vec3(0.0f));
    fixture.addKey(path, 0.04f, Vec3(4.0f, 0.0f, 0.0f));
    fixture.runTick();
    fixture.tap(Key::Space);

    // 0.04 s is 2.4 fixed steps, so five steps wrap twice, between the second and third and between the fourth and fifth.
    fixture.runTicks(5);

    CHECK(fixture.system().isPlaying());
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 3);
    CHECK(near(fixture.positionOf(fixture.camera), fixture.expected(path, 5.0f * fixture.step()).position));
}

TEST_CASE("R puts the camera back on the first key, paused, and counts one cut", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    fixture.addMeterPerTickPath();
    fixture.runTick();
    fixture.tap(Key::Space);
    fixture.runTicks(3);

    fixture.tap(Key::R);
    fixture.runTick();

    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(fixture.system().getTime() == Approx(0.0f).margin(TIME_MARGIN));
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(0.0f)));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 2);

    fixture.tap(Key::Space);
    fixture.runTick();
    CHECK(fixture.system().isPlaying());
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(1.0f, 0.0f, 0.0f)));
}

TEST_CASE("leaving a Step key counts one cut, and moving along Linear segments counts none", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    const Entity path = fixture.addPath();
    fixture.addKey(path, 0.0f, Vec3(0.0f));
    fixture.addKey(path, 0.03f, Vec3(1.8f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    fixture.addKey(path, 0.06f, Vec3(20.0f, 0.0f, 0.0f));
    fixture.addKey(path, 1.0f, Vec3(30.0f, 0.0f, 0.0f));
    fixture.runTick();
    fixture.tap(Key::Space);

    fixture.runTicks(3);
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 1);
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(1.8f, 0.0f, 0.0f)));

    fixture.runTick();
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 2);
    CHECK(near(fixture.positionOf(fixture.camera), fixture.expected(path, 4.0f * fixture.step()).position));

    fixture.runTicks(2);
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 2);
}

TEST_CASE("the keyed field of view and exposure reach the camera, and its other settings stay", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    fixture.scene.getComponent<Camera>(fixture.camera).nearPlane = 0.5f;
    const Entity path = fixture.addPath();
    CameraPathKey first;
    first.time = 0.0f;
    first.interpolation = CameraPathInterpolation::Linear;
    first.verticalFieldOfView = 40.0f;
    first.exposure = 2.0f;
    CameraPathKey last = first;
    last.time = 1.0f;
    last.verticalFieldOfView = 80.0f;
    last.exposure = 10.0f;
    fixture.addKey(path, first, Vec3(0.0f));
    fixture.addKey(path, last, Vec3(60.0f, 0.0f, 0.0f));

    fixture.runTick();
    CHECK(fixture.settingsOf(fixture.camera).verticalFieldOfView == Approx(40.0f));
    CHECK(fixture.settingsOf(fixture.camera).exposure == Approx(2.0f));

    fixture.tap(Key::Space);
    fixture.runTicks(3);

    const CameraPathSample sample = fixture.expected(path, 3.0f * fixture.step());
    CHECK(fixture.settingsOf(fixture.camera).verticalFieldOfView == Approx(sample.verticalFieldOfView));
    CHECK(fixture.settingsOf(fixture.camera).exposure == Approx(sample.exposure));
    CHECK(fixture.settingsOf(fixture.camera).nearPlane == 0.5f);
    CHECK(fixture.settingsOf(fixture.camera).main);
}

TEST_CASE("a path that names a camera moves that camera and leaves the main camera alone", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    const Entity side = fixture.addCamera(Vec3(7.0f), false);
    CameraPath settings;
    settings.camera = side;
    fixture.addMeterPerTickPath(settings);

    fixture.runTick();
    fixture.tap(Key::Space);
    fixture.runTicks(2);

    CHECK(near(fixture.positionOf(side), Vec3(2.0f, 0.0f, 0.0f)));
    CHECK(fixture.settingsOf(side).cutCount == 1);
    CHECK(near(fixture.positionOf(fixture.camera), CAMERA_START));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 0);
}

TEST_CASE("with no active path, or an active path with no keys, the camera is left alone and Space plays nothing", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;

    SECTION("the only path is turned off") {
        CameraPath settings;
        settings.active = false;
        fixture.addMeterPerTickPath(settings);
    }
    SECTION("the active path has no keys") {
        fixture.addPath();
    }
    SECTION("the scene has no path") {
    }

    fixture.runTick();
    fixture.tap(Key::Space);
    fixture.runTicks(2);

    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(near(fixture.positionOf(fixture.camera), CAMERA_START));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 0);
}

TEST_CASE("when another path becomes the active one, the camera cuts to its first key, paused", "[core][cinematics][system]") {
    CameraPathSystemFixture fixture;
    const Entity first = fixture.addMeterPerTickPath();
    CameraPath inactive;
    inactive.active = false;
    const Entity second = fixture.addPath(inactive);
    fixture.addKey(second, 0.0f, Vec3(0.0f, 9.0f, 0.0f));
    fixture.addKey(second, 1.0f, Vec3(0.0f, 9.0f, 60.0f));
    fixture.runTick();
    fixture.tap(Key::Space);
    fixture.runTicks(2);
    REQUIRE(fixture.system().getPath() == first);

    fixture.scene.getComponent<CameraPath>(first).active = false;
    fixture.scene.getComponent<CameraPath>(second).active = true;
    fixture.runTick();

    CHECK(fixture.system().getPath() == second);
    CHECK_FALSE(fixture.system().isPlaying());
    CHECK(fixture.system().getTime() == Approx(0.0f).margin(TIME_MARGIN));
    CHECK(near(fixture.positionOf(fixture.camera), Vec3(0.0f, 9.0f, 0.0f)));
    CHECK(fixture.settingsOf(fixture.camera).cutCount == 2);
}
