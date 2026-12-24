#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/assets/DeleteAssetsCommand.hpp>
#include <edit/assets/DeleteTestProject.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

using TechEngine::AssetRecord;
using TechEngine::AssetRef;
using TechEngine::DeleteAssetsCommand;
using TechEngine::ListedEntry;
using TechEngine::Material;
using TechEngine::Mesh;
using TechEngine::ProjectError;
using TechEngine::ResourceId;
using TechEngineTests::DeleteTestProject;
using TechEngineTests::enginePath;
using TechEngineTests::projectPath;

static void applyDelete(DeleteTestProject& project, std::vector<std::string> paths) {
    DeleteAssetsCommand command{project.session, project.files, project.index, project.manifest, project.tasks, std::move(paths)};
    command.apply(project.scene);
}

static void deletePaths(DeleteTestProject& project, const std::vector<std::string_view>& relatives) {
    applyDelete(project, TechEngineTests::projectPaths(relatives));
}

static bool isListed(const DeleteTestProject& project, const std::string_view relative) {
    const std::string path = projectPath(relative);
    return std::ranges::find(project.index.getListing(), path, &ListedEntry::path) != project.index.getListing().end();
}

static bool warned(const TechEngineTests::LogCaptureGuard& logs) {
    const std::vector<TechEngine::StoredLogRecord> records = logs.getRecords();
    return std::ranges::any_of(records, [](const TechEngine::StoredLogRecord& logged) {
        return logged.level == TechEngine::Level::Warn;
    });
}

TEST_CASE("a delete removes the selected files and their index records, and lists the assets again", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteRemovesFiles"};
    const std::uint64_t revision = project.index.getListingRevision();

    deletePaths(project, {TechEngineTests::DELETE_KEPT_MESH, TechEngineTests::DELETE_BRICK});

    CHECK_FALSE(project.exists(TechEngineTests::DELETE_KEPT_MESH));
    CHECK_FALSE(project.exists(TechEngineTests::DELETE_BRICK));
    CHECK_FALSE(project.isIndexed(TechEngineTests::DELETE_KEPT_MESH_ID));
    CHECK_FALSE(project.isIndexed(TechEngineTests::DELETE_BRICK_ID));
    CHECK_FALSE(isListed(project, TechEngineTests::DELETE_KEPT_MESH));
    CHECK(project.index.getListingRevision() == revision + 1);

    CHECK(project.exists(TechEngineTests::DELETE_MESH));
    CHECK(project.isIndexed(TechEngineTests::DELETE_MESH_ID));
    CHECK(project.isIndexed(TechEngineTests::DELETE_PAINT_ID));
}

TEST_CASE("a deleted folder takes everything in it, and a folder beside it that shares its name's start stays", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteRemovesFolder"};

    deletePaths(project, {TechEngineTests::DELETE_CRATE_FOLDER});

    CHECK_FALSE(project.exists(TechEngineTests::DELETE_CRATE_FOLDER));
    CHECK_FALSE(project.isIndexed(TechEngineTests::DELETE_CRATE_MESH_ID));
    CHECK_FALSE(project.isIndexed(TechEngineTests::DELETE_CRATE_MATERIAL_ID));
    CHECK_FALSE(isListed(project, TechEngineTests::DELETE_CRATE_FOLDER));
    CHECK(project.exists(TechEngineTests::DELETE_CRATE_MODEL));
    CHECK(project.exists(TechEngineTests::DELETE_CRATE_SOURCE));
    CHECK(project.isIndexed(TechEngineTests::DELETE_CRATE_MODEL_ID));
}

TEST_CASE("deleting a source deletes that file only, and the folder created from it stays", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteSourceOnly"};

    deletePaths(project, {TechEngineTests::DELETE_CRATE_SOURCE});

    CHECK_FALSE(project.exists(TechEngineTests::DELETE_CRATE_SOURCE));
    CHECK_FALSE(isListed(project, TechEngineTests::DELETE_CRATE_SOURCE));
    CHECK(project.exists(TechEngineTests::DELETE_CRATE_MESH));
    CHECK(project.isIndexed(TechEngineTests::DELETE_CRATE_MESH_ID));
    CHECK(project.isIndexed(TechEngineTests::DELETE_CRATE_MODEL_ID));
}

TEST_CASE("the open scene's references to a deleted mesh are emptied, its slots stay, and the scene is unsaved", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteEmptiesMesh"};
    REQUIRE_FALSE(project.session.hasUnsavedEdits());

    deletePaths(project, {TechEngineTests::DELETE_MESH});

    const TechEngine::MeshRenderer& painted = project.rendererOf(project.painted);
    CHECK(painted.mesh == AssetRef<Mesh>{});
    REQUIRE(painted.slots.size() == 1);
    CHECK(painted.slots[0].name == "Slot 0");
    CHECK(painted.slots[0].material.id == TechEngineTests::DELETE_PAINT_ID);
    CHECK(project.rendererOf(project.kept).mesh.id == TechEngineTests::DELETE_KEPT_MESH_ID);
    CHECK(project.session.hasUnsavedEdits());
}

TEST_CASE("a delete that empties the open scene's references leaves no record, because the files do not come back", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteRecordsNothing"};

    deletePaths(project, {TechEngineTests::DELETE_MESH, TechEngineTests::DELETE_PAINT});

    CHECK(project.rendererOf(project.painted).mesh == AssetRef<Mesh>{});
    CHECK(project.session.hasUnsavedEdits());
    CHECK(project.session.getRecords().empty());
    CHECK(project.session.getTransactions().empty());
}

TEST_CASE("the open scene's slot that names a deleted material is emptied, and its mesh stays", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteEmptiesMaterial"};

    deletePaths(project, {TechEngineTests::DELETE_PAINT});

    const TechEngine::MeshRenderer& painted = project.rendererOf(project.painted);
    CHECK(painted.mesh.id == TechEngineTests::DELETE_MESH_ID);
    REQUIRE(painted.slots.size() == 1);
    CHECK(painted.slots[0].name == "Slot 0");
    CHECK(painted.slots[0].material == AssetRef<Material>{});
    CHECK(project.session.hasUnsavedEdits());
}

TEST_CASE("a deleted folder empties the open scene's references to everything it held", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteFolderEmptiesReferences"};
    TechEngine::MeshRenderer renderer;
    renderer.mesh.id = TechEngineTests::DELETE_CRATE_MESH_ID;
    renderer.slots.push_back(TechEngine::MaterialSlot{"Slot 0", AssetRef<Material>{TechEngineTests::DELETE_CRATE_MATERIAL_ID, {}}});
    const TechEngine::Entity crate = project.scene.createEntity();
    REQUIRE(crate.valid());
    project.scene.addComponent<TechEngine::MeshRenderer>(crate, std::move(renderer));

    deletePaths(project, {TechEngineTests::DELETE_CRATE_FOLDER});

    const TechEngine::MeshRenderer& cleared = project.rendererOf(crate);
    CHECK(cleared.mesh == AssetRef<Mesh>{});
    REQUIRE(cleared.slots.size() == 1);
    CHECK(cleared.slots[0].material == AssetRef<Material>{});
    CHECK(project.rendererOf(project.painted).mesh.id == TechEngineTests::DELETE_MESH_ID);
}

TEST_CASE("the open scene's own file is refused, and nothing is deleted", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteRefusesOpenScene"};
    const std::uint64_t revision = project.index.getListingRevision();
    const TechEngineTests::LogCaptureGuard logs;

    SECTION("the file itself, beside a file that could be deleted") {
        deletePaths(project, {TechEngineTests::DELETE_OPEN_SCENE, TechEngineTests::DELETE_KEPT_MESH});

        CHECK(project.exists(TechEngineTests::DELETE_OPEN_SCENE));
        CHECK(project.exists(TechEngineTests::DELETE_KEPT_MESH));
    }

    SECTION("a folder that holds it") {
        deletePaths(project, {TechEngineTests::DELETE_SCENES_FOLDER});

        CHECK(project.exists(TechEngineTests::DELETE_OPEN_SCENE));
    }

    CHECK(project.isIndexed(TechEngineTests::DELETE_OPEN_SCENE_ID));
    CHECK(project.isIndexed(TechEngineTests::DELETE_KEPT_MESH_ID));
    CHECK(project.index.getListingRevision() == revision);
    CHECK(project.rendererOf(project.kept).mesh.id == TechEngineTests::DELETE_KEPT_MESH_ID);
    CHECK_FALSE(project.session.hasUnsavedEdits());
    CHECK(warned(logs));
}

TEST_CASE("an engine asset is refused, and nothing is deleted", "[editor][edit][delete][engine][os]") {
    DeleteTestProject project{"deleteRefusesEngineAsset"};
    const std::uint64_t revision = project.index.getListingRevision();
    const TechEngineTests::LogCaptureGuard logs;

    SECTION("the file itself, beside a file that could be deleted") {
        applyDelete(project, {enginePath(TechEngineTests::DELETE_ENGINE_MESH), projectPath(TechEngineTests::DELETE_KEPT_MESH)});

        CHECK(project.exists(TechEngineTests::DELETE_KEPT_MESH));
    }

    SECTION("an engine side folder that holds it") {
        applyDelete(project, {enginePath(TechEngineTests::DELETE_ENGINE_CLIENT_FOLDER)});

        CHECK(project.engineExists(TechEngineTests::DELETE_ENGINE_CLIENT_FOLDER));
    }

    CHECK(project.engineExists(TechEngineTests::DELETE_ENGINE_MESH));
    CHECK(project.isIndexed(TechEngineTests::DELETE_ENGINE_MESH_ID));
    CHECK(project.isIndexed(TechEngineTests::DELETE_KEPT_MESH_ID));
    CHECK(project.index.getListingRevision() == revision);
    CHECK_FALSE(project.session.hasUnsavedEdits());
    CHECK(warned(logs));
}

TEST_CASE("a delete while a create runs is refused, and the same delete applies once the create finishes", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteRefusesDuringCreate"};
    project.startCreate();
    const TechEngineTests::LogCaptureGuard logs;

    deletePaths(project, {TechEngineTests::DELETE_KEPT_MESH});

    CHECK(project.exists(TechEngineTests::DELETE_KEPT_MESH));
    CHECK(project.isIndexed(TechEngineTests::DELETE_KEPT_MESH_ID));
    CHECK(warned(logs));

    project.releaseCreate();
    project.tasks.waitForAll();

    deletePaths(project, {TechEngineTests::DELETE_KEPT_MESH});

    CHECK_FALSE(project.exists(TechEngineTests::DELETE_KEPT_MESH));
    CHECK_FALSE(project.isIndexed(TechEngineTests::DELETE_KEPT_MESH_ID));
}

TEST_CASE("findRefusal names the reason", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteFindRefusal"};
    const std::vector<std::string> openScene = {projectPath(TechEngineTests::DELETE_OPEN_SCENE)};
    const std::vector<std::string> kept = {projectPath(TechEngineTests::DELETE_KEPT_MESH)};
    const std::vector<std::string> lookalike = {projectPath("assets/common/Scenes/Open.tescene-old")};
    const std::vector<std::string> engineMesh = {enginePath(TechEngineTests::DELETE_ENGINE_MESH)};
    const std::vector<std::string> engineFolder = {enginePath(TechEngineTests::DELETE_ENGINE_CLIENT_FOLDER)};
    const std::vector<std::string> engineAndOpenScene = {enginePath(TechEngineTests::DELETE_ENGINE_MESH), projectPath(TechEngineTests::DELETE_OPEN_SCENE)};
    const std::vector<std::string> projectLookalike = {projectPath(TechEngineTests::DELETE_ENGINE_MESH)};

    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, openScene) == std::error_code{ProjectError::DeletesOpenScene});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, kept) == std::error_code{});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, lookalike) == std::error_code{});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, engineMesh) == std::error_code{ProjectError::DeletesEngineAsset});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, engineFolder) == std::error_code{ProjectError::DeletesEngineAsset});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, engineAndOpenScene) == std::error_code{ProjectError::DeletesOpenScene});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, projectLookalike) == std::error_code{});

    project.startCreate();
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, kept) == std::error_code{ProjectError::CreateInProgress});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, engineMesh) == std::error_code{ProjectError::DeletesEngineAsset});
}

TEST_CASE("collectDeletedRecords takes the records at and under each path, and not a sibling that shares its name's start", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteCollectRecords"};
    const std::vector<std::string> paths = {projectPath(TechEngineTests::DELETE_CRATE_FOLDER), projectPath(TechEngineTests::DELETE_BRICK)};
    std::vector<AssetRecord> records;

    DeleteAssetsCommand::collectDeletedRecords(project.index, paths, records);

    std::vector<TechEngine::ResourceId> ids;
    for (const AssetRecord& record: records) {
        ids.push_back(record.id);
    }
    std::ranges::sort(ids);
    std::vector<TechEngine::ResourceId> expected = {TechEngineTests::DELETE_BRICK_ID, TechEngineTests::DELETE_CRATE_MESH_ID, TechEngineTests::DELETE_CRATE_MATERIAL_ID};
    std::ranges::sort(expected);
    CHECK(ids == expected);
}

TEST_CASE("a settings asset project.toml names is refused, and nothing is deleted", "[editor][edit][delete][settings][os]") {
    DeleteTestProject project{"deleteRefusesSettings"};
    project.nameRendererSettings();
    const TechEngineTests::LogCaptureGuard logs;

    SECTION("the file itself, beside a file that could be deleted") {
        deletePaths(project, {TechEngineTests::DELETE_SETTINGS, TechEngineTests::DELETE_KEPT_MESH});

        CHECK(project.exists(TechEngineTests::DELETE_KEPT_MESH));
    }

    SECTION("a folder that holds it") {
        deletePaths(project, {TechEngineTests::DELETE_SETTINGS_FOLDER});
    }

    CHECK(project.exists(TechEngineTests::DELETE_SETTINGS));
    CHECK(project.isIndexed(TechEngineTests::DELETE_SETTINGS_ID));
    CHECK(project.manifest.getSystemSettings(TechEngine::RENDERER_SETTINGS_SYSTEM) == TechEngineTests::DELETE_SETTINGS_ID);
    CHECK(warned(logs));
}

TEST_CASE("findRefusal refuses the settings asset project.toml names and a folder that holds it, but nothing beside them", "[editor][edit][delete][settings][os]") {
    DeleteTestProject project{"deleteFindRefusalSettings"};
    const std::vector<std::string> settings = {projectPath(TechEngineTests::DELETE_SETTINGS)};
    const std::vector<std::string> settingsFolder = {projectPath(TechEngineTests::DELETE_SETTINGS_FOLDER)};
    const std::vector<std::string> lookalike = {projectPath("assets/client/Settings/Renderer.terenderer-old")};
    const std::vector<std::string> settingsAndOpenScene = {projectPath(TechEngineTests::DELETE_SETTINGS), projectPath(TechEngineTests::DELETE_OPEN_SCENE)};

    SECTION("with no [settings], the same file is not protected") {
        project.writeRendererSettings();

        CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, settings) == std::error_code{});
    }

    SECTION("once project.toml names it") {
        project.nameRendererSettings();

        CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, settings) == std::error_code{ProjectError::DeletesSystemSettings});
        CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, settingsFolder) == std::error_code{ProjectError::DeletesSystemSettings});
        CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, lookalike) == std::error_code{});
        CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, settingsAndOpenScene) == std::error_code{ProjectError::DeletesOpenScene});
    }
}

TEST_CASE("the startup scene is refused, and nothing is deleted", "[editor][edit][delete][startup][os]") {
    DeleteTestProject project{"deleteRefusesStartupScene"};
    project.nameStartupScene();
    const std::uint64_t revision = project.index.getListingRevision();
    const TechEngineTests::LogCaptureGuard logs;

    SECTION("the file itself, beside a file that could be deleted") {
        deletePaths(project, {TechEngineTests::DELETE_STARTUP_SCENE, TechEngineTests::DELETE_KEPT_MESH});

        CHECK(project.exists(TechEngineTests::DELETE_KEPT_MESH));
        CHECK(project.isIndexed(TechEngineTests::DELETE_KEPT_MESH_ID));
    }

    SECTION("a folder that holds it") {
        deletePaths(project, {TechEngineTests::DELETE_LEVELS_FOLDER});
    }

    CHECK(project.exists(TechEngineTests::DELETE_STARTUP_SCENE));
    CHECK(project.isIndexed(TechEngineTests::DELETE_STARTUP_SCENE_ID));
    CHECK(project.index.getListingRevision() == revision);
    CHECK_FALSE(project.session.hasUnsavedEdits());
    CHECK(warned(logs));
}

TEST_CASE("a scene that is neither open nor the startup scene is still deleted", "[editor][edit][delete][startup][os]") {
    DeleteTestProject project{"deleteOtherScene"};
    project.nameStartupScene();

    deletePaths(project, {TechEngineTests::DELETE_OTHER_SCENE});

    CHECK_FALSE(project.exists(TechEngineTests::DELETE_OTHER_SCENE));
    CHECK_FALSE(project.isIndexed(TechEngineTests::DELETE_OTHER_SCENE_ID));
    CHECK(project.exists(TechEngineTests::DELETE_STARTUP_SCENE));
    CHECK(project.exists(TechEngineTests::DELETE_OPEN_SCENE));
}

TEST_CASE("findRefusal refuses the startup scene and a folder that holds it only while the project names it", "[editor][edit][delete][startup][os]") {
    DeleteTestProject project{"deleteFindRefusalStartupScene"};
    const std::vector<std::string> startup = {projectPath(TechEngineTests::DELETE_STARTUP_SCENE)};
    const std::vector<std::string> levels = {projectPath(TechEngineTests::DELETE_LEVELS_FOLDER)};
    const std::vector<std::string> lookalike = {projectPath("assets/common/Levels/Startup.tescene-old")};
    const std::vector<std::string> startupAndOpenScene = {projectPath(TechEngineTests::DELETE_STARTUP_SCENE), projectPath(TechEngineTests::DELETE_OPEN_SCENE)};

    project.writeStartupScene();
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, startup) == std::error_code{});

    project.nameStartupScene();
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, startup) == std::error_code{ProjectError::DeletesStartupScene});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, levels) == std::error_code{ProjectError::DeletesStartupScene});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, lookalike) == std::error_code{});
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, startupAndOpenScene) == std::error_code{ProjectError::DeletesOpenScene});

    project.manifest.setExportStartupScene(TechEngine::Role::Client, TechEngineTests::DELETE_OTHER_SCENE_ID);
    CHECK(DeleteAssetsCommand::findRefusal(project.session, project.index, project.manifest, project.tasks, startup) == std::error_code{});
}

TEST_CASE("a deleted asset with unsaved edits leaves the unsaved set and the selection", "[editor][edit][delete][os]") {
    DeleteTestProject project{"deleteUnsavedAsset"};
    project.session.markAssetUnsaved(TechEngineTests::DELETE_PAINT_ID);
    project.session.markAssetUnsaved(TechEngineTests::DELETE_CRATE_MATERIAL_ID);
    project.session.setAssetSelection({TechEngineTests::DELETE_PAINT_ID}, 1);

    SECTION("the file itself") {
        deletePaths(project, {TechEngineTests::DELETE_PAINT});

        CHECK(project.session.getUnsavedAssets() == std::unordered_set<ResourceId>{TechEngineTests::DELETE_CRATE_MATERIAL_ID});
        CHECK(project.session.getSelectedAssets().empty());
    }

    SECTION("the folder that holds it") {
        deletePaths(project, {TechEngineTests::DELETE_CRATE_FOLDER});

        CHECK(project.session.getUnsavedAssets() == std::unordered_set<ResourceId>{TechEngineTests::DELETE_PAINT_ID});
        CHECK(project.session.getSelectedAssets().size() == 1);
    }
}

TEST_CASE("an unsaved asset whose delete is refused stays unsaved and selected", "[editor][edit][delete][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    DeleteTestProject project{"deleteRefusedUnsavedAsset"};
    project.session.markAssetUnsaved(TechEngineTests::DELETE_PAINT_ID);
    project.session.setAssetSelection({TechEngineTests::DELETE_PAINT_ID}, 1);

    deletePaths(project, {TechEngineTests::DELETE_PAINT, TechEngineTests::DELETE_OPEN_SCENE});

    REQUIRE(project.exists(TechEngineTests::DELETE_PAINT));
    CHECK(project.session.getUnsavedAssets() == std::unordered_set<ResourceId>{TechEngineTests::DELETE_PAINT_ID});
    CHECK(project.session.getSelectedAssets().size() == 1);
}
