#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/scene/CameraPathCommands.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using Catch::Approx;
using TechEngine::AddCameraPathKeyCommand;
using TechEngine::CameraPath;
using TechEngine::CameraPathEvaluator;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::CameraPathPreview;
using TechEngine::CameraPathSample;
using TechEngine::CameraPathTiming;
using TechEngine::ComponentRegistry;
using TechEngine::DistributeCameraPathTimesCommand;
using TechEngine::EditorSnapshot;
using TechEngine::EditRecord;
using TechEngine::EditSession;
using TechEngine::Entity;
using TechEngine::FieldEditRecord;
using TechEngine::FieldValue;
using TechEngine::Mat4;
using TechEngine::Quat;
using TechEngine::Scene;
using TechEngine::SetCameraPathPreviewCommand;
using TechEngine::SetFieldCommand;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::UpdateCameraPathKeyCommand;
using TechEngine::Vec3;
using TechEngineTests::EditTestScene;
using TechEngineTests::findRecord;

static constexpr float MARGIN = 1e-4f;
// Positions in CameraPath's and CameraPathKey's visit.
static constexpr std::uint32_t PATH_CAMERA_FIELD = 3;
static constexpr std::uint32_t KEY_TIME_FIELD = 0;
static constexpr std::uint32_t KEY_INTERPOLATION_FIELD = 1;
static constexpr std::uint32_t KEY_LOOK_AT_TARGET_FIELD = 5;

static ComponentRegistry& registerCameraPathEditComponents(ComponentRegistry& registry) {
    TechEngineTests::registerEditComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag);
    return registry;
}

struct CameraPathEditScene {
    ComponentRegistry registry;
    Scene scene;
    EditSession session;

    CameraPathEditScene() : scene(registerCameraPathEditComponents(registry)) {
    }

    Entity addPath(const TransformValues& local = {}) {
        const Entity path = scene.createEntity();
        REQUIRE(path.valid());
        REQUIRE(scene.getComponent<Transform>(path).setLocal(local));
        scene.addComponent<CameraPath>(path);
        return path;
    }

    Entity addKey(const Entity path, const float time, const Vec3& position, const CameraPathInterpolation interpolation = CameraPathInterpolation::Linear) {
        const Entity key = scene.createEntity();
        REQUIRE(key.valid());
        REQUIRE(scene.setParent(key, path, scene.getChildren(path).size()));
        REQUIRE(scene.getComponent<Transform>(key).setLocal({position, Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)}));
        CameraPathKey value;
        value.time = time;
        value.interpolation = interpolation;
        scene.addComponent<CameraPathKey>(key, value);
        return key;
    }

    float timeOf(const Entity key) const {
        return scene.getComponent<CameraPathKey>(key).time;
    }

    std::uint64_t editRevision() const {
        return snapshot().editRevision;
    }

    EditorSnapshot snapshot() const {
        EditorSnapshot out;
        session.buildSnapshot(scene, registry, out);
        return out;
    }

    void setField(const Entity entity, const TechEngine::ComponentTypeId component, const std::uint32_t field, FieldValue value) {
        SetFieldCommand command{session, registry, {entity}, component, field, std::move(value)};
        command.apply(scene);
    }
};

static CameraPathSample makePose(const Vec3& position, const Quat& rotation, const float verticalFieldOfView, const float exposure) {
    CameraPathSample pose;
    pose.position = position;
    pose.rotation = rotation;
    pose.verticalFieldOfView = verticalFieldOfView;
    pose.exposure = exposure;
    return pose;
}

static void checkNear(const Vec3& actual, const Vec3& expected) {
    CHECK(actual.x == Approx(expected.x).margin(MARGIN));
    CHECK(actual.y == Approx(expected.y).margin(MARGIN));
    CHECK(actual.z == Approx(expected.z).margin(MARGIN));
}

static void checkSameRotation(const Quat& actual, const Quat& expected) {
    CHECK(std::abs(glm::dot(actual, expected)) == Approx(1.0f).margin(MARGIN));
}

static std::vector<Entity> keyEntitiesInTimeOrder(const EditorSnapshot& snapshot, const std::size_t path) {
    std::vector<Entity> out;
    for (const CameraPathEvaluator::Key& key: snapshot.cameraPaths[path].evaluator.getKeys()) {
        out.push_back(key.entity);
    }
    return out;
}

TEST_CASE("a camera path preview is stored in the session and raises no edit revision, records nothing and moves nothing", "[editor][edit][commands][path]") {
    EditTestScene edit;
    const Entity camera = edit.createNamed("Camera");
    const Entity path = edit.createNamed("Path");
    const Mat4 cameraWorld = edit.scene.getComponent<Transform>(camera).getWorldMatrix();
    const EditorSnapshot before = edit.snapshot();

    SetCameraPathPreviewCommand preview{edit.session, CameraPathPreview{.active = true, .path = path, .time = 2.5f}};
    preview.apply(edit.scene);

    const CameraPathPreview& stored = edit.session.getCameraPathPreview();
    CHECK(stored.active);
    CHECK(stored.path == path);
    CHECK(stored.time == 2.5f);
    const EditorSnapshot after = edit.snapshot();
    CHECK(after.editRevision == before.editRevision);
    CHECK_FALSE(edit.session.hasUnsavedEdits());
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.scene.getComponent<Transform>(camera).getWorldMatrix() == cameraWorld);
    CHECK(after.hierarchy.size() == before.hierarchy.size());
}

TEST_CASE("a later preview replaces the earlier one, and an inactive one ends it", "[editor][edit][commands][path]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity second = edit.createNamed("Second");

    SetCameraPathPreviewCommand{edit.session, CameraPathPreview{.active = true, .path = first, .time = 1.0f}}.apply(edit.scene);
    SetCameraPathPreviewCommand{edit.session, CameraPathPreview{.active = true, .path = second, .time = 3.0f}}.apply(edit.scene);
    CHECK(edit.session.getCameraPathPreview().path == second);
    CHECK(edit.session.getCameraPathPreview().time == 3.0f);

    SetCameraPathPreviewCommand{edit.session, CameraPathPreview{}}.apply(edit.scene);
    CHECK_FALSE(edit.session.getCameraPathPreview().active);
}

TEST_CASE("a preview after an edit leaves the scene unsaved, and one after a save leaves it saved", "[editor][edit][commands][path]") {
    EditTestScene edit;
    const Entity path = edit.createNamed("Path");

    edit.session.recordSceneChange();
    const EditorSnapshot edited = edit.snapshot();
    SetCameraPathPreviewCommand{edit.session, CameraPathPreview{.active = true, .path = path, .time = 1.0f}}.apply(edit.scene);
    CHECK(edit.session.hasUnsavedEdits());
    CHECK(edit.snapshot().editRevision == edited.editRevision);

    edit.session.recordSave();
    SetCameraPathPreviewCommand{edit.session, CameraPathPreview{.active = true, .path = path, .time = 2.0f}}.apply(edit.scene);
    CHECK_FALSE(edit.session.hasUnsavedEdits());
}

TEST_CASE("a new session previews no camera path", "[editor][edit][session][path]") {
    const TechEngine::EditSession session;
    CHECK_FALSE(session.getCameraPathPreview().active);
    CHECK_FALSE(session.getCameraPathPreview().path.valid());
}

TEST_CASE("the snapshot lists every camera path in hierarchy order, each with its keys in time order", "[editor][edit][snapshot][path]") {
    CameraPathEditScene edit;
    const Entity first = edit.addPath();
    const Entity late = edit.addKey(first, 4.0f, Vec3(2.0f, 0.0f, 0.0f));
    const Entity early = edit.addKey(first, 1.0f, Vec3(0.0f));
    const Entity plain = edit.scene.createEntity();
    const Entity second = edit.addPath();
    edit.scene.getComponent<TechEngine::Name>(first).value = "Fly-through";

    const EditorSnapshot snapshot = edit.snapshot();

    REQUIRE(snapshot.cameraPaths.size() == 2);
    CHECK(snapshot.cameraPaths[0].entity == first);
    CHECK(snapshot.cameraPaths[0].name == "Fly-through");
    CHECK(snapshot.cameraPaths[1].entity == second);
    CHECK(keyEntitiesInTimeOrder(snapshot, 0) == std::vector<Entity>{early, late});
    CHECK(snapshot.cameraPaths[0].evaluator.getEndTime() == 4.0f);
    CHECK(snapshot.cameraPaths[1].evaluator.getKeyCount() == 0);

    std::size_t pathIndex = 0;
    CHECK_FALSE(snapshot.findCameraPath(plain, pathIndex));
    CHECK_FALSE(snapshot.findCameraPath(Entity{}, pathIndex));
    REQUIRE(snapshot.findCameraPath(second, pathIndex));
    CHECK(pathIndex == 1);
}

TEST_CASE("a key is found with its path and its place in time order, and nothing else is a key", "[editor][edit][snapshot][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity late = edit.addKey(path, 4.0f, Vec3(2.0f, 0.0f, 0.0f));
    edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity plain = edit.scene.createEntity();
    const EditorSnapshot snapshot = edit.snapshot();

    std::size_t pathIndex = 99;
    std::size_t keyIndex = 99;
    REQUIRE(snapshot.findCameraPathKey(late, pathIndex, keyIndex));
    CHECK(pathIndex == 0);
    CHECK(keyIndex == 1);
    CHECK_FALSE(snapshot.findCameraPathKey(path, pathIndex, keyIndex));
    CHECK_FALSE(snapshot.findCameraPathKey(plain, pathIndex, keyIndex));
    CHECK_FALSE(snapshot.findCameraPathKey(Entity{}, pathIndex, keyIndex));
}

TEST_CASE("a snapshot of a registry without CameraPath lists no camera paths", "[editor][edit][snapshot][path]") {
    EditTestScene edit;
    edit.createNamed("Path");
    CHECK(edit.snapshot().cameraPaths.empty());
}

TEST_CASE("add key makes the path's last child, at the pose's world position and rotation with its lens", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath({Vec3(10.0f, 0.0f, 0.0f), glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f)), Vec3(1.0f)});
    const Entity existing = edit.addKey(path, 1.0f, Vec3(0.0f));
    const std::uint64_t before = edit.editRevision();
    const Quat rotation = glm::angleAxis(glm::radians(30.0f), Vec3(0.0f, 1.0f, 0.0f));

    AddCameraPathKeyCommand{edit.session, path, 2.5f, makePose(Vec3(3.0f, 4.0f, 5.0f), rotation, 35.0f, 12.0f)}.apply(edit.scene);

    const std::vector<Entity> children = edit.scene.getChildren(path);
    REQUIRE(children.size() == 2);
    CHECK(children[0] == existing);
    const Entity added = children[1];
    REQUIRE(edit.scene.hasComponent<CameraPathKey>(added));
    const CameraPathKey& key = edit.scene.getComponent<CameraPathKey>(added);
    CHECK(key.time == 2.5f);
    CHECK(key.verticalFieldOfView == 35.0f);
    CHECK(key.exposure == 12.0f);
    CHECK(key.interpolation == CameraPathInterpolation::Smooth);
    CHECK_FALSE(key.lookAtTarget.valid());
    const TransformValues& world = edit.scene.getComponent<Transform>(added).getWorld();
    checkNear(world.position, Vec3(3.0f, 4.0f, 5.0f));
    checkSameRotation(world.rotation, rotation);
    checkNear(world.scale, Vec3(1.0f));
    CHECK(edit.editRevision() > before);
}

TEST_CASE("add key refuses a dead path and an entity without a CameraPath, and changes nothing", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity notPath = edit.scene.createEntity();
    const Entity dead = edit.addPath();
    REQUIRE(edit.scene.destroyEntity(dead));
    const EditorSnapshot before = edit.snapshot();
    const CameraPathSample pose = makePose(Vec3(1.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 0.0f);

    AddCameraPathKeyCommand{edit.session, dead, 1.0f, pose}.apply(edit.scene);
    AddCameraPathKeyCommand{edit.session, notPath, 1.0f, pose}.apply(edit.scene);
    AddCameraPathKeyCommand{edit.session, Entity{}, 1.0f, pose}.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.hierarchy.size() == before.hierarchy.size());
    CHECK(edit.scene.getChildren(notPath).empty());
    CHECK(after.editRevision == before.editRevision);
}

TEST_CASE("the key commands refuse a scene whose registry has no camera path components, and say so", "[editor][edit][commands][path]") {
    const TechEngineTests::LogCaptureGuard logs;
    EditTestScene edit;
    const Entity entity = edit.createNamed("Not a path");
    const EditorSnapshot before = edit.snapshot();
    const CameraPathSample pose = makePose(Vec3(1.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 30.0f, 2.0f);

    AddCameraPathKeyCommand{edit.session, entity, 1.0f, pose}.apply(edit.scene);
    UpdateCameraPathKeyCommand{edit.session, entity, pose}.apply(edit.scene);
    DistributeCameraPathTimesCommand{edit.session, entity, CameraPathTiming::Speed, 1.0f}.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.hierarchy.size() == before.hierarchy.size());
    CHECK(after.editRevision == before.editRevision);
    const auto unregistered = std::ranges::count_if(logs.getMessages(), [](const std::string& message) {
        return message.find("unregistered") != std::string::npos;
    });
    CHECK(unregistered == 3);
}

TEST_CASE("update key from the scene camera moves the key to the pose and copies the lens, keeping its time, mode and scale", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath({Vec3(10.0f, 0.0f, 0.0f), glm::angleAxis(glm::radians(90.0f), Vec3(0.0f, 1.0f, 0.0f)), Vec3(1.0f)});
    const Entity key = edit.addKey(path, 3.0f, Vec3(0.0f), CameraPathInterpolation::Step);
    REQUIRE(edit.scene.getComponent<Transform>(key).setLocal({Vec3(0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(2.0f)}));
    const std::uint64_t before = edit.editRevision();
    const Quat rotation = glm::angleAxis(glm::radians(-40.0f), Vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(glm::radians(15.0f), Vec3(1.0f, 0.0f, 0.0f));

    UpdateCameraPathKeyCommand{edit.session, key, makePose(Vec3(-2.0f, 1.0f, 7.0f), rotation, 24.0f, 9.5f)}.apply(edit.scene);

    const TransformValues& world = edit.scene.getComponent<Transform>(key).getWorld();
    checkNear(world.position, Vec3(-2.0f, 1.0f, 7.0f));
    checkSameRotation(world.rotation, rotation);
    checkNear(world.scale, Vec3(2.0f));
    const CameraPathKey& value = edit.scene.getComponent<CameraPathKey>(key);
    CHECK(value.time == 3.0f);
    CHECK(value.interpolation == CameraPathInterpolation::Step);
    CHECK(value.verticalFieldOfView == 24.0f);
    CHECK(value.exposure == 9.5f);
    CHECK(edit.editRevision() > before);
}

TEST_CASE("update key with the pose and lens it already holds raises no edit revision", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 1.0f, Vec3(1.0f, 2.0f, 3.0f));
    const CameraPathKey& value = edit.scene.getComponent<CameraPathKey>(key);
    const CameraPathSample same = makePose(Vec3(1.0f, 2.0f, 3.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), value.verticalFieldOfView, value.exposure);
    const std::uint64_t before = edit.editRevision();

    UpdateCameraPathKeyCommand{edit.session, key, same}.apply(edit.scene);

    CHECK(edit.editRevision() == before);
}

TEST_CASE("update key refuses a dead key and an entity without a CameraPathKey", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity dead = edit.addKey(path, 1.0f, Vec3(0.0f));
    REQUIRE(edit.scene.destroyEntity(dead));
    const TransformValues pathBefore = edit.scene.getComponent<Transform>(path).getWorld();
    const std::uint64_t before = edit.editRevision();
    const CameraPathSample pose = makePose(Vec3(5.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 30.0f, 3.0f);

    UpdateCameraPathKeyCommand{edit.session, dead, pose}.apply(edit.scene);
    UpdateCameraPathKeyCommand{edit.session, path, pose}.apply(edit.scene);

    checkNear(edit.scene.getComponent<Transform>(path).getWorld().position, pathBefore.position);
    CHECK(edit.editRevision() == before);
}

TEST_CASE("distribute by total duration spreads the time after the first key in proportion to each segment's length", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.5f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 5.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 7.0f, Vec3(3.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 6.0f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == Approx(0.5f).margin(MARGIN));
    CHECK(edit.timeOf(second) == Approx(2.5f).margin(MARGIN));
    CHECK(edit.timeOf(third) == Approx(6.5f).margin(MARGIN));
}

TEST_CASE("distribute by speed gives each segment its length divided by the speed", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 5.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 7.0f, Vec3(3.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::Speed, 2.0f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == Approx(0.0f).margin(MARGIN));
    CHECK(edit.timeOf(second) == Approx(0.5f).margin(MARGIN));
    CHECK(edit.timeOf(third) == Approx(1.5f).margin(MARGIN));
}

TEST_CASE("distribute follows the keys' time order, not their hierarchy order", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity third = edit.addKey(path, 7.0f, Vec3(3.0f, 0.0f, 0.0f));
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 5.0f, Vec3(1.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 3.0f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == Approx(0.0f).margin(MARGIN));
    CHECK(edit.timeOf(second) == Approx(1.0f).margin(MARGIN));
    CHECK(edit.timeOf(third) == Approx(3.0f).margin(MARGIN));
}

TEST_CASE("distribute measures a Smooth segment along its curve", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    std::vector<Entity> keys;
    for (int i = 0; i < 4; i++) {
        keys.push_back(edit.addKey(path, static_cast<float>(i * i), Vec3(static_cast<float>(i), 0.0f, 0.0f), CameraPathInterpolation::Smooth));
    }

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 3.0f}.apply(edit.scene);

    for (std::size_t i = 0; i < keys.size(); i++) {
        CHECK(edit.timeOf(keys[i]) == Approx(static_cast<float>(i)).margin(1e-3f));
    }
}

TEST_CASE("distribute records the old time of every key it changes, and only those", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 1.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 7.0f, Vec3(3.0f, 0.0f, 0.0f));
    const std::uint64_t before = edit.editRevision();

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::Speed, 1.0f}.apply(edit.scene);

    CHECK(edit.timeOf(third) == Approx(3.0f).margin(MARGIN));
    const std::span<const EditRecord> records = edit.session.getRecords();
    REQUIRE(records.size() == 1);
    CHECK(findRecord<FieldEditRecord>(records, first) == nullptr);
    CHECK(findRecord<FieldEditRecord>(records, second) == nullptr);
    const FieldEditRecord* changed = findRecord<FieldEditRecord>(records, third);
    REQUIRE(changed != nullptr);
    CHECK(changed->component == TechEngine::componentTypeId<CameraPathKey>());
    CHECK(changed->field == KEY_TIME_FIELD);
    CHECK(changed->oldValue == FieldValue{7.0f});
    CHECK(edit.editRevision() > before);
}

TEST_CASE("distribute refuses a duration or speed that is not above zero, a dead path, and changes nothing with one key", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 5.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity dead = edit.addPath();
    REQUIRE(edit.scene.destroyEntity(dead));
    const Entity lone = edit.addPath();
    const Entity loneKey = edit.addKey(lone, 3.0f, Vec3(2.0f));
    const std::uint64_t before = edit.editRevision();

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 0.0f}.apply(edit.scene);
    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::Speed, -2.0f}.apply(edit.scene);
    DistributeCameraPathTimesCommand{edit.session, dead, CameraPathTiming::TotalDuration, 4.0f}.apply(edit.scene);
    DistributeCameraPathTimesCommand{edit.session, lone, CameraPathTiming::Speed, 1.0f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == 0.0f);
    CHECK(edit.timeOf(second) == 5.0f);
    CHECK(edit.timeOf(loneKey) == 3.0f);
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.editRevision() == before);
}

TEST_CASE("distribute by speed keeps the duration of a Step cut and of a turn in place", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity step = edit.addKey(path, 1.0f, Vec3(1.0f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    const Entity afterCut = edit.addKey(path, 4.0f, Vec3(5.0f, 0.0f, 0.0f));
    const Entity turned = edit.addKey(path, 5.0f, Vec3(5.0f, 0.0f, 0.0f));
    const Entity last = edit.addKey(path, 9.0f, Vec3(7.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::Speed, 0.5f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == Approx(0.0f).margin(MARGIN));
    CHECK(edit.timeOf(step) == Approx(2.0f).margin(MARGIN));
    CHECK(edit.timeOf(afterCut) == Approx(5.0f).margin(MARGIN));
    CHECK(edit.timeOf(turned) == Approx(6.0f).margin(MARGIN));
    CHECK(edit.timeOf(last) == Approx(10.0f).margin(MARGIN));
}

TEST_CASE("distribute by total duration gives the moving segments what the cuts and turns in place leave", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity step = edit.addKey(path, 1.0f, Vec3(1.0f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    const Entity afterCut = edit.addKey(path, 4.0f, Vec3(5.0f, 0.0f, 0.0f));
    const Entity turned = edit.addKey(path, 5.0f, Vec3(5.0f, 0.0f, 0.0f));
    const Entity last = edit.addKey(path, 9.0f, Vec3(7.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 10.0f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == Approx(0.0f).margin(MARGIN));
    CHECK(edit.timeOf(step) == Approx(2.0f).margin(MARGIN));
    CHECK(edit.timeOf(afterCut) == Approx(5.0f).margin(MARGIN));
    CHECK(edit.timeOf(turned) == Approx(6.0f).margin(MARGIN));
    CHECK(edit.timeOf(last) == Approx(10.0f).margin(MARGIN));
}

TEST_CASE("distribute keeps two keys at one time together, so their cut survives", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity beforeCut = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity afterCut = edit.addKey(path, 2.0f, Vec3(4.0f, 0.0f, 0.0f));
    const Entity last = edit.addKey(path, 5.0f, Vec3(5.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::Speed, 1.0f}.apply(edit.scene);

    CHECK(edit.timeOf(beforeCut) == Approx(1.0f).margin(MARGIN));
    CHECK(edit.timeOf(afterCut) == edit.timeOf(beforeCut));
    CHECK(edit.timeOf(last) == Approx(2.0f).margin(MARGIN));
}

TEST_CASE("distribute refuses a total too short for the cuts and turns in place, and a path that never moves", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Step);
    const Entity second = edit.addKey(path, 3.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 4.0f, Vec3(2.0f, 0.0f, 0.0f));
    const Entity still = edit.addPath();
    const Entity stillFirst = edit.addKey(still, 0.0f, Vec3(1.0f));
    const Entity stillSecond = edit.addKey(still, 2.0f, Vec3(1.0f));
    const std::uint64_t before = edit.editRevision();

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 3.0f}.apply(edit.scene);
    DistributeCameraPathTimesCommand{edit.session, still, CameraPathTiming::Speed, 1.0f}.apply(edit.scene);
    DistributeCameraPathTimesCommand{edit.session, still, CameraPathTiming::TotalDuration, 5.0f}.apply(edit.scene);

    CHECK(edit.timeOf(first) == 0.0f);
    CHECK(edit.timeOf(second) == 3.0f);
    CHECK(edit.timeOf(third) == 4.0f);
    CHECK(edit.timeOf(stillFirst) == 0.0f);
    CHECK(edit.timeOf(stillSecond) == 2.0f);
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.editRevision() == before);
}

TEST_CASE("a marker drag's release, a set field on time, moves the key in time order and records its old time", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));

    edit.setField(second, TechEngine::componentTypeId<CameraPathKey>(), KEY_TIME_FIELD, FieldValue{0.25f});

    const EditorSnapshot snapshot = edit.snapshot();
    REQUIRE(snapshot.cameraPaths.size() == 1);
    CHECK(keyEntitiesInTimeOrder(snapshot, 0) == std::vector<Entity>{second, first});
    const FieldEditRecord* record = findRecord<FieldEditRecord>(edit.session.getRecords(), second);
    REQUIRE(record != nullptr);
    CHECK(record->oldValue == FieldValue{2.0f});
}

TEST_CASE("the marker menu's set field on interpolation turns a key into a cut, and refuses a value of another type", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth);
    edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));

    edit.setField(first, TechEngine::componentTypeId<CameraPathKey>(), KEY_INTERPOLATION_FIELD, FieldValue{2.0f});
    CHECK(edit.scene.getComponent<CameraPathKey>(first).interpolation == CameraPathInterpolation::Smooth);

    edit.setField(first, TechEngine::componentTypeId<CameraPathKey>(), KEY_INTERPOLATION_FIELD, FieldValue{static_cast<std::uint8_t>(CameraPathInterpolation::Step)});
    CHECK(edit.scene.getComponent<CameraPathKey>(first).interpolation == CameraPathInterpolation::Step);
    const EditorSnapshot snapshot = edit.snapshot();
    REQUIRE(snapshot.cameraPaths.size() == 1);
    CHECK(snapshot.cameraPaths[0].evaluator.breaksAfter(0));
}

TEST_CASE("the entity picker sets a path's camera and a key's look-at target, and clearing them sends the empty entity", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity camera = edit.scene.createEntity();
    const Entity target = edit.scene.createEntity();

    edit.setField(path, TechEngine::componentTypeId<CameraPath>(), PATH_CAMERA_FIELD, FieldValue{camera});
    edit.setField(key, TechEngine::componentTypeId<CameraPathKey>(), KEY_LOOK_AT_TARGET_FIELD, FieldValue{target});
    CHECK(edit.scene.getComponent<CameraPath>(path).camera == camera);
    CHECK(edit.scene.getComponent<CameraPathKey>(key).lookAtTarget == target);
    const FieldEditRecord* record = findRecord<FieldEditRecord>(edit.session.getRecords(), key);
    REQUIRE(record != nullptr);
    CHECK(record->oldValue == FieldValue{Entity{}});

    edit.setField(key, TechEngine::componentTypeId<CameraPathKey>(), KEY_LOOK_AT_TARGET_FIELD, FieldValue{Entity{}});
    CHECK_FALSE(edit.scene.getComponent<CameraPathKey>(key).lookAtTarget.valid());
}
