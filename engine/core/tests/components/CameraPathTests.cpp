#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <scene/SceneTestRegistry.hpp>
#include <serialization/FieldRecorder.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <system_error>
#include <vector>

using TechEngine::Camera;
using TechEngine::CameraPath;
using TechEngine::CameraPathEasing;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::ComponentFlag;
using TechEngine::ComponentRegistry;
using TechEngine::Entity;
using TechEngine::ResourceId;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngineTests::FieldRecorder;
using TechEngineTests::RecordedField;

static constexpr ResourceId CAMERA_PATH_SCENE_ID{0x5EC0FFEE0000CA71};

static ComponentRegistry& registerCameraPathComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag);
    return registry;
}

static Entity createChild(Scene& scene, const Entity parent) {
    const Entity child = scene.createEntity();
    const bool parented = scene.setParent(child, parent, scene.getChildren(parent).size());
    REQUIRE(parented);
    return child;
}

static Entity addPath(Scene& scene, const bool active) {
    const Entity path = scene.createEntity();
    CameraPath settings;
    settings.active = active;
    scene.addComponent<CameraPath>(path, settings);
    return path;
}

TEST_CASE("a new CameraPath is active, does not loop, keeps the horizon level and moves the main camera", "[core][camera][path]") {
    const CameraPath path;
    CHECK(path.active);
    CHECK_FALSE(path.loop);
    CHECK(path.keepHorizonLevel);
    CHECK_FALSE(path.camera.valid());
}

TEST_CASE("a new CameraPathKey is a smooth, evenly paced key at time zero with the Camera's default lens and no target", "[core][camera][path]") {
    const CameraPathKey key;
    CHECK(key.time == 0.0f);
    CHECK(key.interpolation == CameraPathInterpolation::Smooth);
    CHECK(key.easing == CameraPathEasing::Linear);
    CHECK(key.verticalFieldOfView == 60.0f);
    CHECK(key.exposure == 0.0f);
    CHECK_FALSE(key.lookAtTarget.valid());
}

TEST_CASE("a scene saves and loads a path, its keys and their Entity references", "[core][camera][path][scene]") {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerCameraPathComponents(registry));
        const Entity camera = source.createEntity();
        const Entity target = source.createEntity();
        const Entity path = source.createEntity();
        CameraPath settings;
        settings.active = false;
        settings.loop = true;
        settings.keepHorizonLevel = false;
        settings.camera = camera;
        source.addComponent<CameraPath>(path, settings);

        CameraPathKey first;
        first.time = 4.5f;
        first.interpolation = CameraPathInterpolation::Step;
        first.easing = CameraPathEasing::EaseInOut;
        first.verticalFieldOfView = 35.0f;
        first.exposure = 12.5f;
        first.lookAtTarget = target;
        source.addComponent<CameraPathKey>(createChild(source, path), first);

        CameraPathKey second;
        second.time = 1.25f;
        second.interpolation = CameraPathInterpolation::Linear;
        source.addComponent<CameraPathKey>(createChild(source, path), second);
        SceneAsset{CAMERA_PATH_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    Scene loaded(registerCameraPathComponents(registry));
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);

    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 3);
    const Entity camera = roots[0];
    const Entity target = roots[1];
    const Entity path = roots[2];
    REQUIRE(loaded.hasComponent<CameraPath>(path));
    const CameraPath& settings = loaded.getComponent<CameraPath>(path);
    CHECK_FALSE(settings.active);
    CHECK(settings.loop);
    CHECK_FALSE(settings.keepHorizonLevel);
    CHECK(settings.camera == camera);

    const std::vector<Entity> keys = loaded.getChildren(path);
    REQUIRE(keys.size() == 2);
    REQUIRE(loaded.hasComponent<CameraPathKey>(keys[0]));
    REQUIRE(loaded.hasComponent<CameraPathKey>(keys[1]));
    const CameraPathKey& first = loaded.getComponent<CameraPathKey>(keys[0]);
    CHECK(first.time == 4.5f);
    CHECK(first.interpolation == CameraPathInterpolation::Step);
    CHECK(first.easing == CameraPathEasing::EaseInOut);
    CHECK(first.verticalFieldOfView == 35.0f);
    CHECK(first.exposure == 12.5f);
    CHECK(first.lookAtTarget == target);
    const CameraPathKey& second = loaded.getComponent<CameraPathKey>(keys[1]);
    CHECK(second.time == 1.25f);
    CHECK(second.interpolation == CameraPathInterpolation::Linear);
    CHECK(second.easing == CameraPathEasing::Linear);
    CHECK_FALSE(second.lookAtTarget.valid());
}

TEST_CASE("an interpolation or easing byte past the last value reads back as the default", "[core][camera][path]") {
    CameraPathKey written;
    written.time = 2.0f;
    written.interpolation = CameraPathInterpolation::Linear;
    written.easing = CameraPathEasing::EaseIn;
    written.verticalFieldOfView = 50.0f;
    std::vector<std::byte> bytes;
    {
        TechEngine::Writer writer(bytes);
        writer.field(written);
    }
    REQUIRE(bytes.size() > 5);
    REQUIRE(bytes[4] == std::byte{static_cast<std::uint8_t>(CameraPathInterpolation::Linear)});
    REQUIRE(bytes[5] == std::byte{static_cast<std::uint8_t>(CameraPathEasing::EaseIn)});
    bytes[4] = std::byte{3};
    bytes[5] = std::byte{0xFF};

    CameraPathKey read;
    TechEngine::Reader reader(bytes);
    reader.field(read);
    REQUIRE(reader.ok());
    CHECK(read.time == 2.0f);
    CHECK(read.interpolation == CameraPathInterpolation::Smooth);
    CHECK(read.easing == CameraPathEasing::Linear);
    CHECK(read.verticalFieldOfView == 50.0f);
}

TEST_CASE("CameraPath registers its active flag, so setting one path active turns it off on every other path", "[core][camera][path][flag]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity first = addPath(scene, true);
    const Entity nested = createChild(scene, first);
    scene.addComponent<CameraPath>(nested, CameraPath{});
    const Entity target = addPath(scene, false);

    const TechEngine::ComponentTypeRecord* record = registry.find(TechEngine::componentTypeId<CameraPath>());
    REQUIRE(record != nullptr);
    REQUIRE(record->setFlagOnly != nullptr);
    CHECK(record->flagField == 0);
    CHECK(record->countFlagged(scene) == 2);

    bool wasSet = true;
    std::vector<Entity> cleared;
    CHECK(record->setFlagOnly(scene, target, wasSet, cleared));
    CHECK_FALSE(wasSet);
    CHECK(cleared.size() == 2);
    CHECK(scene.getComponent<CameraPath>(target).active);
    CHECK_FALSE(scene.getComponent<CameraPath>(first).active);
    CHECK_FALSE(scene.getComponent<CameraPath>(nested).active);
    CHECK(record->countFlagged(scene) == 1);

    Entity found;
    CHECK(ComponentFlag::findFirst(scene, &CameraPath::active, found));
    CHECK(found == target);
}

TEST_CASE("CameraPathKey carries no flag", "[core][camera][path][flag]") {
    ComponentRegistry registry;
    registerCameraPathComponents(registry);
    const TechEngine::ComponentTypeRecord* record = registry.find(TechEngine::componentTypeId<CameraPathKey>());
    REQUIRE(record != nullptr);
    CHECK(record->setFlagOnly == nullptr);
    CHECK(record->writePayload != nullptr);
    CHECK(record->visitReferences != nullptr);
}

TEST_CASE("the first active path in hierarchy order is the one that plays", "[core][camera][path][flag]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity group = scene.createEntity();
    const Entity inactive = createChild(scene, group);
    const Entity deep = createChild(scene, createChild(scene, group));
    const Entity laterRoot = addPath(scene, true);
    scene.addComponent<CameraPath>(inactive, CameraPath{});
    scene.getComponent<CameraPath>(inactive).active = false;
    scene.addComponent<CameraPath>(deep, CameraPath{});

    Entity found;
    CHECK(ComponentFlag::findFirst(scene, &CameraPath::active, found));
    CHECK(found == deep);

    scene.getComponent<CameraPath>(deep).active = false;
    CHECK(ComponentFlag::findFirst(scene, &CameraPath::active, found));
    CHECK(found == laterRoot);
}

TEST_CASE("a loaded scene with two active paths warns once and keeps both", "[core][camera][path][scene][flag]") {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerCameraPathComponents(registry));
        addPath(source, true);
        addPath(source, true);
        SceneAsset{CAMERA_PATH_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    Scene loaded(registerCameraPathComponents(registry));
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};
    SceneAsset asset;
    REQUIRE(!asset.read(bytes, loaded));
    CHECK(logs.getMessages().size() == 1);
    CHECK(ComponentFlag::count(loaded, &CameraPath::active) == 2);
}

TEST_CASE("every field of a path and a key explains itself, and the key's ranges match the Camera's", "[core][camera][path][labels]") {
    CameraPath path;
    FieldRecorder pathRecorder;
    visit(pathRecorder, path);
    REQUIRE(pathRecorder.fields.size() == 4);
    CHECK(pathRecorder.fields[0] == RecordedField{"active", "bool"});
    CHECK(pathRecorder.fields[3] == RecordedField{"camera", "entity"});
    for (const TechEngine::FieldLabels& labels: pathRecorder.recordedLabels) {
        CHECK_FALSE(labels.tooltip.empty());
    }

    CameraPathKey key;
    FieldRecorder keyRecorder;
    visit(keyRecorder, key);
    REQUIRE(keyRecorder.fields.size() == 6);
    CHECK(keyRecorder.fields[0] == RecordedField{"time", "float"});
    CHECK(keyRecorder.fields[1] == RecordedField{"interpolation", "uint8"});
    CHECK(keyRecorder.fields[2] == RecordedField{"easing", "uint8"});
    CHECK(keyRecorder.fields[3] == RecordedField{"verticalFieldOfView", "float"});
    CHECK(keyRecorder.fields[4] == RecordedField{"exposure", "float"});
    CHECK(keyRecorder.fields[5] == RecordedField{"lookAtTarget", "entity"});
    for (const TechEngine::FieldLabels& labels: keyRecorder.recordedLabels) {
        CHECK_FALSE(labels.tooltip.empty());
    }
    CHECK(keyRecorder.recordedLabels[0].min == 0.0f);
    CHECK(keyRecorder.recordedLabels[1].max == static_cast<float>(CameraPathInterpolation::Step));
    CHECK(keyRecorder.recordedLabels[2].max == static_cast<float>(CameraPathEasing::EaseInOut));
    CHECK(keyRecorder.recordedLabels[3].min == 1.0f);
    CHECK(keyRecorder.recordedLabels[3].max == 179.0f);
    CHECK(keyRecorder.recordedLabels[4].min == -10.0f);
    CHECK(keyRecorder.recordedLabels[4].max == 20.0f);
}

static ComponentRegistry& registerCameraPathAndCameraComponents(ComponentRegistry& registry) {
    registerCameraPathComponents(registry);
    registry.registerComponent<Camera, &Camera::main>(Camera::tag);
    return registry;
}

static Entity addCamera(Scene& scene, const bool main) {
    const Entity camera = scene.createEntity();
    Camera settings;
    settings.main = main;
    scene.addComponent<Camera>(camera, settings);
    return camera;
}

TEST_CASE("a path that names a live camera finds that camera, not the main one", "[core][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathAndCameraComponents(registry));
    addCamera(scene, true);
    const Entity named = addCamera(scene, false);
    const Entity path = addPath(scene, true);
    scene.getComponent<CameraPath>(path).camera = named;

    Entity found;
    bool warnedNone = false;
    REQUIRE(CameraPath::findCamera(scene, path, found, warnedNone));
    CHECK(found == named);
    CHECK_FALSE(warnedNone);
}

TEST_CASE("a path that names no camera, a dead entity or an entity with no Camera finds the main camera", "[core][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathAndCameraComponents(registry));
    const Entity main = addCamera(scene, true);
    const Entity path = addPath(scene, true);

    SECTION("no camera named") {
    }

    SECTION("a dead entity named") {
        const Entity dead = addCamera(scene, false);
        scene.getComponent<CameraPath>(path).camera = dead;
        REQUIRE(scene.destroyEntity(dead));
    }

    SECTION("an entity with no Camera named") {
        scene.getComponent<CameraPath>(path).camera = scene.createEntity();
    }

    Entity found;
    bool warnedNone = false;
    REQUIRE(CameraPath::findCamera(scene, path, found, warnedNone));
    CHECK(found == main);
}

TEST_CASE("a path finds no camera when it names none and the scene has no main camera, and warns only once", "[core][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathAndCameraComponents(registry));
    addCamera(scene, false);
    const Entity path = addPath(scene, true);

    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};
    Entity found;
    bool warnedNone = false;
    CHECK_FALSE(CameraPath::findCamera(scene, path, found, warnedNone));
    CHECK(warnedNone);
    CHECK_FALSE(CameraPath::findCamera(scene, path, found, warnedNone));
    CHECK(logs.getMessages().size() == 1);
}
