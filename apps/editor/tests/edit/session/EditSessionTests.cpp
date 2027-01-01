#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/testing/AssertCapture.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/session/EditTransaction.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

using TechEngine::ComponentRow;
using TechEngine::EditorSnapshot;
using TechEngine::EditSession;
using TechEngine::EditTransaction;
using TechEngine::Entity;
using TechEngine::FieldKind;
using TechEngine::FieldRow;
using TechEngine::FieldValue;
using TechEngine::HierarchyRow;
using TechEngine::Quat;
using TechEngine::RenameRecord;
using TechEngine::ResourceId;
using TechEngine::Transform;
using TechEngine::Vec3;
using TechEngineTests::AssertFired;
using TechEngineTests::componentRowFor;
using TechEngineTests::EditTestScene;
using TechEngineTests::FatalAssertGuard;
using TechEngineTests::findComponentRow;
using TechEngineTests::InspectedSample;
using TechEngineTests::rowFor;
using TechEngineTests::rowIndex;
using TechEngineTests::SAMPLE_ASSET_FIELD;
using TechEngineTests::SAMPLE_COUNT_FIELD;
using TechEngineTests::SAMPLE_ENABLED_FIELD;
using TechEngineTests::SAMPLE_FIELD_COUNT;
using TechEngineTests::SAMPLE_FLOAT_FIELD;
using TechEngineTests::SAMPLE_GROUP_FIELD;
using TechEngineTests::SAMPLE_INDICES_FIELD;
using TechEngineTests::SAMPLE_INT16_FIELD;
using TechEngineTests::SAMPLE_INT64_FIELD;
using TechEngineTests::SAMPLE_INT8_FIELD;
using TechEngineTests::SAMPLE_LABEL_FIELD;
using TechEngineTests::SAMPLE_LAYER_FIELD;
using TechEngineTests::SAMPLE_TARGET_FIELD;
using TechEngineTests::SAMPLE_TINT_FIELD;
using TechEngineTests::SAMPLE_UINT16_FIELD;
using TechEngineTests::SAMPLE_UINT32_FIELD;
using TechEngineTests::SAMPLE_UINT64_FIELD;
using TechEngineTests::SAMPLE_WEIGHT_FIELD;
using TechEngineTests::setEuler;
using TechEngineTests::TRANSFORM_FIELD_COUNT;

static constexpr ResourceId FIRST_ASSET_ID{0xA55E700000000001};
static constexpr ResourceId SECOND_ASSET_ID{0xA55E700000000002};

static void commitRename(EditSession& session, const Entity entity, const std::string_view oldName, const std::uint64_t gesture = 0) {
    session.beginTransaction(gesture);
    session.record(RenameRecord{entity, std::string(oldName)});
    session.commitTransaction();
}

static void checkTransaction(const EditTransaction& transaction, const std::size_t firstRecord, const std::size_t recordCount, const std::uint64_t gesture) {
    CHECK(transaction.firstRecord == firstRecord);
    CHECK(transaction.recordCount == recordCount);
    CHECK(transaction.gesture == gesture);
}

static void checkRow(const HierarchyRow& row, const Entity entity, const std::uint32_t depth, const std::string_view name, const std::size_t childCount) {
    CHECK(row.entity == entity);
    CHECK(row.depth == depth);
    CHECK(row.name == name);
    CHECK(row.childCount == childCount);
}

static void checkField(const ComponentRow& row, const std::uint32_t index, const std::string_view name, const FieldKind kind, const FieldValue& value) {
    const FieldRow& field = row.fields[index];
    CHECK(field.index == index);
    CHECK(field.name == name);
    CHECK(field.kind == kind);
    CHECK(field.value == value);
}

template<typename C>
static EditorSnapshot loneComponentSnapshot() {
    TechEngine::ComponentRegistry registry;
    registry.registerComponent<TechEngine::Hierarchy>();
    registry.registerComponent<Transform>();
    registry.registerComponent<TechEngine::Name>();
    registry.registerComponent<C>();
    TechEngine::Scene scene(registry);
    const Entity entity = scene.createEntity();
    scene.addComponent<C>(entity);
    TechEngine::EditSession session;
    session.setSelection({entity}, entity, 1);

    EditorSnapshot snapshot;
    session.buildSnapshot(scene, registry, snapshot);
    return snapshot;
}

TEST_CASE("an empty scene publishes no rows, no selection and equal revisions", "[editor][edit]") {
    EditTestScene edit;

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK(snapshot.hierarchy.empty());
    CHECK(snapshot.selection.empty());
    CHECK(snapshot.editRevision == snapshot.savedRevision);
}

TEST_CASE("the snapshot lists the hierarchy in tree order with depth, name and child count", "[editor][edit]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B", a);
    const Entity d = edit.createNamed("D", b);
    const Entity c = edit.createNamed("C", a);
    const Entity e = edit.createNamed("E");

    const EditorSnapshot snapshot = edit.snapshot();

    REQUIRE(snapshot.hierarchy.size() == 5);
    // Roots come in storage order, so only each root's own run of rows is checked.
    const std::size_t first = rowIndex(snapshot, a);
    REQUIRE(first + 3 < snapshot.hierarchy.size());
    checkRow(snapshot.hierarchy[first], a, 0, "A", 2);
    checkRow(snapshot.hierarchy[first + 1], b, 1, "B", 1);
    checkRow(snapshot.hierarchy[first + 2], d, 2, "D", 0);
    checkRow(snapshot.hierarchy[first + 3], c, 1, "C", 0);
    checkRow(rowFor(snapshot, e), e, 0, "E", 0);
}

TEST_CASE("the snapshot publishes names as they are, empty and repeated", "[editor][edit]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("Twin");
    const Entity second = edit.createNamed("Twin");
    const Entity unnamed = edit.createNamed("");
    const Entity untouched = edit.scene.createEntity();

    const EditorSnapshot snapshot = edit.snapshot();

    REQUIRE(snapshot.hierarchy.size() == 4);
    CHECK(rowFor(snapshot, first).name == "Twin");
    CHECK(rowFor(snapshot, second).name == "Twin");
    CHECK(rowFor(snapshot, unnamed).name.empty());
    CHECK(rowFor(snapshot, untouched).name == "Entity");
}

TEST_CASE("a chain of 1,000 nested entities publishes one row per depth, in order", "[editor][edit]") {
    EditTestScene edit;
    constexpr std::uint32_t CHAIN_LENGTH = 1000;
    std::vector<Entity> chain;
    chain.push_back(edit.createNamed("Link"));
    for (std::uint32_t i = 1; i < CHAIN_LENGTH; i++) {
        chain.push_back(edit.createNamed("Link", chain.back()));
    }

    const EditorSnapshot snapshot = edit.snapshot();

    REQUIRE(snapshot.hierarchy.size() == CHAIN_LENGTH);
    for (std::uint32_t i = 0; i < CHAIN_LENGTH; i++) {
        CHECK(snapshot.hierarchy[i].entity == chain[i]);
        CHECK(snapshot.hierarchy[i].depth == i);
        CHECK(snapshot.hierarchy[i].childCount == (i + 1 < CHAIN_LENGTH ? 1U : 0U));
    }
}

TEST_CASE("the snapshot carries the main camera's exposure, and says when the scene has no main camera", "[editor][edit]") {
    TechEngine::ComponentRegistry registry;
    registry.registerComponent<TechEngine::Hierarchy>();
    registry.registerComponent<Transform>();
    registry.registerComponent<TechEngine::Name>();
    registry.registerComponent<TechEngine::Camera>();
    TechEngine::Scene scene(registry);
    TechEngine::EditSession session;
    EditorSnapshot empty;
    EditorSnapshot withCamera;
    EditorSnapshot withoutMain;

    session.buildSnapshot(scene, registry, empty);
    const Entity camera = scene.createEntity();
    scene.addComponent<TechEngine::Camera>(camera);
    scene.getComponent<TechEngine::Camera>(camera).exposure = 12.5f;
    session.buildSnapshot(scene, registry, withCamera);
    scene.getComponent<TechEngine::Camera>(camera).main = false;
    session.buildSnapshot(scene, registry, withoutMain);

    CHECK_FALSE(empty.hasMainCamera);
    CHECK(withCamera.hasMainCamera);
    CHECK(withCamera.mainCameraExposure == 12.5f);
    CHECK_FALSE(withoutMain.hasMainCamera);
}

TEST_CASE("the snapshot carries the session's selection and both revisions", "[editor][edit]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const EditorSnapshot before = edit.snapshot();

    SECTION("a selection is published without a revision change") {
        const Entity b = edit.createNamed("B");
        edit.session.setSelection({a, b}, b, 7);

        const EditorSnapshot selected = edit.snapshot();

        CHECK(std::ranges::is_permutation(selected.selection, std::vector<Entity>{a, b}));
        CHECK(selected.active == b);
        CHECK(selected.selectionSequence == 7);
        CHECK(selected.editRevision == before.editRevision);
        CHECK(selected.savedRevision == before.savedRevision);
    }

    SECTION("a recorded scene change raises only the edit revision") {
        edit.session.recordSceneChange();

        const EditorSnapshot changed = edit.snapshot();

        CHECK(changed.editRevision > before.editRevision);
        CHECK(changed.savedRevision == before.savedRevision);
        CHECK(changed.editRevision != changed.savedRevision);
        CHECK(changed.selection.empty());
        CHECK_FALSE(changed.active.valid());
    }

    SECTION("an empty set clears the selection") {
        edit.session.setSelection({a}, a, 1);
        edit.session.setSelection({}, Entity{}, 2);

        const EditorSnapshot cleared = edit.snapshot();
        CHECK(cleared.selection.empty());
        CHECK_FALSE(cleared.active.valid());
        CHECK(cleared.selectionSequence == 2);
    }
}

TEST_CASE("a select replaces the set, and an older sequence never overwrites a newer one", "[editor][edit]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B");
    const Entity c = edit.createNamed("C");

    edit.session.setSelection({a, b}, a, 1);
    edit.session.setSelection({c}, c, 2);

    CHECK(std::ranges::equal(edit.session.getSelection(), std::vector<Entity>{c}));
    CHECK(edit.session.getActive() == c);
    CHECK(edit.session.getSelectionSequence() == 2);

    SECTION("an older sequence changes nothing") {
        edit.session.setSelection({a, b}, b, 1);

        CHECK(std::ranges::equal(edit.session.getSelection(), std::vector<Entity>{c}));
        CHECK(edit.session.getActive() == c);
        CHECK(edit.session.getSelectionSequence() == 2);
    }

    SECTION("a newer sequence replaces it, even after a gap") {
        edit.session.setSelection({a, b}, b, 9);

        CHECK(std::ranges::is_permutation(edit.session.getSelection(), std::vector<Entity>{a, b}));
        CHECK(edit.session.getActive() == b);
        CHECK(edit.session.getSelectionSequence() == 9);
    }
}

TEST_CASE("removing the dead from the selection keeps the live entities and the sequence", "[editor][edit]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B");
    const Entity c = edit.createNamed("C");
    edit.session.setSelection({a, b, c}, a, 4);

    SECTION("an entity that is not active") {
        REQUIRE(edit.scene.destroyEntity(b));
        edit.session.removeDeadFromSelection(edit.scene);

        CHECK(std::ranges::is_permutation(edit.session.getSelection(), std::vector<Entity>{a, c}));
        CHECK(edit.session.getActive() == a);
    }

    SECTION("every selected entity") {
        REQUIRE(edit.scene.destroyEntity(a));
        REQUIRE(edit.scene.destroyEntity(b));
        REQUIRE(edit.scene.destroyEntity(c));
        edit.session.removeDeadFromSelection(edit.scene);

        CHECK(edit.session.getSelection().empty());
        CHECK_FALSE(edit.session.getActive().valid());
    }

    CHECK(edit.session.getSelectionSequence() == 4);
}

TEST_CASE("a recorded save makes the revisions equal until the next scene change", "[editor][edit][save]") {
    EditTestScene edit;
    CHECK_FALSE(edit.snapshot().hasUnsavedEdits());

    edit.session.recordSceneChange();
    edit.session.recordSceneChange();
    const EditorSnapshot edited = edit.snapshot();
    REQUIRE(edited.hasUnsavedEdits());

    edit.session.recordSave();
    const EditorSnapshot saved = edit.snapshot();
    CHECK(saved.savedRevision == saved.editRevision);
    CHECK(saved.editRevision == edited.editRevision);
    CHECK_FALSE(saved.hasUnsavedEdits());

    SECTION("a later scene change marks the scene unsaved again") {
        edit.session.recordSceneChange();

        const EditorSnapshot changed = edit.snapshot();
        CHECK(changed.savedRevision == saved.savedRevision);
        CHECK(changed.hasUnsavedEdits());
    }

    SECTION("a second save with nothing changed keeps the revisions") {
        edit.session.recordSave();

        const EditorSnapshot again = edit.snapshot();
        CHECK(again.editRevision == saved.editRevision);
        CHECK(again.savedRevision == saved.savedRevision);
    }

    SECTION("a selection after the save leaves it clean") {
        edit.selectOnly(edit.createNamed("A"));

        CHECK_FALSE(edit.snapshot().hasUnsavedEdits());
    }
}

TEST_CASE("a snapshot is unsaved exactly while its revisions differ", "[editor][edit][save]") {
    EditorSnapshot snapshot;
    CHECK_FALSE(snapshot.hasUnsavedEdits());

    snapshot.editRevision = 3;
    snapshot.savedRevision = 2;
    CHECK(snapshot.hasUnsavedEdits());

    snapshot.savedRevision = 3;
    CHECK_FALSE(snapshot.hasUnsavedEdits());
}

TEST_CASE("a session has unsaved edits from a scene change until the next save", "[editor][edit][save]") {
    TechEngine::EditSession session;
    CHECK_FALSE(session.hasUnsavedEdits());

    session.recordSceneChange();
    session.recordSceneChange();
    CHECK(session.hasUnsavedEdits());

    session.recordSave();
    CHECK_FALSE(session.hasUnsavedEdits());

    session.recordSave();
    CHECK_FALSE(session.hasUnsavedEdits());

    session.recordSceneChange();
    CHECK(session.hasUnsavedEdits());
}

TEST_CASE("a session has no scene file until one is set, then holds the last one set", "[editor][edit][save]") {
    TechEngine::EditSession session;
    TechEngine::SceneFile file;
    file.path = "unchanged";
    CHECK_FALSE(session.getSceneFile(file));
    CHECK(file.path == "unchanged");

    session.setSceneFile({TechEngine::ResourceId{0x11}, "project://assets/common/First.tescene"});
    session.setSceneFile({TechEngine::ResourceId{0x22}, "project://assets/common/Second.tescene"});

    REQUIRE(session.getSceneFile(file));
    CHECK(file.id == TechEngine::ResourceId{0x22});
    CHECK(file.path == "project://assets/common/Second.tescene");
}

TEST_CASE("building into a snapshot that already holds rows replaces them", "[editor][edit]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    edit.createNamed("B", a);
    edit.selectOnly(a);
    EditorSnapshot snapshot;
    edit.session.buildSnapshot(edit.scene, edit.getRegistry(), snapshot);

    edit.session.buildSnapshot(edit.scene, edit.getRegistry(), snapshot);

    REQUIRE(snapshot.hierarchy.size() == 2);
    CHECK(rowFor(snapshot, a).childCount == 1);
    REQUIRE(snapshot.components.size() == 1);
    CHECK(snapshot.components[0].fields.size() == TRANSFORM_FIELD_COUNT);
    CHECK(snapshot.addable.size() == 1);
}

TEST_CASE("with no selection the snapshot lists no components", "[editor][edit]") {
    EditTestScene edit;
    edit.createNamed("A");

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK(snapshot.components.empty());
}

TEST_CASE("the selected entity's Transform is published as its ten local values in visit order", "[editor][edit]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("A");
    REQUIRE(edit.scene.getComponent<Transform>(entity).setLocal({Vec3(1.0f, 2.0f, 3.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(4.0f, 5.0f, 6.0f)}));
    edit.selectOnly(entity);

    const EditorSnapshot snapshot = edit.snapshot();

    const ComponentRow& transform = componentRowFor(snapshot, TechEngine::componentTypeId<Transform>());
    CHECK(transform.tag == Transform::tag);
    const std::vector<std::string> expectedNames{"position.x", "position.y", "position.z", "rotation.w", "rotation.x", "rotation.y", "rotation.z", "scale.x", "scale.y", "scale.z"};
    const std::vector<float> expectedValues{1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f, 4.0f, 5.0f, 6.0f};
    REQUIRE(transform.fields.size() == TRANSFORM_FIELD_COUNT);
    for (std::size_t i = 0; i < transform.fields.size(); i++) {
        const FieldRow& field = transform.fields[i];
        CHECK(field.index == i);
        CHECK(field.name == expectedNames[i]);
        CHECK(field.kind == FieldKind::Float);
        REQUIRE(std::holds_alternative<float>(field.value));
        CHECK(std::get<float>(field.value) == expectedValues[i]);
    }
}

TEST_CASE("the snapshot carries the active entity's world matrix, shear included, for the gizmo", "[editor][edit][gizmo]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    REQUIRE(edit.scene.getComponent<Transform>(parent).setLocal({Vec3(0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f, 2.0f, 1.0f)}));
    REQUIRE(edit.scene.getComponent<Transform>(child).setLocal({Vec3(1.0f, 0.0f, 0.0f), Transform::fromEulerDegrees(Vec3(0.0f, 0.0f, 45.0f)), Vec3(1.0f)}));
    edit.selectOnly(child);

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK(snapshot.world.matrix == edit.scene.getComponent<Transform>(child).getWorldMatrix());
}

TEST_CASE("Name and Hierarchy never appear among the selected entity's components", "[editor][edit]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    edit.selectOnly(child);

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<TechEngine::Name>()) == nullptr);
    CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<TechEngine::Hierarchy>()) == nullptr);
    CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<Transform>()) != nullptr);
}

TEST_CASE("Transform is published as not removable and any other component as removable", "[editor][edit]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("A");
    edit.scene.addComponent<InspectedSample>(entity);
    edit.selectOnly(entity);

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK_FALSE(componentRowFor(snapshot, TechEngine::componentTypeId<Transform>()).removable);
    CHECK(componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>()).removable);
}

TEST_CASE("the snapshot offers the registered types the selected entity lacks, never a built-in", "[editor][edit]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("A");
    edit.selectOnly(entity);

    SECTION("an entity without the sample is offered the sample alone") {
        const EditorSnapshot snapshot = edit.snapshot();

        REQUIRE(snapshot.addable.size() == 1);
        CHECK(snapshot.addable[0].type == TechEngine::componentTypeId<InspectedSample>());
        CHECK(snapshot.addable[0].tag == InspectedSample::tag);
    }

    SECTION("an entity that holds the sample is offered nothing") {
        edit.scene.addComponent<InspectedSample>(entity);

        CHECK(edit.snapshot().addable.empty());
    }
}

TEST_CASE("each field row holds its kind and the value the inspector shows", "[editor][edit]") {
    EditTestScene edit;
    const Entity target = edit.createNamed("Target");
    const Entity entity = edit.createNamed("Holder");
    edit.scene.addComponent<InspectedSample>(entity);
    InspectedSample& sample = edit.scene.getComponent<InspectedSample>(entity);
    sample.target = target;
    sample.asset.id = TechEngine::ResourceId{0xA55E7};
    edit.selectOnly(entity);

    const EditorSnapshot snapshot = edit.snapshot();

    const ComponentRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>());
    REQUIRE(row.fields.size() == SAMPLE_FIELD_COUNT);
    checkField(row, SAMPLE_ENABLED_FIELD, "enabled", FieldKind::Bool, FieldValue{true});
    checkField(row, SAMPLE_COUNT_FIELD, "count", FieldKind::Int32, FieldValue{std::int32_t{3}});
    checkField(row, SAMPLE_LAYER_FIELD, "layer", FieldKind::UInt8, FieldValue{std::uint8_t{1}});
    checkField(row, SAMPLE_WEIGHT_FIELD, "weight", FieldKind::Double, FieldValue{0.5});
    checkField(row, SAMPLE_LABEL_FIELD, "label", FieldKind::String, FieldValue{std::string("Sample")});
    checkField(row, SAMPLE_GROUP_FIELD, "group", FieldKind::StringId, FieldValue{TechEngine::StringId("Group").value()});
    checkField(row, SAMPLE_TARGET_FIELD, "target", FieldKind::Entity, FieldValue{target});
    CHECK(row.fields[SAMPLE_TARGET_FIELD].entityName == "Target");
    checkField(row, SAMPLE_ASSET_FIELD, "asset", FieldKind::Asset, FieldValue{TechEngine::ResourceId{0xA55E7}});
    checkField(row, SAMPLE_INDICES_FIELD, "indices", FieldKind::Bulk, FieldValue{std::uint64_t{3}});
    checkField(row, SAMPLE_FLOAT_FIELD, "floatField", FieldKind::Float, FieldValue{1.5f});
    checkField(row, SAMPLE_INT8_FIELD, "int8Field", FieldKind::Int8, FieldValue{std::int8_t{-8}});
    checkField(row, SAMPLE_INT16_FIELD, "int16Field", FieldKind::Int16, FieldValue{std::int16_t{-16}});
    checkField(row, SAMPLE_UINT16_FIELD, "uint16Field", FieldKind::UInt16, FieldValue{std::uint16_t{16}});
    checkField(row, SAMPLE_UINT32_FIELD, "uint32Field", FieldKind::UInt32, FieldValue{std::uint32_t{32}});
    checkField(row, SAMPLE_INT64_FIELD, "int64Field", FieldKind::Int64, FieldValue{std::int64_t{-64}});
    checkField(row, SAMPLE_UINT64_FIELD, "uint64Field", FieldKind::UInt64, FieldValue{std::uint64_t{64}});
    checkField(row, SAMPLE_TINT_FIELD, "tint", FieldKind::Vec3, FieldValue{Vec3(1.0f, 0.5f, 0.25f)});
}

TEST_CASE("a selected Camera is published as five editable fields in visit order", "[editor][edit]") {
    const EditorSnapshot snapshot = loneComponentSnapshot<TechEngine::Camera>();

    const ComponentRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<TechEngine::Camera>());
    CHECK(row.tag == TechEngine::Camera::tag);
    CHECK(row.removable);
    REQUIRE(row.fields.size() == 5);
    checkField(row, 0, "verticalFieldOfView", FieldKind::Float, FieldValue{60.0f});
    checkField(row, 1, "nearPlane", FieldKind::Float, FieldValue{0.1f});
    checkField(row, 2, "farPlane", FieldKind::Float, FieldValue{1000.0f});
    checkField(row, 3, "exposure", FieldKind::Float, FieldValue{0.0f});
    checkField(row, 4, "main", FieldKind::Bool, FieldValue{true});
}

TEST_CASE("a selected SpotLight is published as five editable fields in visit order, its colour as one", "[editor][edit]") {
    const EditorSnapshot snapshot = loneComponentSnapshot<TechEngine::SpotLight>();

    const ComponentRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<TechEngine::SpotLight>());
    CHECK(row.tag == TechEngine::SpotLight::tag);
    CHECK(row.removable);
    REQUIRE(row.fields.size() == 5);
    checkField(row, 0, "color", FieldKind::Vec3, FieldValue{Vec3(1.0f)});
    checkField(row, 1, "luminousPower", FieldKind::Float, FieldValue{800.0f});
    checkField(row, 2, "range", FieldKind::Float, FieldValue{10.0f});
    checkField(row, 3, "innerConeAngle", FieldKind::Float, FieldValue{0.0f});
    checkField(row, 4, "outerConeAngle", FieldKind::Float, FieldValue{45.0f});
    CHECK(row.fields[0].labels.color);
}

TEST_CASE("a field row is labelled by its display name, or else by its name in words", "[editor][edit][labels]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Holder");
    edit.scene.addComponent<InspectedSample>(entity);
    edit.selectOnly(entity);

    const EditorSnapshot snapshot = edit.snapshot();

    const ComponentRow& sample = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>());
    REQUIRE(sample.fields.size() == SAMPLE_FIELD_COUNT);
    CHECK(sample.fields[SAMPLE_WEIGHT_FIELD].label == "Mass (kg)");
    CHECK(sample.fields[SAMPLE_WEIGHT_FIELD].name == "weight");
    CHECK(sample.fields[SAMPLE_ENABLED_FIELD].label == "Enabled");
    CHECK(sample.fields[SAMPLE_FLOAT_FIELD].label == "Float Field");
    CHECK(sample.fields[SAMPLE_UINT64_FIELD].label == "Uint64 Field");

    const ComponentRow& transform = componentRowFor(snapshot, TechEngine::componentTypeId<Transform>());
    CHECK(transform.fields[0].name == "position.x");
    CHECK(transform.fields[0].label == "Position X");
}

TEST_CASE("a field row carries its field's labels, but never a pointer into the visit", "[editor][edit][labels]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Holder");
    edit.scene.addComponent<InspectedSample>(entity);
    edit.selectOnly(entity);

    const EditorSnapshot snapshot = edit.snapshot();

    const ComponentRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>());
    const FieldRow& count = row.fields[SAMPLE_COUNT_FIELD];
    CHECK(count.labels.min == 0.0f);
    CHECK(count.labels.max == 10.0f);
    CHECK(count.labels.speed == 0.5f);
    CHECK_FALSE(count.labels.color);
    CHECK(row.fields[SAMPLE_TINT_FIELD].labels.color);
    for (const FieldRow& field: row.fields) {
        CHECK(field.labels.displayName.empty());
        CHECK(field.labels.tooltip.empty());
    }
}

TEST_CASE("a field row carries its field's value names as its own copy, and a field without any has no options", "[editor][edit][labels]") {
    const EditorSnapshot snapshot = loneComponentSnapshot<TechEngine::CameraPathKey>();

    const ComponentRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<TechEngine::CameraPathKey>());
    const auto interpolation = std::ranges::find(row.fields, "interpolation", &FieldRow::name);
    REQUIRE(interpolation != row.fields.end());
    CHECK(interpolation->options == std::vector<std::string>{"Smooth", "Linear", "Step"});
    for (const FieldRow& field: row.fields) {
        INFO(field.name);
        CHECK(field.options.empty() == (field.name != "interpolation"));
        CHECK(field.labels.options.empty());
    }
}

TEST_CASE("an Entity field with no live target is published as the empty entity with an empty name", "[editor][edit]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Holder");
    edit.scene.addComponent<InspectedSample>(entity);
    edit.selectOnly(entity);

    SECTION("the empty entity") {
        const EditorSnapshot snapshot = edit.snapshot();

        const FieldRow& target = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>()).fields[SAMPLE_TARGET_FIELD];
        CHECK(target.kind == FieldKind::Entity);
        CHECK(target.value == FieldValue{Entity{}});
        CHECK(target.entityName.empty());
    }

    SECTION("a target that was destroyed") {
        const Entity target = edit.createNamed("Gone");
        edit.scene.getComponent<InspectedSample>(entity).target = target;
        REQUIRE(edit.scene.destroyEntity(target));

        const EditorSnapshot snapshot = edit.snapshot();

        const FieldRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>()).fields[SAMPLE_TARGET_FIELD];
        CHECK(row.value == FieldValue{Entity{}});
        CHECK(row.entityName.empty());
    }
}

TEST_CASE("two selected entities with different targets show a mixed Entity field, even when the targets share a name", "[editor][edit]") {
    EditTestScene edit;
    const Entity firstTarget = edit.createNamed("Twin");
    const Entity secondTarget = edit.createNamed("Twin");
    const Entity first = edit.createNamed("A");
    const Entity second = edit.createNamed("B");
    edit.scene.addComponent<InspectedSample>(first);
    edit.scene.addComponent<InspectedSample>(second);
    edit.scene.getComponent<InspectedSample>(first).target = firstTarget;
    edit.scene.getComponent<InspectedSample>(second).target = secondTarget;
    edit.select({first, second}, first);

    const EditorSnapshot snapshot = edit.snapshot();

    const FieldRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>()).fields[SAMPLE_TARGET_FIELD];
    CHECK(row.mixed);
    CHECK(row.value == FieldValue{firstTarget});
}

TEST_CASE("a selection whose entity is gone publishes no components and nothing to add", "[editor][edit]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("A");
    edit.selectOnly(entity);
    REQUIRE(edit.scene.destroyEntity(entity));

    const EditorSnapshot snapshot = edit.snapshot();

    CHECK(snapshot.components.empty());
    CHECK(snapshot.addable.empty());
}

TEST_CASE("with several selected the snapshot lists only the components they all have, and offers what one of them lacks", "[editor][edit]") {
    EditTestScene edit;
    const Entity holds = edit.createNamed("Holds");
    const Entity lacks = edit.createNamed("Lacks");
    edit.scene.addComponent<InspectedSample>(holds);
    edit.select({holds, lacks}, holds);

    SECTION("one of them lacks the sample") {
        const EditorSnapshot snapshot = edit.snapshot();

        CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<InspectedSample>()) == nullptr);
        CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<Transform>()) != nullptr);
        REQUIRE(snapshot.addable.size() == 1);
        CHECK(snapshot.addable[0].type == TechEngine::componentTypeId<InspectedSample>());
    }

    SECTION("the active entity is the one that lacks it") {
        edit.select({holds, lacks}, lacks);

        const EditorSnapshot snapshot = edit.snapshot();

        CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<InspectedSample>()) == nullptr);
        REQUIRE(snapshot.addable.size() == 1);
        CHECK(snapshot.addable[0].type == TechEngine::componentTypeId<InspectedSample>());
    }

    SECTION("both hold it") {
        edit.scene.addComponent<InspectedSample>(lacks);

        const EditorSnapshot snapshot = edit.snapshot();

        CHECK(findComponentRow(snapshot, TechEngine::componentTypeId<InspectedSample>()) != nullptr);
        CHECK(snapshot.addable.empty());
    }
}

TEST_CASE("a field row is mixed only when a value differs, and holds the active entity's value", "[editor][edit]") {
    EditTestScene edit;
    const Entity active = edit.createNamed("Active");
    const Entity second = edit.createNamed("Second");
    const Entity third = edit.createNamed("Third");
    REQUIRE(edit.scene.getComponent<Transform>(active).setLocal({Vec3(1.0f, 2.0f, 3.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)}));
    REQUIRE(edit.scene.getComponent<Transform>(second).setLocal({Vec3(1.0f, 5.0f, 3.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)}));
    REQUIRE(edit.scene.getComponent<Transform>(third).setLocal({Vec3(1.0f, 2.0f, 4.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)}));
    for (const Entity entity: {active, second, third}) {
        edit.scene.addComponent<InspectedSample>(entity);
    }
    edit.scene.getComponent<InspectedSample>(third).count = 9;

    SECTION("three selected, the active one not first") {
        edit.select({second, active, third}, active);

        const EditorSnapshot snapshot = edit.snapshot();

        const ComponentRow& transform = componentRowFor(snapshot, TechEngine::componentTypeId<Transform>());
        REQUIRE(transform.fields.size() == TRANSFORM_FIELD_COUNT);
        CHECK_FALSE(transform.fields[0].mixed);
        CHECK(transform.fields[1].mixed);
        CHECK(transform.fields[1].value == FieldValue{2.0f});
        CHECK(transform.fields[2].mixed);
        CHECK(transform.fields[2].value == FieldValue{3.0f});
        for (std::size_t i = 3; i < transform.fields.size(); i++) {
            CHECK_FALSE(transform.fields[i].mixed);
        }

        const ComponentRow& sample = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>());
        REQUIRE(sample.fields.size() == SAMPLE_FIELD_COUNT);
        for (const FieldRow& field: sample.fields) {
            CHECK(field.mixed == (field.index == SAMPLE_COUNT_FIELD));
        }
        CHECK(sample.fields[SAMPLE_COUNT_FIELD].value == FieldValue{std::int32_t{3}});
    }

    SECTION("one selected") {
        edit.selectOnly(second);

        const EditorSnapshot snapshot = edit.snapshot();

        for (const ComponentRow& component: snapshot.components) {
            for (const FieldRow& field: component.fields) {
                CHECK_FALSE(field.mixed);
            }
        }
    }
}

TEST_CASE("a rotation axis is mixed only when its angle differs beyond display precision", "[editor][edit]") {
    EditTestScene edit;
    const Entity active = edit.createNamed("Active");
    const Entity other = edit.createNamed("Other");
    setEuler(edit, active, Vec3(10.0f, 20.0f, 30.0f));
    edit.select({active, other}, active);

    SECTION("one axis differs") {
        setEuler(edit, other, Vec3(10.0f, 20.0f, 45.0f));

        CHECK(edit.snapshot().rotationAxesMixed == std::array<bool, 3>{false, false, true});
    }

    SECTION("every axis differs") {
        setEuler(edit, other, Vec3(-10.0f, -20.0f, -30.0f));

        CHECK(edit.snapshot().rotationAxesMixed == std::array<bool, 3>{true, true, true});
    }

    SECTION("an angle closer than the 0.01 the inspector shows") {
        setEuler(edit, other, Vec3(10.001f, 20.0f, 30.0f));

        CHECK(edit.snapshot().rotationAxesMixed == std::array<bool, 3>{false, false, false});
    }

    SECTION("180 and -180 degrees are the same angle") {
        setEuler(edit, active, Vec3(0.0f, 0.0f, 180.0f));
        setEuler(edit, other, Vec3(0.0f, 0.0f, -180.0f));

        CHECK(edit.snapshot().rotationAxesMixed == std::array<bool, 3>{false, false, false});
    }

    SECTION("one selected") {
        setEuler(edit, other, Vec3(-10.0f, -20.0f, -30.0f));
        edit.selectOnly(active);

        CHECK(edit.snapshot().rotationAxesMixed == std::array<bool, 3>{false, false, false});
    }

    SECTION("a rebuild for a selection that agrees clears the flags") {
        setEuler(edit, other, Vec3(-10.0f, -20.0f, -30.0f));
        EditorSnapshot snapshot;
        edit.session.buildSnapshot(edit.scene, edit.getRegistry(), snapshot);
        REQUIRE(snapshot.rotationAxesMixed == std::array<bool, 3>{true, true, true});
        setEuler(edit, other, Vec3(10.0f, 20.0f, 30.0f));

        edit.session.buildSnapshot(edit.scene, edit.getRegistry(), snapshot);

        CHECK(snapshot.rotationAxesMixed == std::array<bool, 3>{false, false, false});
    }
}

TEST_CASE("the snapshot publishes the active entity's world values and marks a world axis mixed only where it differs", "[editor][edit]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity active = edit.createNamed("Active", parent);
    const Entity other = edit.createNamed("Other");
    REQUIRE(edit.scene.getComponent<Transform>(parent).setLocal({Vec3(10.0f, 0.0f, 0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(2.0f)}));
    REQUIRE(edit.scene.getComponent<Transform>(active).setLocal({Vec3(1.0f, 0.0f, 0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)}));
    REQUIRE(edit.scene.getComponent<Transform>(other).setLocal({Vec3(12.0f, 5.0f, 0.0f), Transform::fromEulerDegrees(Vec3(0.0f, 0.0f, 30.0f)), Vec3(2.0f, 1.0f, 2.0f)}));

    SECTION("one selected") {
        edit.selectOnly(active);
        const EditorSnapshot snapshot = edit.snapshot();

        CHECK(snapshot.world.position == Vec3(12.0f, 0.0f, 0.0f));
        CHECK(snapshot.world.rotation == Quat(1.0f, 0.0f, 0.0f, 0.0f));
        CHECK(snapshot.world.scale == Vec3(2.0f));
        CHECK(snapshot.world.positionMixed == std::array<bool, 3>{false, false, false});
        CHECK(snapshot.world.rotationAxesMixed == std::array<bool, 3>{false, false, false});
        CHECK(snapshot.world.scaleMixed == std::array<bool, 3>{false, false, false});
    }

    SECTION("several selected") {
        edit.select({active, other}, active);
        const EditorSnapshot snapshot = edit.snapshot();

        CHECK(snapshot.world.position == Vec3(12.0f, 0.0f, 0.0f));
        CHECK(snapshot.world.positionMixed == std::array<bool, 3>{false, true, false});
        CHECK(snapshot.world.rotationAxesMixed == std::array<bool, 3>{false, false, true});
        CHECK(snapshot.world.scaleMixed == std::array<bool, 3>{false, true, false});
        CHECK(snapshot.rotationAxesMixed == std::array<bool, 3>{false, false, true});
    }

    SECTION("no selection") {
        edit.select({}, Entity());

        CHECK(edit.snapshot().world.position == Vec3(0.0f));
    }
}

TEST_CASE("a field row carries its tooltip as its own copy, and a field without one has an empty tooltip", "[editor][edit][labels]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Holder");
    edit.scene.addComponent<InspectedSample>(entity);
    edit.selectOnly(entity);

    const EditorSnapshot snapshot = edit.snapshot();

    const ComponentRow& row = componentRowFor(snapshot, TechEngine::componentTypeId<InspectedSample>());
    REQUIRE(row.fields.size() == SAMPLE_FIELD_COUNT);
    for (const FieldRow& field: row.fields) {
        INFO(field.name);
        CHECK(field.tooltip == (field.index == SAMPLE_WEIGHT_FIELD ? "Kilograms." : ""));
    }
}

TEST_CASE("a scene switch clears the selection, the records and the previews, and leaves no unsaved edit", "[editor][edit][open]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Selected");
    edit.selectOnly(entity);
    commitRename(edit.session, entity, "Before", 7);
    edit.session.markAssetUnsaved(FIRST_ASSET_ID);
    edit.session.setCameraPathPreview(TechEngine::CameraPathPreview{.active = true, .path = entity, .time = 2.0f});
    TechEngine::DeletePreview preview;
    preview.sequence = 3;
    preview.paths = {"project://assets/client/Old.temesh"};
    edit.session.setDeletePreview(std::move(preview));
    edit.session.recordSceneChange();
    edit.session.recordSceneChange();
    const EditorSnapshot before = edit.snapshot();
    REQUIRE(before.hasUnsavedEdits());
    const TechEngine::SceneFile file{TechEngine::ResourceId{0x5C}, "project://Next.tescene"};

    edit.session.switchScene(file);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selection.empty());
    CHECK_FALSE(after.active.valid());
    CHECK(after.selectionSequence == before.selectionSequence);
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.session.getTransactions().empty());
    CHECK(edit.session.getUnsavedAssets() == std::unordered_set<ResourceId>{FIRST_ASSET_ID});
    CHECK_FALSE(edit.session.getCameraPathPreview().active);
    CHECK(after.deletePreview.paths.empty());
    CHECK(after.editRevision > before.editRevision);
    CHECK(after.savedRevision == after.editRevision);
    CHECK_FALSE(after.hasUnsavedEdits());
    CHECK(after.sceneRevision == before.sceneRevision + 1);
    CHECK(after.openScene.id == file.id);
    CHECK(after.openScene.path == file.path);

    SECTION("a record in the old gesture is kept again for an entity it already held") {
        commitRename(edit.session, entity, "After", 7);

        CHECK(edit.session.getRecords().size() == 1);
        CHECK(edit.session.getTransactions().size() == 1);
    }
}

TEST_CASE("a commit groups the records since its begin into one transaction, and the next commit starts another", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity second = edit.createNamed("Second");

    edit.session.beginTransaction();
    edit.session.record(RenameRecord{first, "A"});
    edit.session.record(RenameRecord{second, "B"});
    edit.session.commitTransaction();
    commitRename(edit.session, first, "C");

    CHECK(edit.session.getRecords().size() == 3);
    REQUIRE(edit.session.getTransactions().size() == 2);
    checkTransaction(edit.session.getTransactions()[0], 0, 2, 0);
    checkTransaction(edit.session.getTransactions()[1], 2, 1, 0);
}

TEST_CASE("a rollback discards its own records only, and the next transaction starts where it did", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    commitRename(edit.session, entity, "Kept");

    edit.session.beginTransaction();
    edit.session.record(RenameRecord{entity, "Discarded"});
    edit.session.record(RenameRecord{entity, "Discarded too"});
    edit.session.rollbackTransaction();

    REQUIRE(edit.session.getRecords().size() == 1);
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[0]).oldName == "Kept");
    CHECK(edit.session.getTransactions().size() == 1);

    commitRename(edit.session, entity, "Next");
    REQUIRE(edit.session.getRecords().size() == 2);
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[1]).oldName == "Next");
    REQUIRE(edit.session.getTransactions().size() == 2);
    checkTransaction(edit.session.getTransactions()[1], 1, 1, 0);
}

TEST_CASE("a transaction with no records leaves nothing behind", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");

    edit.session.beginTransaction();
    edit.session.commitTransaction();
    edit.session.beginTransaction(4);
    edit.session.commitTransaction();
    edit.session.beginTransaction();
    edit.session.rollbackTransaction();
    CHECK(edit.session.getTransactions().empty());

    commitRename(edit.session, entity, "First");
    REQUIRE(edit.session.getTransactions().size() == 1);
    checkTransaction(edit.session.getTransactions()[0], 0, 1, 0);
}

TEST_CASE("the frames of one gesture are one transaction, which grows when a later frame reaches another entity", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity second = edit.createNamed("Second");

    commitRename(edit.session, first, "First before", 1);
    commitRename(edit.session, first, "First during", 1);
    commitRename(edit.session, second, "Second before", 1);
    commitRename(edit.session, first, "First after", 2);

    REQUIRE(edit.session.getRecords().size() == 3);
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[0]).oldName == "First before");
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[1]).oldName == "Second before");
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[2]).oldName == "First after");
    REQUIRE(edit.session.getTransactions().size() == 2);
    checkTransaction(edit.session.getTransactions()[0], 0, 2, 1);
    checkTransaction(edit.session.getTransactions()[1], 2, 1, 2);
}

TEST_CASE("a rolled back frame of a gesture keeps the earlier frames, and the next frame records its entity again", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity second = edit.createNamed("Second");
    commitRename(edit.session, first, "First before", 3);

    edit.session.beginTransaction(3);
    edit.session.record(RenameRecord{first, "First during"});
    edit.session.record(RenameRecord{second, "Discarded"});
    edit.session.rollbackTransaction();
    REQUIRE(edit.session.getRecords().size() == 1);
    commitRename(edit.session, second, "Second before", 3);
    commitRename(edit.session, first, "First later", 3);

    REQUIRE(edit.session.getRecords().size() == 2);
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[0]).oldName == "First before");
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[1]).oldName == "Second before");
    REQUIRE(edit.session.getTransactions().size() == 1);
    checkTransaction(edit.session.getTransactions()[0], 0, 2, 3);
}

TEST_CASE("an asset edit is recorded by its resource id", "[editor][edit][transaction]") {
    EditSession session;

    session.beginTransaction();
    session.record(TechEngine::AssetFieldEditRecord{FIRST_ASSET_ID, 2, FieldValue{0.5f}});
    session.commitTransaction();

    REQUIRE(session.getRecords().size() == 1);
    const TechEngine::AssetFieldEditRecord* record = std::get_if<TechEngine::AssetFieldEditRecord>(&session.getRecords()[0]);
    REQUIRE(record != nullptr);
    CHECK(record->asset == FIRST_ASSET_ID);
    CHECK(record->field == 2);
    CHECK(record->oldValue == FieldValue{0.5f});
    REQUIRE(session.getTransactions().size() == 1);
    checkTransaction(session.getTransactions()[0], 0, 1, 0);
}

TEST_CASE("a transaction used out of order stops on a check", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    const FatalAssertGuard guard;

    SECTION("a record with none open") {
        CHECK_THROWS_AS(edit.session.record(RenameRecord{entity, "A"}), AssertFired);
    }

    SECTION("a commit with none open") {
        CHECK_THROWS_AS(edit.session.commitTransaction(), AssertFired);
    }

    SECTION("a rollback with none open") {
        CHECK_THROWS_AS(edit.session.rollbackTransaction(), AssertFired);
    }

    SECTION("a record after the commit") {
        commitRename(edit.session, entity, "A");
        CHECK_THROWS_AS(edit.session.record(RenameRecord{entity, "B"}), AssertFired);
    }

    SECTION("a second begin") {
        edit.session.beginTransaction();
        CHECK_THROWS_AS(edit.session.beginTransaction(), AssertFired);
    }
}

TEST_CASE("the frames of an asset gesture keep each asset's first record, and a rolled back frame lets the next one record", "[editor][edit][transaction]") {
    EditSession session;
    const auto commitEdit = [&session](const ResourceId asset, const float oldValue) {
        session.beginTransaction(6);
        session.record(TechEngine::AssetFieldEditRecord{asset, 2, FieldValue{oldValue}});
        session.commitTransaction();
    };

    commitEdit(FIRST_ASSET_ID, 0.5f);
    commitEdit(FIRST_ASSET_ID, 0.25f);
    session.beginTransaction(6);
    session.record(TechEngine::AssetFieldEditRecord{SECOND_ASSET_ID, 2, FieldValue{0.0f}});
    session.rollbackTransaction();
    commitEdit(SECOND_ASSET_ID, 1.0f);

    REQUIRE(session.getRecords().size() == 2);
    const TechEngine::AssetFieldEditRecord& first = std::get<TechEngine::AssetFieldEditRecord>(session.getRecords()[0]);
    CHECK(first.asset == FIRST_ASSET_ID);
    CHECK(first.oldValue == FieldValue{0.5f});
    const TechEngine::AssetFieldEditRecord& second = std::get<TechEngine::AssetFieldEditRecord>(session.getRecords()[1]);
    CHECK(second.asset == SECOND_ASSET_ID);
    CHECK(second.oldValue == FieldValue{1.0f});
    REQUIRE(session.getTransactions().size() == 1);
    checkTransaction(session.getTransactions()[0], 0, 2, 6);
}

TEST_CASE("one selection holds entities or assets, whichever was selected last", "[editor][edit][assets]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("A");

    edit.session.setSelection({entity}, entity, 1);
    edit.session.setAssetSelection({FIRST_ASSET_ID, SECOND_ASSET_ID}, 2);
    const EditorSnapshot assets = edit.snapshot();
    CHECK(assets.selectedAssets == std::vector<ResourceId>{FIRST_ASSET_ID, SECOND_ASSET_ID});
    CHECK(assets.selection.empty());
    CHECK_FALSE(assets.active.valid());
    CHECK(assets.components.empty());
    CHECK(assets.selectionSequence == 2);

    SECTION("an entity selection clears the assets") {
        edit.session.setSelection({entity}, entity, 3);

        CHECK(edit.snapshot().selectedAssets.empty());
        CHECK(edit.snapshot().active == entity);
    }

    SECTION("an entity selection older than the assets changes nothing") {
        edit.session.setSelection({entity}, entity, 1);

        CHECK(edit.snapshot().selectedAssets.size() == 2);
        CHECK(edit.snapshot().selection.empty());
    }

    SECTION("an asset selection older than the last entity one changes nothing") {
        edit.session.setSelection({entity}, entity, 5);
        edit.session.setAssetSelection({FIRST_ASSET_ID}, 4);

        CHECK(edit.snapshot().selectedAssets.empty());
        CHECK(edit.snapshot().active == entity);
        CHECK(edit.snapshot().selectionSequence == 5);
    }

    SECTION("an empty asset selection leaves nothing selected") {
        edit.session.setAssetSelection({}, 3);

        CHECK(edit.snapshot().selectedAssets.empty());
        CHECK(edit.snapshot().selection.empty());
        CHECK(edit.snapshot().selectionSequence == 3);
    }
}

TEST_CASE("a removed asset is neither unsaved nor selected, and the others stay both", "[editor][edit][assets]") {
    EditSession session;
    session.setAssetSelection({FIRST_ASSET_ID, SECOND_ASSET_ID}, 1);
    session.markAssetUnsaved(FIRST_ASSET_ID);
    session.markAssetUnsaved(SECOND_ASSET_ID);

    session.removeAsset(FIRST_ASSET_ID);
    session.removeAsset(FIRST_ASSET_ID);

    CHECK(session.getUnsavedAssets() == std::unordered_set<ResourceId>{SECOND_ASSET_ID});
    REQUIRE(session.getSelectedAssets().size() == 1);
    CHECK(session.getSelectedAssets()[0] == SECOND_ASSET_ID);
}

TEST_CASE("an unsaved asset counts as an unsaved change, but not as an edit of the scene", "[editor][edit][save]") {
    EditTestScene edit;
    CHECK_FALSE(edit.snapshot().hasUnsavedChanges());

    edit.session.markAssetUnsaved(FIRST_ASSET_ID);
    CHECK(edit.snapshot().hasUnsavedChanges());
    CHECK_FALSE(edit.snapshot().hasUnsavedEdits());

    edit.session.recordAssetSave(FIRST_ASSET_ID);
    CHECK_FALSE(edit.snapshot().hasUnsavedChanges());

    edit.session.recordSceneChange();
    CHECK(edit.snapshot().hasUnsavedChanges());
}

TEST_CASE("an asset stays unsaved until its own save, whatever the scene does", "[editor][edit][save]") {
    EditSession session;

    session.markAssetUnsaved(FIRST_ASSET_ID);
    session.markAssetUnsaved(FIRST_ASSET_ID);
    session.markAssetUnsaved(SECOND_ASSET_ID);
    CHECK(session.getUnsavedAssets() == std::unordered_set<ResourceId>{FIRST_ASSET_ID, SECOND_ASSET_ID});
    CHECK_FALSE(session.hasUnsavedEdits());

    session.recordSceneChange();
    session.recordSave();
    CHECK(session.getUnsavedAssets().size() == 2);

    session.recordSceneChange();
    session.recordAssetSave(FIRST_ASSET_ID);
    CHECK(session.getUnsavedAssets() == std::unordered_set<ResourceId>{SECOND_ASSET_ID});
    CHECK(session.hasUnsavedEdits());

    session.recordAssetSave(FIRST_ASSET_ID);
    CHECK(session.getUnsavedAssets() == std::unordered_set<ResourceId>{SECOND_ASSET_ID});
    session.markAssetUnsaved(FIRST_ASSET_ID);
    CHECK(session.getUnsavedAssets().size() == 2);
}
