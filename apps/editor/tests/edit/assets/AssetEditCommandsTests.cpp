#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/assets/AssetEditCommands.hpp>
#include <edit/assets/AssetEditProject.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

using TechEngine::AssetFieldEditRecord;
using TechEngine::EditAssetFieldCommand;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::FieldValue;
using TechEngine::ResourceId;
using TechEngineTests::AssetEditProject;
using TechEngineTests::EDITED_SETTINGS_ID;
using TechEngineTests::MATERIAL_BASE_TEXTURE_FIELD;
using TechEngineTests::MATERIAL_METALLIC_FIELD;
using TechEngineTests::MATERIAL_ROUGHNESS_FIELD;
using TechEngineTests::PAINT_ID;

static void editField(AssetEditProject& project, const ResourceId asset, const std::uint32_t field, FieldValue value, const std::uint64_t gesture = 0) {
    EditAssetFieldCommand command{project.session, project.editor, asset, field, std::move(value), gesture};
    command.apply(project.scene);
}

static void checkRecord(const AssetEditProject& project, const std::size_t index, const ResourceId asset, const std::uint32_t field, const FieldValue& oldValue) {
    REQUIRE(project.session.getRecords().size() > index);
    const AssetFieldEditRecord* record = std::get_if<AssetFieldEditRecord>(&project.session.getRecords()[index]);
    REQUIRE(record != nullptr);
    CHECK(record->asset == asset);
    CHECK(record->field == field);
    CHECK(record->oldValue == oldValue);
}

TEST_CASE("an asset edit records the old value in one transaction and marks the asset unsaved, and the scene stays as it was", "[editor][edit][assets][commands][os]") {
    AssetEditProject project{"assetCommandEdit"};
    project.selectAssets({PAINT_ID, EDITED_SETTINGS_ID});
    const EditorSnapshot before = project.snapshot();
    REQUIRE_FALSE(before.hasUnsavedChanges());
    ResourceId edited;

    SECTION("a material's scalar") {
        edited = PAINT_ID;
        editField(project, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f});

        CHECK(project.getMaterial(PAINT_ID).roughnessFactor == 0.25f);
        checkRecord(project, 0, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.75f});
    }

    SECTION("a material's texture") {
        edited = PAINT_ID;
        editField(project, PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::OTHER_TEXTURE_ID});

        CHECK(project.getMaterial(PAINT_ID).baseColorTexture.id == TechEngineTests::OTHER_TEXTURE_ID);
        checkRecord(project, 0, PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::BASE_TEXTURE_ID});
    }

    SECTION("the renderer settings' tonemap") {
        edited = EDITED_SETTINGS_ID;
        editField(project, EDITED_SETTINGS_ID, TechEngineTests::SETTINGS_TONEMAP_FIELD, FieldValue{std::uint8_t{1}});

        CHECK(project.getSettings().tonemap == TechEngine::Tonemap::Reinhard);
        checkRecord(project, 0, EDITED_SETTINGS_ID, TechEngineTests::SETTINGS_TONEMAP_FIELD, FieldValue{std::uint8_t{2}});
    }

    REQUIRE(project.session.getTransactions().size() == 1);
    CHECK(project.session.getTransactions()[0].recordCount == 1);
    CHECK(project.session.getUnsavedAssets() == std::unordered_set<ResourceId>{edited});
    const EditorSnapshot after = project.snapshot();
    CHECK(after.editRevision == before.editRevision);
    CHECK_FALSE(after.hasUnsavedEdits());
    CHECK(after.hasUnsavedAssets);
    CHECK(after.hasUnsavedChanges());
}

TEST_CASE("the frames of an asset drag leave one record, with the value from before the drag", "[editor][edit][assets][commands][transaction][os]") {
    AssetEditProject project{"assetCommandDrag"};
    project.selectAssets({PAINT_ID});

    editField(project, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.5f}, 4);
    editField(project, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.375f}, 4);
    editField(project, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, 4);

    CHECK(project.getMaterial(PAINT_ID).roughnessFactor == 0.25f);
    REQUIRE(project.session.getRecords().size() == 1);
    checkRecord(project, 0, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.75f});
    REQUIRE(project.session.getTransactions().size() == 1);
    CHECK(project.session.getTransactions()[0].gesture == 4);

    editField(project, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.125f}, 5);

    CHECK(project.session.getTransactions().size() == 2);
    checkRecord(project, 1, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f});
}

TEST_CASE("an asset edit that fails or changes nothing leaves no record, no transaction and no unsaved mark", "[editor][edit][assets][commands][os]") {
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};
    AssetEditProject project{"assetCommandRefused"};
    project.selectAssets({PAINT_ID});

    SECTION("a texture that does not load warns") {
        editField(project, PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::BROKEN_TEXTURE_ID});

        CHECK_FALSE(logs.getMessages().empty());
    }

    SECTION("a texture that does not exist warns, in a drag too") {
        editField(project, PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::NOT_INDEXED_ID}, 3);

        CHECK_FALSE(logs.getMessages().empty());
    }

    SECTION("the value the field holds stays silent") {
        editField(project, PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.75f});

        CHECK(logs.getMessages().empty());
    }

    CHECK(project.getMaterial(PAINT_ID) == AssetEditProject::makePaint());
    CHECK(project.session.getRecords().empty());
    CHECK(project.session.getTransactions().empty());
    CHECK(project.session.getUnsavedAssets().empty());
}

TEST_CASE("a failed edit after a good one keeps the good one", "[editor][edit][assets][commands][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    AssetEditProject project{"assetCommandFailsLater"};
    project.selectAssets({PAINT_ID});
    editField(project, PAINT_ID, MATERIAL_METALLIC_FIELD, FieldValue{0.5f});

    editField(project, PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::BROKEN_TEXTURE_ID});

    TechEngine::Material expected = AssetEditProject::makePaint();
    expected.metallicFactor = 0.5f;
    CHECK(project.getMaterial(PAINT_ID) == expected);
    CHECK(project.session.getRecords().size() == 1);
    CHECK(project.session.getTransactions().size() == 1);
    CHECK(project.session.getUnsavedAssets() == std::unordered_set<ResourceId>{PAINT_ID});
}

TEST_CASE("selecting assets clears the entity selection in the session", "[editor][edit][assets][commands][os]") {
    AssetEditProject project{"assetCommandSelect"};
    const Entity entity = project.scene.createEntity();
    REQUIRE(entity.valid());
    project.session.setSelection({entity}, entity, 1);

    TechEngine::SelectAssetsCommand{project.session, {PAINT_ID}, 2}.apply(project.scene);

    const EditorSnapshot snapshot = project.snapshot();
    CHECK(snapshot.selectedAssets == std::vector<ResourceId>{PAINT_ID});
    CHECK(snapshot.selection.empty());
    CHECK_FALSE(snapshot.active.valid());
    CHECK(snapshot.selectionSequence == 2);
}
