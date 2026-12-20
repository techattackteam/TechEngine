#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Name.hpp>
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

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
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
using TechEngine::Name;
using TechEngine::ResourceId;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngineTests::FieldRecorder;
using TechEngineTests::RecordedField;

static constexpr ResourceId CAMERA_PATH_SCENE_ID{0x5EC0FFEE0000CA71};

static ComponentRegistry& registerCameraPathComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag, &CameraPath::orderKeys);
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

static Entity addKey(Scene& scene, const Entity path, const float time) {
    const Entity key = createChild(scene, path);
    CameraPathKey value;
    value.time = time;
    scene.addComponent<CameraPathKey>(key, value);
    return key;
}

static std::vector<std::string> namesOf(const Scene& scene, const std::vector<Entity>& entities) {
    std::vector<std::string> names;
    for (const Entity entity: entities) {
        names.push_back(scene.getComponent<Name>(entity).value);
    }
    return names;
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
    CHECK(keyRecorder.recordedLabels[1].options.data() == TechEngine::CAMERA_PATH_INTERPOLATION_NAMES.data());
    CHECK(keyRecorder.recordedLabels[1].options.size() == static_cast<std::size_t>(CameraPathInterpolation::Step) + 1);
    CHECK(keyRecorder.recordedLabels[2].options.data() == TechEngine::CAMERA_PATH_EASING_NAMES.data());
    CHECK(keyRecorder.recordedLabels[2].options.size() == static_cast<std::size_t>(CameraPathEasing::EaseInOut) + 1);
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

TEST_CASE("ordering a path puts its keys in time order among its children and names each one by its place", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity late = addKey(scene, path, 3.0f);
    const Entity early = addKey(scene, path, 1.0f);
    const Entity middle = addKey(scene, path, 2.0f);

    CameraPath::orderKeys(scene, path);

    CHECK(scene.getChildren(path) == std::vector<Entity>{early, middle, late});
    CHECK(namesOf(scene, {early, middle, late}) == std::vector<std::string>{"Key #1", "Key #2", "Key #3"});
}

TEST_CASE("a name typed on a key gives way to the key's place", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity second = addKey(scene, path, 2.0f);
    const Entity first = addKey(scene, path, 1.0f);
    scene.getComponent<Name>(second).value = "Orbit start";
    scene.getComponent<Name>(first).value = "Key #7";

    CameraPath::orderKeys(scene, path);

    CHECK(namesOf(scene, {first, second}) == std::vector<std::string>{"Key #1", "Key #2"});
}

TEST_CASE("ordering a path leaves a child that is not a key in its slot, with its name", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity late = addKey(scene, path, 5.0f);
    const Entity plain = createChild(scene, path);
    scene.getComponent<Name>(plain).value = "Marker";
    const Entity early = addKey(scene, path, 1.0f);
    const Entity middle = addKey(scene, path, 3.0f);

    CameraPath::orderKeys(scene, path);

    CHECK(scene.getChildren(path) == std::vector<Entity>{early, plain, middle, late});
    CHECK(scene.getComponent<Name>(plain).value == "Marker");
    CHECK(namesOf(scene, {early, middle, late}) == std::vector<std::string>{"Key #1", "Key #2", "Key #3"});
}

TEST_CASE("ordering a path keeps every other child in its slot when a late key starts in front of them", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity late = addKey(scene, path, 3.0f);
    const Entity first = createChild(scene, path);
    const Entity early = addKey(scene, path, 1.0f);
    const Entity middle = addKey(scene, path, 2.0f);
    const Entity second = createChild(scene, path);

    CameraPath::orderKeys(scene, path);

    CHECK(scene.getChildren(path) == std::vector<Entity>{early, first, middle, late, second});
}

TEST_CASE("keys at one time keep their sibling order, and a negative or NaN time counts as zero, as the path plays them", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity later = addKey(scene, path, 1.0f);
    const Entity zero = addKey(scene, path, 0.0f);
    const Entity negative = addKey(scene, path, -4.0f);
    const Entity notANumber = addKey(scene, path, std::nanf(""));
    const Entity alsoLater = addKey(scene, path, 1.0f);

    CameraPath::orderKeys(scene, path);

    CHECK(scene.getChildren(path) == std::vector<Entity>{zero, negative, notANumber, later, alsoLater});
    CHECK(namesOf(scene, {zero, negative, notANumber, later, alsoLater}) == std::vector<std::string>{"Key #1", "Key #2", "Key #3", "Key #4", "Key #5"});
}

TEST_CASE("ordering a path a second time changes nothing", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity late = addKey(scene, path, 2.0f);
    const Entity early = addKey(scene, path, 1.0f);
    CameraPath::orderKeys(scene, path);
    const std::vector<Entity> children = scene.getChildren(path);

    CameraPath::orderKeys(scene, path);

    CHECK(scene.getChildren(path) == children);
    CHECK(namesOf(scene, {early, late}) == std::vector<std::string>{"Key #1", "Key #2"});
}

TEST_CASE("ordering an entity that is not a live camera path changes nothing", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity notPath = scene.createEntity();
    const Entity late = addKey(scene, notPath, 2.0f);
    const Entity early = addKey(scene, notPath, 1.0f);
    const Entity dead = addPath(scene, true);
    REQUIRE(scene.destroyEntity(dead));

    CameraPath::orderKeys(scene, notPath);
    CameraPath::orderKeys(scene, dead);
    CameraPath::orderKeys(scene, Entity{});

    CHECK(scene.getChildren(notPath) == std::vector<Entity>{late, early});
    CHECK(namesOf(scene, {late, early}) == std::vector<std::string>{"Entity", "Entity"});
}

TEST_CASE("CameraPathKey is registered as ordered by its parent, and CameraPath is not", "[core][camera][path][order]") {
    ComponentRegistry registry;
    registerCameraPathComponents(registry);
    const TechEngine::ComponentTypeRecord* key = registry.find(TechEngine::componentTypeId<CameraPathKey>());
    const TechEngine::ComponentTypeRecord* path = registry.find(TechEngine::componentTypeId<CameraPath>());
    REQUIRE(key != nullptr);
    REQUIRE(path != nullptr);
    CHECK(key->orderUnderParent == &CameraPath::orderKeys);
    CHECK(path->orderUnderParent == nullptr);
}

TEST_CASE("the registry finds the ordered record of a key, and none for a path, a plain entity, a dead key or the empty entity", "[core][camera][path][order]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathComponents(registry));
    const Entity path = addPath(scene, true);
    const Entity key = addKey(scene, path, 1.0f);
    const Entity lone = scene.createEntity();
    scene.addComponent<CameraPathKey>(lone);
    const Entity plain = createChild(scene, path);
    const Entity dead = addKey(scene, path, 2.0f);
    REQUIRE(scene.destroyEntity(dead));

    const TechEngine::ComponentTypeRecord* found = registry.findOrderedByParent(scene, key);
    REQUIRE(found != nullptr);
    CHECK(found->id == TechEngine::componentTypeId<CameraPathKey>());
    CHECK(registry.findOrderedByParent(scene, lone) == found);
    CHECK(registry.findOrderedByParent(scene, path) == nullptr);
    CHECK(registry.findOrderedByParent(scene, plain) == nullptr);
    CHECK(registry.findOrderedByParent(scene, dead) == nullptr);
    CHECK(registry.findOrderedByParent(scene, Entity{}) == nullptr);
}
