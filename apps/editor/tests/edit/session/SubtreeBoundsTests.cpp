#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/mesh/Bounds.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/scene/AssetEditHarness.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using TechEngine::AssetRef;
using TechEngine::Bounds;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::Mesh;
using TechEngine::MeshRenderer;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;
using TechEngineTests::AssetEditHarness;
using TechEngineTests::EDIT_MESH_ID;
using TechEngineTests::EDIT_SECOND_MESH_ID;
using TechEngineTests::EDIT_UNKNOWN_ID;

// The harness's meshes are one triangle: x and y from -0.5 to 0.5, z at 0.
static void place(AssetEditHarness& edit, const Entity entity, const Vec3& position, const Vec3& scale = Vec3(1.0f), const Vec3& degrees = Vec3(0.0f)) {
    REQUIRE(edit.scene.getComponent<Transform>(entity).setLocal(TransformValues{position, Transform::fromEulerDegrees(degrees), scale}));
}

static void setParent(AssetEditHarness& edit, const Entity child, const Entity parent) {
    REQUIRE(edit.scene.setParent(child, parent, edit.scene.getChildren(parent).size()));
}

static void checkBounds(const Bounds& actual, const Vec3& min, const Vec3& max) {
    for (int axis = 0; axis < 3; axis++) {
        CHECK(actual.min[axis] == Approx(min[axis]).margin(0.0001));
        CHECK(actual.max[axis] == Approx(max[axis]).margin(0.0001));
    }
}

TEST_CASE("the snapshot's bounds are the active entity's mesh, moved by its world transform", "[editor][edit][bounds]") {
    AssetEditHarness edit;
    const Entity entity = edit.createHoldingMesh("Crate", EDIT_MESH_ID);
    edit.selectOnly(entity);

    SECTION("moved and scaled") {
        place(edit, entity, Vec3(10.0f, 20.0f, 30.0f), Vec3(4.0f, 2.0f, 1.0f));
        checkBounds(edit.snapshot().subtreeBounds, Vec3(8.0f, 19.0f, 30.0f), Vec3(12.0f, 21.0f, 30.0f));
    }

    SECTION("turned a quarter about Y, so its width runs along Z") {
        place(edit, entity, Vec3(10.0f, 0.0f, 0.0f), Vec3(1.0f), Vec3(0.0f, 90.0f, 0.0f));
        checkBounds(edit.snapshot().subtreeBounds, Vec3(10.0f, -0.5f, -0.5f), Vec3(10.0f, 0.5f, 0.5f));
    }

    SECTION("under a parent that is moved and scaled") {
        const Entity parent = edit.scene.createEntity();
        setParent(edit, entity, parent);
        place(edit, parent, Vec3(100.0f, 0.0f, 0.0f), Vec3(2.0f));
        place(edit, entity, Vec3(5.0f, 0.0f, 0.0f));
        checkBounds(edit.snapshot().subtreeBounds, Vec3(109.0f, -1.0f, 0.0f), Vec3(111.0f, 1.0f, 0.0f));
    }
}

TEST_CASE("a parent with no mesh takes the bounds of every mesh under it, and of nothing beside it", "[editor][edit][bounds]") {
    AssetEditHarness edit;
    const Entity before = edit.createHoldingMesh("Before", EDIT_MESH_ID);
    const Entity root = edit.scene.createEntity();
    const Entity child = edit.createHoldingMesh("Child", EDIT_MESH_ID);
    const Entity group = edit.scene.createEntity();
    const Entity grandchild = edit.createHoldingMesh("Grandchild", EDIT_SECOND_MESH_ID);
    const Entity after = edit.createHoldingMesh("After", EDIT_MESH_ID);
    setParent(edit, child, root);
    setParent(edit, group, root);
    setParent(edit, grandchild, group);
    place(edit, before, Vec3(-500.0f, 0.0f, 0.0f));
    place(edit, child, Vec3(-10.0f, 0.0f, 0.0f));
    place(edit, group, Vec3(0.0f, 8.0f, 0.0f));
    place(edit, grandchild, Vec3(20.0f, 0.0f, 5.0f));
    place(edit, after, Vec3(500.0f, 0.0f, 0.0f));

    edit.selectOnly(root);
    checkBounds(edit.snapshot().subtreeBounds, Vec3(-10.5f, -0.5f, 0.0f), Vec3(20.5f, 8.5f, 5.0f));

    edit.selectOnly(group);
    checkBounds(edit.snapshot().subtreeBounds, Vec3(19.5f, 7.5f, 5.0f), Vec3(20.5f, 8.5f, 5.0f));

    edit.selectOnly(child);
    checkBounds(edit.snapshot().subtreeBounds, Vec3(-10.5f, -0.5f, 0.0f), Vec3(-9.5f, 0.5f, 0.0f));
}

TEST_CASE("a mesh that is not loaded adds nothing to the bounds", "[editor][edit][bounds]") {
    AssetEditHarness edit;
    const Entity root = edit.scene.createEntity();
    const Entity none = edit.createWithMeshRenderer("None");
    const Entity missing = edit.createWithMeshRenderer("Missing");
    edit.scene.getComponent<MeshRenderer>(missing).mesh = AssetRef<Mesh>{EDIT_UNKNOWN_ID, {}};
    setParent(edit, none, root);
    setParent(edit, missing, root);
    edit.selectOnly(root);
    CHECK(edit.snapshot().subtreeBounds.isEmpty());

    const Entity loaded = edit.createHoldingMesh("Loaded", EDIT_MESH_ID);
    setParent(edit, loaded, root);
    place(edit, loaded, Vec3(7.0f, 0.0f, 0.0f));
    checkBounds(edit.snapshot().subtreeBounds, Vec3(6.5f, -0.5f, 0.0f), Vec3(7.5f, 0.5f, 0.0f));
}

TEST_CASE("the bounds are empty with no selection, and a reused snapshot does not keep the old ones", "[editor][edit][bounds]") {
    AssetEditHarness edit;
    const Entity entity = edit.createHoldingMesh("Crate", EDIT_MESH_ID);
    edit.selectOnly(entity);
    EditorSnapshot snapshot = edit.snapshot();
    REQUIRE_FALSE(snapshot.subtreeBounds.isEmpty());

    SECTION("the selection is cleared") {
        edit.selectOnly(Entity{});
    }

    SECTION("the selected entity is destroyed") {
        REQUIRE(edit.scene.destroyEntity(entity));
    }

    edit.session.buildSnapshot(edit.scene, edit.getRegistry(), snapshot);
    edit.session.collectSubtreeBounds(edit.scene, edit.cache, snapshot);
    CHECK(snapshot.subtreeBounds.isEmpty());
}

TEST_CASE("a scene that never registered MeshRenderer has no bounds", "[editor][edit][bounds]") {
    TechEngineTests::EditTestScene edit;
    const Entity entity = edit.createNamed("Crate");
    edit.selectOnly(entity);
    TechEngine::JobSystem jobs;
    const TechEngine::ResourceCache cache{jobs};

    EditorSnapshot snapshot = edit.snapshot();
    edit.session.collectSubtreeBounds(edit.scene, cache, snapshot);
    CHECK(snapshot.subtreeBounds.isEmpty());
}
