#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/scene/CameraPathCommands.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_test_macros.hpp>

using TechEngine::CameraPathPreview;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::Mat4;
using TechEngine::SetCameraPathPreviewCommand;
using TechEngine::Transform;
using TechEngineTests::EditTestScene;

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
