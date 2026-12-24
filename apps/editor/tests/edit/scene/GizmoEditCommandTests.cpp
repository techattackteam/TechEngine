#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/scene/GizmoEditCommand.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::GizmoEditCommand;
using TechEngine::LocalTransformRecord;
using TechEngine::Mat4;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;
using TechEngineTests::EditTestScene;
using TechEngineTests::findRecord;

static constexpr std::uint64_t NO_GESTURE = 0;

static void setLocal(EditTestScene& edit, const Entity entity, const Vec3& position, const Vec3& degrees, const Vec3& scale = Vec3(1.0f)) {
    REQUIRE(edit.scene.getComponent<Transform>(entity).setLocal({position, Transform::fromEulerDegrees(degrees), scale}));
}

static Mat4 worldOf(const EditTestScene& edit, const Entity entity) {
    return edit.scene.getComponent<Transform>(entity).getWorldMatrix();
}

static Mat4 composeWorld(const Vec3& position, const Vec3& degrees, const Vec3& scale = Vec3(1.0f)) {
    return glm::translate(Mat4(1.0f), position) * glm::mat4_cast(Transform::fromEulerDegrees(degrees)) * glm::scale(Mat4(1.0f), scale);
}

static void applyGizmo(EditTestScene& edit, std::vector<Entity> entities, const Entity active, const Mat4& world, const std::uint64_t gesture = NO_GESTURE) {
    GizmoEditCommand command{edit.session, std::move(entities), active, world, gesture};
    command.apply(edit.scene);
}

static void checkVec3(const Vec3& actual, const Vec3& expected) {
    CHECK(actual.x == Catch::Approx(expected.x).margin(1e-4));
    CHECK(actual.y == Catch::Approx(expected.y).margin(1e-4));
    CHECK(actual.z == Catch::Approx(expected.z).margin(1e-4));
}

static void checkMatrix(const Mat4& actual, const Mat4& expected) {
    for (int column = 0; column < 4; column++) {
        for (int row = 0; row < 4; row++) {
            CHECK(actual[column][row] == Catch::Approx(expected[column][row]).margin(1e-4));
        }
    }
}

static void checkOldLocal(const LocalTransformRecord& record, const TransformValues& expected) {
    CHECK(record.oldLocal.position == expected.position);
    CHECK(record.oldLocal.rotation == expected.rotation);
    CHECK(record.oldLocal.scale == expected.scale);
}

TEST_CASE("a gizmo edit puts the active entity on the sent world matrix and records its old local values", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    setLocal(edit, entity, Vec3(1.0f, 2.0f, 3.0f), Vec3(0.0f, 30.0f, 0.0f));
    const TransformValues oldLocal = edit.scene.getComponent<Transform>(entity).getLocal();
    const EditorSnapshot before = edit.snapshot();
    const Mat4 target = composeWorld(Vec3(4.0f, -1.0f, 2.0f), Vec3(10.0f, 45.0f, 0.0f), Vec3(2.0f, 1.0f, 1.0f));

    applyGizmo(edit, {entity}, entity, target);

    checkMatrix(worldOf(edit, entity), target);
    REQUIRE(edit.session.getRecords().size() == 1);
    const LocalTransformRecord* record = findRecord<LocalTransformRecord>(edit.session.getRecords(), entity);
    REQUIRE(record != nullptr);
    checkOldLocal(*record, oldLocal);
    CHECK(edit.snapshot().editRevision > before.editRevision);
}

TEST_CASE("a gizmo drag on a child writes the local transform that puts it on the sent world matrix", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    setLocal(edit, parent, Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 90.0f), Vec3(2.0f));
    setLocal(edit, child, Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f));
    const Mat4 parentWorld = worldOf(edit, parent);
    const Mat4 target = composeWorld(Vec3(10.0f, 6.0f, 0.0f), Vec3(0.0f, 0.0f, 90.0f), Vec3(2.0f));

    applyGizmo(edit, {child}, child, target);

    // The parent turns its local X onto world Y and doubles it, so world y = 6 is local x = 3.
    const TransformValues& local = edit.scene.getComponent<Transform>(child).getLocal();
    checkVec3(local.position, Vec3(3.0f, 0.0f, 0.0f));
    checkVec3(local.scale, Vec3(1.0f));
    CHECK(std::abs(glm::dot(local.rotation, TechEngine::Quat(1.0f, 0.0f, 0.0f, 0.0f))) == Catch::Approx(1.0f).margin(1e-5));
    checkMatrix(worldOf(edit, child), target);
    checkMatrix(worldOf(edit, parent), parentWorld);
}

TEST_CASE("a gizmo drag of many frames leaves one record per entity, holding its value from before the drag", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity active = edit.createNamed("Active");
    const Entity other = edit.createNamed("Other");
    setLocal(edit, other, Vec3(5.0f, 0.0f, 0.0f), Vec3(0.0f));
    const TransformValues activeBefore = edit.scene.getComponent<Transform>(active).getLocal();
    const TransformValues otherBefore = edit.scene.getComponent<Transform>(other).getLocal();
    constexpr std::uint64_t drag = 1;

    for (int frame = 1; frame <= 10; frame++) {
        applyGizmo(edit, {active, other}, active, composeWorld(Vec3(0.1f * static_cast<float>(frame), 0.0f, 0.0f), Vec3(0.0f)), drag);
    }

    REQUIRE(edit.session.getRecords().size() == 2);
    const LocalTransformRecord* activeRecord = findRecord<LocalTransformRecord>(edit.session.getRecords(), active);
    const LocalTransformRecord* otherRecord = findRecord<LocalTransformRecord>(edit.session.getRecords(), other);
    REQUIRE(activeRecord != nullptr);
    REQUIRE(otherRecord != nullptr);
    checkOldLocal(*activeRecord, activeBefore);
    checkOldLocal(*otherRecord, otherBefore);
    REQUIRE(edit.session.getTransactions().size() == 1);
    CHECK(edit.session.getTransactions()[0].recordCount == 2);
}

TEST_CASE("the next gizmo drag starts its own records, from where the last drag left each entity", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    applyGizmo(edit, {entity}, entity, composeWorld(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f)), 1);
    applyGizmo(edit, {entity}, entity, composeWorld(Vec3(2.0f, 0.0f, 0.0f), Vec3(0.0f)), 1);
    const TransformValues afterFirstDrag = edit.scene.getComponent<Transform>(entity).getLocal();

    applyGizmo(edit, {entity}, entity, composeWorld(Vec3(3.0f, 0.0f, 0.0f), Vec3(0.0f)), 2);
    applyGizmo(edit, {entity}, entity, composeWorld(Vec3(4.0f, 0.0f, 0.0f), Vec3(0.0f)), 2);

    REQUIRE(edit.session.getRecords().size() == 2);
    const LocalTransformRecord* second = std::get_if<LocalTransformRecord>(&edit.session.getRecords()[1]);
    REQUIRE(second != nullptr);
    checkOldLocal(*second, afterFirstDrag);
    CHECK(edit.session.getTransactions().size() == 2);
}

TEST_CASE("gizmo edits with no gesture each leave their own record", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");

    applyGizmo(edit, {entity}, entity, composeWorld(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f)), NO_GESTURE);
    applyGizmo(edit, {entity}, entity, composeWorld(Vec3(2.0f, 0.0f, 0.0f), Vec3(0.0f)), NO_GESTURE);

    CHECK(edit.session.getRecords().size() == 2);
    CHECK(edit.session.getTransactions().size() == 2);
}

TEST_CASE("a gizmo edit moves every other selected entity by the change it makes to the active one", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity active = edit.createNamed("Active");
    const Entity other = edit.createNamed("Other");
    setLocal(edit, other, Vec3(5.0f, 0.0f, 0.0f), Vec3(0.0f));

    Mat4 target(1.0f);
    Vec3 expectedOther(0.0f);
    SECTION("a move") {
        target = composeWorld(Vec3(1.0f, 2.0f, 3.0f), Vec3(0.0f));
        expectedOther = Vec3(6.0f, 2.0f, 3.0f);
    }
    SECTION("a turn about the active entity, which the other one orbits") {
        target = composeWorld(Vec3(0.0f), Vec3(0.0f, 90.0f, 0.0f));
        expectedOther = Vec3(0.0f, 0.0f, -5.0f);
    }

    applyGizmo(edit, {active, other}, active, target);

    checkMatrix(worldOf(edit, active), target);
    checkVec3(edit.scene.getComponent<Transform>(other).getWorld().position, expectedOther);
    CHECK(findRecord<LocalTransformRecord>(edit.session.getRecords(), other) != nullptr);
}

TEST_CASE("a gizmo edit moves an active entity whose selected ancestor is the one sent", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity active = edit.createNamed("Active", parent);
    setLocal(edit, active, Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f));
    const TransformValues activeLocal = edit.scene.getComponent<Transform>(active).getLocal();
    const Mat4 target = composeWorld(Vec3(1.0f, 4.0f, 0.0f), Vec3(0.0f));

    applyGizmo(edit, {parent}, active, target);

    checkMatrix(worldOf(edit, active), target);
    checkVec3(edit.scene.getComponent<Transform>(parent).getWorld().position, Vec3(0.0f, 4.0f, 0.0f));
    CHECK(edit.scene.getComponent<Transform>(active).getLocal().position == activeLocal.position);
    REQUIRE(edit.session.getRecords().size() == 1);
    CHECK(findRecord<LocalTransformRecord>(edit.session.getRecords(), parent) != nullptr);
}

TEST_CASE("a gizmo edit with a dead active entity changes nothing and records nothing", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity live = edit.createNamed("Live");
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));
    const Mat4 liveWorld = worldOf(edit, live);
    const EditorSnapshot before = edit.snapshot();

    applyGizmo(edit, {live}, dead, composeWorld(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f)));

    CHECK(worldOf(edit, live) == liveWorld);
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.snapshot().editRevision == before.editRevision);
}

TEST_CASE("a gizmo edit to the matrix the entity already has records nothing and keeps the edit revision", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    setLocal(edit, entity, Vec3(1.0f, 2.0f, 3.0f), Vec3(0.0f, 30.0f, 0.0f));
    const EditorSnapshot before = edit.snapshot();

    applyGizmo(edit, {entity}, entity, worldOf(edit, entity));

    CHECK(edit.session.getRecords().empty());
    CHECK(edit.snapshot().editRevision == before.editRevision);
}

TEST_CASE("a gizmo edit skips a dead entity and still moves the rest", "[editor][edit][commands][gizmo]") {
    EditTestScene edit;
    const Entity active = edit.createNamed("Active");
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));
    const Mat4 target = composeWorld(Vec3(0.0f, 0.0f, 7.0f), Vec3(0.0f));

    applyGizmo(edit, {dead, active}, active, target);

    checkMatrix(worldOf(edit, active), target);
    CHECK(edit.session.getRecords().size() == 1);
}
