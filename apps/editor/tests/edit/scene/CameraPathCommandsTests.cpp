#include <TechEngine/base/diagnostics/Log.hpp>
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
#include <edit/scene/HierarchyCommands.hpp>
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
#include <variant>
#include <vector>

using Catch::Approx;
using TechEngine::AddCameraPathKeyCommand;
using TechEngine::AddComponentCommand;
using TechEngine::CameraPath;
using TechEngine::CameraPathEvaluator;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::CameraPathPreview;
using TechEngine::CameraPathSample;
using TechEngine::CameraPathTiming;
using TechEngine::ComponentRegistry;
using TechEngine::DestroyEntityCommand;
using TechEngine::DistributeCameraPathTimesCommand;
using TechEngine::EditorSnapshot;
using TechEngine::EditRecord;
using TechEngine::EditSession;
using TechEngine::Entity;
using TechEngine::EntityCreatedRecord;
using TechEngine::EntityDestroyedRecord;
using TechEngine::FieldEditRecord;
using TechEngine::FieldValue;
using TechEngine::LocalTransformRecord;
using TechEngine::Mat4;
using TechEngine::Quat;
using TechEngine::RemoveComponentCommand;
using TechEngine::RenameEntityCommand;
using TechEngine::ReparentEntityCommand;
using TechEngine::Scene;
using TechEngine::SetCameraPathPreviewCommand;
using TechEngine::SetCameraPathRampsCommand;
using TechEngine::SetFieldCommand;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::UpdateCameraPathKeyCommand;
using TechEngine::Vec3;
using TechEngineTests::EditTestScene;
using TechEngineTests::findRecord;
using TechEngineTests::rowFor;

static constexpr float MARGIN = 1e-4f;
// Positions in CameraPath's and CameraPathKey's visit.
static constexpr std::uint32_t PATH_CAMERA_FIELD = 3;
static constexpr std::uint32_t KEY_TIME_FIELD = 0;
static constexpr std::uint32_t KEY_INTERPOLATION_FIELD = 1;
static constexpr std::uint32_t KEY_FIELD_OF_VIEW_FIELD = 4;
static constexpr std::uint32_t KEY_EXPOSURE_FIELD = 5;
static constexpr std::uint32_t KEY_LOOK_AT_TARGET_FIELD = 6;

static ComponentRegistry& registerCameraPathEditComponents(ComponentRegistry& registry) {
    TechEngineTests::registerEditComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag, &CameraPath::orderKeys);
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

    std::string nameOf(const Entity entity) const {
        return scene.getComponent<TechEngine::Name>(entity).value;
    }

    std::vector<std::string> namesOf(const std::vector<Entity>& entities) const {
        std::vector<std::string> names;
        for (const Entity entity: entities) {
            names.push_back(nameOf(entity));
        }
        return names;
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

TEST_CASE("add key after the last key makes the path's last child and numbers the keys, at the pose's world position and rotation with its lens", "[editor][edit][commands][path]") {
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
    CHECK(edit.namesOf({existing, added}) == std::vector<std::string>{"Key #1", "Key #2"});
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
    CHECK(edit.session.getRecords().empty());
}

TEST_CASE("add key records only the key it created, not the keys it renamed", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity late = edit.addKey(path, 5.0f, Vec3(0.0f));
    CameraPath::orderKeys(edit.scene, path);
    const std::uint64_t before = edit.editRevision();

    AddCameraPathKeyCommand{edit.session, path, 1.0f, makePose(Vec3(3.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 35.0f, 12.0f)}.apply(edit.scene);

    const std::vector<Entity> children = edit.scene.getChildren(path);
    REQUIRE(children.size() == 2);
    REQUIRE(children[1] == late);
    CHECK(edit.nameOf(late) == "Key #2");
    REQUIRE(edit.session.getRecords().size() == 1);
    REQUIRE(std::holds_alternative<EntityCreatedRecord>(edit.session.getRecords()[0]));
    CHECK(std::get<EntityCreatedRecord>(edit.session.getRecords()[0]).entity == children[0]);
    CHECK(edit.session.getTransactions().size() == 1);
    CHECK(edit.editRevision() == before + 1);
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
    CHECK(edit.session.getRecords().empty());
}

TEST_CASE("update key records what it replaced, and only that, as one transaction", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath({Vec3(10.0f, 0.0f, 0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)});
    const Entity key = edit.addKey(path, 1.0f, Vec3(1.0f, 2.0f, 3.0f));
    edit.scene.getComponent<CameraPathKey>(key).exposure = 4.0f;
    const TransformValues oldLocal = edit.scene.getComponent<Transform>(key).getLocal();
    const TransformValues world = edit.scene.getComponent<Transform>(key).getWorld();
    const std::uint64_t before = edit.editRevision();

    SECTION("the pose and the whole lens") {
        UpdateCameraPathKeyCommand{edit.session, key, makePose(Vec3(-2.0f, 1.0f, 7.0f), world.rotation, 24.0f, 9.5f)}.apply(edit.scene);

        REQUIRE(edit.session.getRecords().size() == 3);
        const LocalTransformRecord* moved = findRecord<LocalTransformRecord>(edit.session.getRecords(), key);
        REQUIRE(moved != nullptr);
        CHECK(moved->oldLocal.position == oldLocal.position);
        CHECK(moved->oldLocal.rotation == oldLocal.rotation);
        CHECK(moved->oldLocal.scale == oldLocal.scale);
        std::vector<std::uint32_t> fields;
        for (const EditRecord& record: edit.session.getRecords()) {
            const FieldEditRecord* field = std::get_if<FieldEditRecord>(&record);
            if (field == nullptr) {
                continue;
            }
            CHECK(field->entity == key);
            CHECK(field->component == TechEngine::componentTypeId<CameraPathKey>());
            CHECK(field->oldValue == (field->field == KEY_FIELD_OF_VIEW_FIELD ? FieldValue{60.0f} : FieldValue{4.0f}));
            fields.push_back(field->field);
        }
        std::ranges::sort(fields);
        CHECK(fields == std::vector<std::uint32_t>{KEY_FIELD_OF_VIEW_FIELD, KEY_EXPOSURE_FIELD});
    }

    SECTION("the pose alone") {
        UpdateCameraPathKeyCommand{edit.session, key, makePose(Vec3(-2.0f, 1.0f, 7.0f), world.rotation, 60.0f, 4.0f)}.apply(edit.scene);

        REQUIRE(edit.session.getRecords().size() == 1);
        CHECK(findRecord<LocalTransformRecord>(edit.session.getRecords(), key) != nullptr);
    }

    SECTION("the exposure alone") {
        UpdateCameraPathKeyCommand{edit.session, key, makePose(world.position, world.rotation, 60.0f, 9.5f)}.apply(edit.scene);

        REQUIRE(edit.session.getRecords().size() == 1);
        const FieldEditRecord* field = findRecord<FieldEditRecord>(edit.session.getRecords(), key);
        REQUIRE(field != nullptr);
        CHECK(field->field == KEY_EXPOSURE_FIELD);
        CHECK(field->oldValue == FieldValue{4.0f});
    }

    CHECK(edit.session.getTransactions().size() == 1);
    CHECK(edit.editRevision() == before + 1);
}

TEST_CASE("update key records no move the scene refuses, and still records the lens", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 1.0f, Vec3(1.0f, 2.0f, 3.0f));
    edit.setField(path, TechEngine::componentTypeId<Transform>(), TechEngineTests::TRANSFORM_SCALE_X_FIELD, FieldValue{0.0f});
    REQUIRE(edit.scene.getComponent<Transform>(path).getLocal().scale.x == 0.0f);
    const TransformValues oldLocal = edit.scene.getComponent<Transform>(key).getLocal();
    const std::size_t recordsBefore = edit.session.getRecords().size();
    const std::size_t transactionsBefore = edit.session.getTransactions().size();
    const std::uint64_t before = edit.editRevision();
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SECTION("the pose alone changes nothing") {
        UpdateCameraPathKeyCommand{edit.session, key, makePose(Vec3(-2.0f, 1.0f, 7.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 0.0f)}.apply(edit.scene);

        CHECK(edit.session.getRecords().size() == recordsBefore);
        CHECK(edit.session.getTransactions().size() == transactionsBefore);
        CHECK(edit.editRevision() == before);
    }

    SECTION("the pose with a new exposure changes the exposure") {
        UpdateCameraPathKeyCommand{edit.session, key, makePose(Vec3(-2.0f, 1.0f, 7.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 9.5f)}.apply(edit.scene);

        CHECK(edit.scene.getComponent<CameraPathKey>(key).exposure == 9.5f);
        REQUIRE(edit.session.getRecords().size() == recordsBefore + 1);
        const FieldEditRecord* field = findRecord<FieldEditRecord>(edit.session.getRecords(), key);
        REQUIRE(field != nullptr);
        CHECK(field->field == KEY_EXPOSURE_FIELD);
        CHECK(edit.session.getTransactions().size() == transactionsBefore + 1);
        CHECK(edit.editRevision() == before + 1);
    }

    CHECK(findRecord<LocalTransformRecord>(edit.session.getRecords(), key) == nullptr);
    CHECK(edit.scene.getComponent<Transform>(key).getLocal().position == oldLocal.position);
    CHECK(logs.getMessages().size() == 1);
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

TEST_CASE("add key and capture before the first key make the new key the first child and number every key again", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const CameraPathSample pose = makePose(Vec3(5.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 0.0f);

    AddCameraPathKeyCommand{edit.session, path, 0.5f, pose}.apply(edit.scene);
    AddCameraPathKeyCommand{edit.session, path, 1.5f, pose}.apply(edit.scene);

    const std::vector<Entity> children = edit.scene.getChildren(path);
    REQUIRE(children.size() == 4);
    CHECK(children[1] == first);
    CHECK(children[3] == second);
    CHECK(edit.timeOf(children[0]) == 0.5f);
    CHECK(edit.timeOf(children[2]) == 1.5f);
    CHECK(edit.namesOf(children) == std::vector<std::string>{"Key #1", "Key #2", "Key #3", "Key #4"});
}

TEST_CASE("a time edit that passes another key swaps their sibling order and their numbers", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    AddCameraPathKeyCommand{edit.session, path, 1.0f, makePose(Vec3(0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 0.0f)}.apply(edit.scene);
    AddCameraPathKeyCommand{edit.session, path, 2.0f, makePose(Vec3(1.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 0.0f)}.apply(edit.scene);
    const std::vector<Entity> before = edit.scene.getChildren(path);
    REQUIRE(before.size() == 2);
    const Entity first = before[0];
    const Entity second = before[1];
    REQUIRE(edit.namesOf({first, second}) == std::vector<std::string>{"Key #1", "Key #2"});

    edit.setField(first, TechEngine::componentTypeId<CameraPathKey>(), KEY_TIME_FIELD, FieldValue{3.0f});

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{second, first});
    CHECK(edit.namesOf({second, first}) == std::vector<std::string>{"Key #1", "Key #2"});
    const FieldEditRecord* record = findRecord<FieldEditRecord>(edit.session.getRecords(), first);
    REQUIRE(record != nullptr);
    CHECK(record->oldValue == FieldValue{1.0f});
}

TEST_CASE("a time edit that stays between its neighbours keeps the order and the numbers", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 3.0f, Vec3(2.0f, 0.0f, 0.0f));
    TechEngine::CameraPath::orderKeys(edit.scene, path);

    edit.setField(second, TechEngine::componentTypeId<CameraPathKey>(), KEY_TIME_FIELD, FieldValue{2.5f});

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{first, second, third});
    CHECK(edit.namesOf({first, second, third}) == std::vector<std::string>{"Key #1", "Key #2", "Key #3"});
}

TEST_CASE("one time edit on keys of two paths orders each path", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity left = edit.addPath();
    const Entity leftFirst = edit.addKey(left, 1.0f, Vec3(0.0f));
    const Entity leftSecond = edit.addKey(left, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity right = edit.addPath();
    const Entity rightFirst = edit.addKey(right, 1.0f, Vec3(0.0f));
    const Entity rightSecond = edit.addKey(right, 2.0f, Vec3(1.0f, 0.0f, 0.0f));

    SetFieldCommand{edit.session, edit.registry, {leftFirst, rightFirst}, TechEngine::componentTypeId<CameraPathKey>(), KEY_TIME_FIELD, FieldValue{5.0f}}.apply(edit.scene);

    CHECK(edit.scene.getChildren(left) == std::vector<Entity>{leftSecond, leftFirst});
    CHECK(edit.scene.getChildren(right) == std::vector<Entity>{rightSecond, rightFirst});
    CHECK(edit.namesOf({leftSecond, leftFirst, rightSecond, rightFirst}) == std::vector<std::string>{"Key #1", "Key #2", "Key #1", "Key #2"});
}

TEST_CASE("a time edit on a key outside any camera path moves and renames nothing", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity holder = edit.scene.createEntity();
    const Entity late = edit.scene.createEntity();
    REQUIRE(edit.scene.setParent(late, holder, 0));
    edit.scene.addComponent<CameraPathKey>(late);
    const Entity lone = edit.scene.createEntity();
    edit.scene.addComponent<CameraPathKey>(lone);
    const Entity early = edit.scene.createEntity();
    REQUIRE(edit.scene.setParent(early, holder, 1));
    edit.scene.addComponent<CameraPathKey>(early);
    const std::uint64_t before = edit.editRevision();

    SetFieldCommand{edit.session, edit.registry, {late, lone}, TechEngine::componentTypeId<CameraPathKey>(), KEY_TIME_FIELD, FieldValue{4.0f}}.apply(edit.scene);

    CHECK(edit.timeOf(late) == 4.0f);
    CHECK(edit.timeOf(lone) == 4.0f);
    CHECK(edit.scene.getChildren(holder) == std::vector<Entity>{late, early});
    CHECK(edit.namesOf({late, lone, early}) == std::vector<std::string>{"Entity", "Entity", "Entity"});
    CHECK(edit.editRevision() > before);
}

TEST_CASE("distribute leaves the keys in time order among the path's children, numbered", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity third = edit.addKey(path, 7.0f, Vec3(3.0f, 0.0f, 0.0f));
    const Entity first = edit.addKey(path, 0.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 5.0f, Vec3(1.0f, 0.0f, 0.0f));

    DistributeCameraPathTimesCommand{edit.session, path, CameraPathTiming::TotalDuration, 3.0f}.apply(edit.scene);

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{first, second, third});
    CHECK(edit.namesOf({first, second, third}) == std::vector<std::string>{"Key #1", "Key #2", "Key #3"});
}

TEST_CASE("rename refuses a camera path key, says so, and renames the rest of the selection", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    AddCameraPathKeyCommand{edit.session, path, 1.0f, makePose(Vec3(0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), 60.0f, 0.0f)}.apply(edit.scene);
    const Entity key = edit.scene.getChildren(path)[0];
    const std::size_t recordsBefore = edit.session.getRecords().size();
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    RenameEntityCommand{edit.session, edit.registry, {key, path}, "Fly-through"}.apply(edit.scene);

    CHECK(edit.nameOf(key) == "Key #1");
    CHECK(edit.nameOf(path) == "Fly-through");
    CHECK(findRecord<TechEngine::RenameRecord>(edit.session.getRecords(), key) == nullptr);
    CHECK(edit.session.getRecords().size() == recordsBefore + 1);
    CHECK(logs.getMessages().size() == 1);
}

TEST_CASE("reparent refuses, whole, a move that holds a camera path key, and says so", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity other = edit.addPath();
    const Entity plain = edit.scene.createEntity();
    const EditorSnapshot before = edit.snapshot();
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SECTION("a reorder inside its path") {
        ReparentEntityCommand{edit.session, edit.registry, {second}, path, 0}.apply(edit.scene);
    }

    SECTION("a move to another path") {
        ReparentEntityCommand{edit.session, edit.registry, {first}, other, 0}.apply(edit.scene);
    }

    SECTION("a move to the root") {
        ReparentEntityCommand{edit.session, edit.registry, {first}, Entity{}, 0}.apply(edit.scene);
    }

    SECTION("a move of a plain entity together with a key") {
        ReparentEntityCommand{edit.session, edit.registry, {plain, first}, other, 0}.apply(edit.scene);
    }

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{first, second});
    CHECK(edit.scene.getChildren(other).empty());
    CHECK_FALSE(edit.scene.getParent(plain).valid());
    CHECK(edit.snapshot().editRevision == before.editRevision);
    CHECK_FALSE(logs.getMessages().empty());
}

TEST_CASE("reparent still moves a plain entity into a camera path, between its keys", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity plain = edit.scene.createEntity();

    ReparentEntityCommand{edit.session, edit.registry, {plain}, path, 1}.apply(edit.scene);

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{first, plain, second});
}

TEST_CASE("deleting a key numbers the keys left again", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 3.0f, Vec3(2.0f, 0.0f, 0.0f));
    TechEngine::CameraPath::orderKeys(edit.scene, path);

    DestroyEntityCommand{edit.session, edit.registry, {second}}.apply(edit.scene);

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{first, third});
    CHECK(edit.namesOf({first, third}) == std::vector<std::string>{"Key #1", "Key #2"});
}

TEST_CASE("deleting a key records its place and its look-at target, and nothing for the keys it renumbered", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 3.0f, Vec3(2.0f, 0.0f, 0.0f));
    CameraPath::orderKeys(edit.scene, path);
    edit.scene.getComponent<CameraPathKey>(second).lookAtTarget = first;

    DestroyEntityCommand{edit.session, edit.registry, {second}}.apply(edit.scene);

    CHECK(edit.nameOf(third) == "Key #2");
    REQUIRE(edit.session.getRecords().size() == 1);
    const EntityDestroyedRecord* destroyed = findRecord<EntityDestroyedRecord>(edit.session.getRecords(), second);
    REQUIRE(destroyed != nullptr);
    CHECK(destroyed->parent == path);
    CHECK(destroyed->position == 1);
    const auto key = std::ranges::find(destroyed->components, TechEngine::componentTypeId<CameraPathKey>(), &TechEngine::RemovedComponent::type);
    REQUIRE(key != destroyed->components.end());
    CHECK(key->references == std::vector<Entity>{first});
}

TEST_CASE("deleting a path together with one of its keys leaves nothing behind", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 1.0f, Vec3(0.0f));

    SECTION("the key first") {
        DestroyEntityCommand{edit.session, edit.registry, {key, path}}.apply(edit.scene);
    }

    SECTION("the path first") {
        DestroyEntityCommand{edit.session, edit.registry, {path, key}}.apply(edit.scene);
    }

    CHECK_FALSE(edit.scene.contains(path));
    CHECK_FALSE(edit.scene.contains(key));
    CHECK(edit.scene.getRoots().empty());
}

TEST_CASE("adding a CameraPathKey to a child of a path numbers it in time order", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity child = edit.scene.createEntity();
    REQUIRE(edit.scene.setParent(child, path, 1));

    AddComponentCommand{edit.session, edit.registry, {child}, TechEngine::componentTypeId<CameraPathKey>()}.apply(edit.scene);

    CHECK(edit.timeOf(child) == 0.0f);
    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{child, key});
    CHECK(edit.namesOf({child, key}) == std::vector<std::string>{"Key #1", "Key #2"});
}

TEST_CASE("removing a key's CameraPathKey numbers the keys left again, and the entity keeps its last name", "[editor][edit][commands][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity first = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity second = edit.addKey(path, 2.0f, Vec3(1.0f, 0.0f, 0.0f));
    const Entity third = edit.addKey(path, 3.0f, Vec3(2.0f, 0.0f, 0.0f));
    TechEngine::CameraPath::orderKeys(edit.scene, path);

    RemoveComponentCommand{edit.session, edit.registry, {first}, TechEngine::componentTypeId<CameraPathKey>()}.apply(edit.scene);

    CHECK(edit.scene.getChildren(path) == std::vector<Entity>{first, second, third});
    CHECK(edit.namesOf({first, second, third}) == std::vector<std::string>{"Key #1", "Key #1", "Key #2"});
}

TEST_CASE("a key's hierarchy row is ordered by its parent, and its path's and a plain entity's are not", "[editor][edit][snapshot][path][order]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 1.0f, Vec3(0.0f));
    const Entity plain = edit.scene.createEntity();
    REQUIRE(edit.scene.setParent(plain, path, 0));

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK(rowFor(snapshot, key).orderedByParent);
    CHECK_FALSE(rowFor(snapshot, path).orderedByParent);
    CHECK_FALSE(rowFor(snapshot, plain).orderedByParent);
}

TEST_CASE("setting a key's ramps is one edit that records each amount it changed, and setting the same ones is none", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 0.0f, Vec3(0.0f));
    const std::uint64_t before = edit.editRevision();

    SetCameraPathRampsCommand{edit.session, key, 0.25f, 0.5f}.apply(edit.scene);
    CHECK(edit.scene.getComponent<CameraPathKey>(key).speedUp == 0.25f);
    CHECK(edit.scene.getComponent<CameraPathKey>(key).slowDown == 0.5f);
    CHECK(edit.editRevision() == before + 1);
    REQUIRE(edit.session.getRecords().size() == 2);

    SetCameraPathRampsCommand{edit.session, key, 0.25f, 0.5f}.apply(edit.scene);
    CHECK(edit.editRevision() == before + 1);
    SetCameraPathRampsCommand{edit.session, key, 0.25f, 0.0f}.apply(edit.scene);
    CHECK(edit.editRevision() == before + 2);
    CHECK(edit.session.getRecords().size() == 3);
}

TEST_CASE("ramps out of range, or for an entity that is not a key, change nothing and warn", "[editor][edit][commands][path]") {
    CameraPathEditScene edit;
    const Entity path = edit.addPath();
    const Entity key = edit.addKey(path, 0.0f, Vec3(0.0f));
    const std::uint64_t before = edit.editRevision();
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SetCameraPathRampsCommand{edit.session, key, 1.5f, 0.0f}.apply(edit.scene);
    SetCameraPathRampsCommand{edit.session, key, 0.0f, -0.1f}.apply(edit.scene);
    SetCameraPathRampsCommand{edit.session, path, 0.5f, 0.0f}.apply(edit.scene);
    SetCameraPathRampsCommand{edit.session, Entity{}, 0.5f, 0.0f}.apply(edit.scene);
    CHECK(logs.getMessages().size() == 4);
    CHECK(edit.editRevision() == before);
    CHECK(edit.scene.getComponent<CameraPathKey>(key).speedUp == 0.0f);
}
