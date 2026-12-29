#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/assets/AssetEditProject.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::AssetRow;
using TechEngine::FieldKind;
using TechEngine::FieldValue;
using TechEngine::Material;
using TechEngine::ProjectError;
using TechEngine::ReadError;
using TechEngine::RendererSettings;
using TechEngine::ResourceId;
using TechEngine::ResourceSlotId;
using TechEngine::ResourceUploadKind;
using TechEngine::ResourceUploadRecord;
using TechEngine::Texture;
using TechEngineTests::AssetEditProject;
using TechEngineTests::BASE_TEXTURE_ID;
using TechEngineTests::EDITED_SETTINGS_ID;
using TechEngineTests::MATERIAL_BASE_TEXTURE_FIELD;
using TechEngineTests::MATERIAL_METALLIC_FIELD;
using TechEngineTests::MATERIAL_ORM_TEXTURE_FIELD;
using TechEngineTests::MATERIAL_ROUGHNESS_FIELD;
using TechEngineTests::NORMAL_TEXTURE_ID;
using TechEngineTests::OTHER_TEXTURE_ID;
using TechEngineTests::PAINT_ID;
using TechEngineTests::SECOND_PAINT_ID;

static bool hasUploadOf(const std::vector<ResourceUploadRecord>& records, const ResourceId id) {
    return std::ranges::any_of(records, [id](const ResourceUploadRecord& record) {
        return record.kind == ResourceUploadKind::Upload && record.id == id;
    });
}

static std::vector<ResourceSlotId> lastUploadedDependencies(const std::vector<ResourceUploadRecord>& records, const ResourceId id) {
    std::vector<ResourceSlotId> dependencies;
    for (const ResourceUploadRecord& record: records) {
        if (record.kind == ResourceUploadKind::Upload && record.id == id) {
            dependencies = record.dependencies;
        }
    }
    return dependencies;
}

TEST_CASE("a scalar edit swaps the material's payload, keeps its textures and reports the value it replaced", "[editor][edit][assets][material][os]") {
    AssetEditProject project{"assetEditScalar"};
    project.selectAssets({PAINT_ID});
    project.finishUploads();
    bool changed = false;
    FieldValue oldValue;

    REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, changed, oldValue) == std::error_code{});

    CHECK(changed);
    CHECK(oldValue == FieldValue{0.75f});
    Material expected = AssetEditProject::makePaint();
    expected.roughnessFactor = 0.25f;
    CHECK(project.getMaterial(PAINT_ID) == expected);
    const std::vector<ResourceUploadRecord> uploads = project.finishUploads();
    CHECK(lastUploadedDependencies(uploads, PAINT_ID) == std::vector<ResourceSlotId>{project.slotOf(BASE_TEXTURE_ID), project.slotOf(NORMAL_TEXTURE_ID)});
}

TEST_CASE("a scalar edit past its field's range stops at the end of the range", "[editor][edit][assets][material][os]") {
    AssetEditProject project{"assetEditRange"};
    project.selectAssets({PAINT_ID});
    bool changed = false;
    FieldValue oldValue;

    REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{3.0f}, changed, oldValue) == std::error_code{});

    CHECK(changed);
    CHECK(project.getMaterial(PAINT_ID).roughnessFactor == 1.0f);
}

TEST_CASE("a texture edit swaps the payload and lists the dependencies in input order, with the new texture loaded and the old one released", "[editor][edit][assets][material][os]") {
    AssetEditProject project{"assetEditTexture"};
    project.selectAssets({PAINT_ID});
    project.finishUploads();
    bool changed = false;
    FieldValue oldValue;

    SECTION("an input that was empty, between the two that are set") {
        REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_ORM_TEXTURE_FIELD, FieldValue{OTHER_TEXTURE_ID}, changed, oldValue) == std::error_code{});

        CHECK(changed);
        CHECK(oldValue == FieldValue{ResourceId{}});
        Material expected = AssetEditProject::makePaint();
        expected.occlusionRoughnessMetallicTexture = AssetRef<Texture>{OTHER_TEXTURE_ID, {}};
        CHECK(project.getMaterial(PAINT_ID) == expected);
        const std::vector<ResourceUploadRecord> uploads = project.finishUploads();
        CHECK(lastUploadedDependencies(uploads, PAINT_ID) == std::vector<ResourceSlotId>{project.slotOf(BASE_TEXTURE_ID), project.slotOf(OTHER_TEXTURE_ID), project.slotOf(NORMAL_TEXTURE_ID)});
        Texture other;
        CHECK(project.copyHeld(OTHER_TEXTURE_ID, other));
    }

    SECTION("an input that was set") {
        REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{OTHER_TEXTURE_ID}, changed, oldValue) == std::error_code{});

        CHECK(changed);
        CHECK(oldValue == FieldValue{BASE_TEXTURE_ID});
        const std::vector<ResourceUploadRecord> uploads = project.finishUploads();
        CHECK(lastUploadedDependencies(uploads, PAINT_ID) == std::vector<ResourceSlotId>{project.slotOf(OTHER_TEXTURE_ID), project.slotOf(NORMAL_TEXTURE_ID)});
        project.cache.drainFrees();
        Texture texture;
        CHECK_FALSE(project.copyHeld(BASE_TEXTURE_ID, texture));
        CHECK(project.copyHeld(OTHER_TEXTURE_ID, texture));
    }

    SECTION("None") {
        REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{ResourceId{}}, changed, oldValue) == std::error_code{});

        CHECK(changed);
        CHECK(oldValue == FieldValue{BASE_TEXTURE_ID});
        Material expected = AssetEditProject::makePaint();
        expected.baseColorTexture = {};
        CHECK(project.getMaterial(PAINT_ID) == expected);
        const std::vector<ResourceUploadRecord> uploads = project.finishUploads();
        CHECK(lastUploadedDependencies(uploads, PAINT_ID) == std::vector<ResourceSlotId>{project.slotOf(NORMAL_TEXTURE_ID)});
    }
}

TEST_CASE("an edit to the value a field already holds uploads nothing", "[editor][edit][assets][material][os]") {
    AssetEditProject project{"assetEditUnchanged"};
    project.selectAssets({PAINT_ID});
    project.finishUploads();
    bool changed = true;
    FieldValue oldValue;

    SECTION("a scalar") {
        REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.75f}, changed, oldValue) == std::error_code{});
    }

    SECTION("a texture") {
        REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{BASE_TEXTURE_ID}, changed, oldValue) == std::error_code{});
    }

    CHECK_FALSE(changed);
    CHECK_FALSE(hasUploadOf(project.finishUploads(), PAINT_ID));
}

TEST_CASE("a refused edit leaves the payload and its textures as they were", "[editor][edit][assets][material][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    AssetEditProject project{"assetEditRefused"};
    project.selectAssets({PAINT_ID});
    project.finishUploads();
    bool changed = true;
    FieldValue oldValue;
    std::error_code editError;

    SECTION("a texture the index does not hold") {
        editError = project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::NOT_INDEXED_ID}, changed, oldValue);
        CHECK(editError == ReadError::UnknownResource);
    }

    SECTION("an asset of another type") {
        editError = project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::PLAIN_MESH_ID}, changed, oldValue);
        CHECK(editError == ProjectError::FieldRefused);
    }

    SECTION("a server texture") {
        editError = project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::SERVER_TEXTURE_ID}, changed, oldValue);
        CHECK(editError == ProjectError::FieldRefused);
    }

    SECTION("a texture that does not load") {
        editError = project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{TechEngineTests::BROKEN_TEXTURE_ID}, changed, oldValue);
    }

    SECTION("a value of another type than the field's") {
        editError = project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{true}, changed, oldValue);
        CHECK(editError == ProjectError::FieldRefused);
    }

    SECTION("a field past the last one") {
        editError = project.editor.setField(PAINT_ID, TechEngineTests::MATERIAL_FIELD_COUNT, FieldValue{0.5f}, changed, oldValue);
        CHECK(editError == ProjectError::FieldRefused);
    }

    CHECK(editError != std::error_code{});
    CHECK_FALSE(changed);
    CHECK(project.getMaterial(PAINT_ID) == AssetEditProject::makePaint());
    CHECK_FALSE(hasUploadOf(project.finishUploads(), PAINT_ID));
    Texture texture;
    CHECK(project.copyHeld(BASE_TEXTURE_ID, texture));
    CHECK(project.copyHeld(NORMAL_TEXTURE_ID, texture));
}

TEST_CASE("an edit of an asset that cannot be edited is refused", "[editor][edit][assets][material][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    AssetEditProject project{"assetEditNotEditable"};
    bool changed = true;
    FieldValue oldValue;

    SECTION("an asset that is not held") {
        project.selectAssets({SECOND_PAINT_ID});

        CHECK(project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, changed, oldValue) == ReadError::UnknownResource);
    }

    SECTION("an engine asset") {
        project.selectAssets({TechEngineTests::ENGINE_PAINT_ID});

        CHECK(project.editor.setField(TechEngineTests::ENGINE_PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, changed, oldValue) == ProjectError::EditsEngineAsset);
        CHECK(project.getMaterial(TechEngineTests::ENGINE_PAINT_ID).roughnessFactor == Material{}.roughnessFactor);
    }

    SECTION("a shader, whose stages are only shown") {
        project.selectAssets({TechEngineTests::FORWARD_SHADER_ID});

        CHECK(project.editor.setField(TechEngineTests::FORWARD_SHADER_ID, 0, FieldValue{std::string("assets/client/Other.vert.glsl")}, changed, oldValue) == ProjectError::FieldRefused);
    }

    SECTION("a material whose file does not parse") {
        project.selectAssets({TechEngineTests::BROKEN_PAINT_ID});

        CHECK(project.editor.setField(TechEngineTests::BROKEN_PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, changed, oldValue) != std::error_code{});
    }

    CHECK_FALSE(changed);
}

TEST_CASE("a tonemap edit swaps the settings' payload and keeps the shaders they name", "[editor][edit][assets][settings][os]") {
    AssetEditProject project{"assetEditTonemap"};
    project.selectAssets({EDITED_SETTINGS_ID});
    const std::vector<ResourceSlotId> shaders = lastUploadedDependencies(project.finishUploads(), EDITED_SETTINGS_ID);
    REQUIRE(shaders.size() == 1);
    bool changed = false;
    FieldValue oldValue;

    REQUIRE(project.editor.setField(EDITED_SETTINGS_ID, TechEngineTests::SETTINGS_TONEMAP_FIELD, FieldValue{std::uint8_t{1}}, changed, oldValue) == std::error_code{});

    CHECK(changed);
    CHECK(oldValue == FieldValue{std::uint8_t{2}});
    RendererSettings expected = AssetEditProject::makeSettings();
    expected.tonemap = TechEngine::Tonemap::Reinhard;
    CHECK(project.getSettings() == expected);
    CHECK(lastUploadedDependencies(project.finishUploads(), EDITED_SETTINGS_ID) == shaders);
}

TEST_CASE("the editor holds the selected assets and the unsaved ones, and releases the rest", "[editor][edit][assets][os]") {
    AssetEditProject project{"assetEditHolds"};
    CHECK_FALSE(project.isHeld(PAINT_ID));

    project.selectAssets({PAINT_ID, SECOND_PAINT_ID});
    CHECK(project.isHeld(PAINT_ID));
    CHECK(project.isHeld(SECOND_PAINT_ID));

    bool changed = false;
    FieldValue oldValue;
    REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, changed, oldValue) == std::error_code{});
    project.session.markAssetUnsaved(PAINT_ID);
    project.selectAssets({});
    project.finishUploads();
    project.cache.drainFrees();
    CHECK(project.getMaterial(PAINT_ID).roughnessFactor == 0.25f);
    CHECK_FALSE(project.isHeld(SECOND_PAINT_ID));

    SECTION("a scene switch keeps an unsaved asset") {
        project.session.switchScene(TechEngine::SceneFile{});
        project.editor.updateHolds();
        project.cache.drainFrees();

        CHECK(project.getMaterial(PAINT_ID).roughnessFactor == 0.25f);
    }

    SECTION("a save lets it go") {
        project.session.recordAssetSave(PAINT_ID);
        project.editor.updateHolds();
        project.finishUploads();
        project.cache.drainFrees();

        CHECK_FALSE(project.isHeld(PAINT_ID));
    }

    SECTION("releaseAll lets everything go") {
        project.editor.releaseAll();
        project.finishUploads();
        project.cache.drainFrees();

        CHECK_FALSE(project.isHeld(PAINT_ID));
    }
}

TEST_CASE("an asset that fails to load logs its error once, however many publishes follow", "[editor][edit][assets][os]") {
    AssetEditProject project{"assetEditFailedLoad"};
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    project.selectAssets({TechEngineTests::BROKEN_PAINT_ID});
    const std::size_t logged = logs.getMessages().size();
    CHECK(logged > 0);
    project.editor.updateHolds();
    project.editor.updateHolds();

    CHECK(logs.getMessages().size() == logged);
}

TEST_CASE("an asset's row carries its path and its fields as the cache holds them", "[editor][edit][assets][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    AssetEditProject project{"assetEditRow"};
    AssetRow row;

    SECTION("a material, after an edit") {
        project.selectAssets({PAINT_ID});
        bool changed = false;
        FieldValue oldValue;
        REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_ROUGHNESS_FIELD, FieldValue{0.25f}, changed, oldValue) == std::error_code{});

        project.editor.collectRow(PAINT_ID, project.scene, row);

        CHECK(row.id == PAINT_ID);
        CHECK(row.path == TechEngineTests::PAINT_PATH);
        CHECK_FALSE(row.isEngineOwned);
        REQUIRE(row.fields.size() == TechEngineTests::MATERIAL_FIELD_COUNT);
        CHECK(row.fields[MATERIAL_ROUGHNESS_FIELD].label == "Roughness");
        CHECK(row.fields[MATERIAL_ROUGHNESS_FIELD].value == FieldValue{0.25f});
        CHECK(row.fields[MATERIAL_BASE_TEXTURE_FIELD].kind == FieldKind::Asset);
        CHECK(row.fields[MATERIAL_BASE_TEXTURE_FIELD].value == FieldValue{BASE_TEXTURE_ID});
        CHECK(row.fields[MATERIAL_BASE_TEXTURE_FIELD].assetType == TechEngine::TEXTURE_TYPE_TAG);
        CHECK(project.getMaterial(PAINT_ID).metallicFactor == AssetEditProject::makePaint().metallicFactor);
    }

    SECTION("renderer settings") {
        project.selectAssets({EDITED_SETTINGS_ID});

        project.editor.collectRow(EDITED_SETTINGS_ID, project.scene, row);

        CHECK(row.path == TechEngineTests::EDITED_SETTINGS_PATH);
        REQUIRE(row.fields.size() == TechEngineTests::SETTINGS_FIELD_COUNT);
        CHECK(row.fields[TechEngineTests::SETTINGS_TONEMAP_FIELD].value == FieldValue{std::uint8_t{2}});
        CHECK(row.fields[TechEngineTests::SETTINGS_TONEMAP_FIELD].options == std::vector<std::string>{"PBR Neutral", "Reinhard", "ACES fitted", "None"});
    }

    SECTION("an engine material") {
        project.selectAssets({TechEngineTests::ENGINE_PAINT_ID});

        project.editor.collectRow(TechEngineTests::ENGINE_PAINT_ID, project.scene, row);

        CHECK(row.isEngineOwned);
        CHECK(row.fields.size() == TechEngineTests::MATERIAL_FIELD_COUNT);
    }

    SECTION("a shader") {
        project.selectAssets({TechEngineTests::FORWARD_SHADER_ID});

        project.editor.collectRow(TechEngineTests::FORWARD_SHADER_ID, project.scene, row);

        CHECK(row.path == "project://assets/client/Forward.teshader");
        CHECK(row.fields.empty());
        REQUIRE(row.shaderStages.size() == 2);
        CHECK(row.shaderStages[0].stage == TechEngine::ShaderStage::Vertex);
        CHECK(row.shaderStages[0].sourcePath == "assets/client/Forward.vert.glsl");
        CHECK(row.shaderStages[1].stage == TechEngine::ShaderStage::Fragment);
        CHECK(row.shaderStages[1].sourcePath == "assets/client/Forward.frag.glsl");
    }

    SECTION("a type with no fields to edit") {
        project.selectAssets({TechEngineTests::PLAIN_MESH_ID});

        project.editor.collectRow(TechEngineTests::PLAIN_MESH_ID, project.scene, row);

        CHECK(row.id == TechEngineTests::PLAIN_MESH_ID);
        CHECK(row.path == "project://assets/client/Plain.temesh");
        CHECK(row.fields.empty());
        CHECK(row.shaderStages.empty());
    }

    SECTION("a material that did not load") {
        project.selectAssets({TechEngineTests::BROKEN_PAINT_ID});

        project.editor.collectRow(TechEngineTests::BROKEN_PAINT_ID, project.scene, row);

        CHECK(row.path == "project://assets/client/Broken.tematerial");
        CHECK(row.fields.empty());
    }

    SECTION("an asset the index does not hold") {
        project.editor.collectRow(TechEngineTests::NOT_INDEXED_ID, project.scene, row);

        CHECK(row.id == TechEngineTests::NOT_INDEXED_ID);
        CHECK(row.path.empty());
        CHECK(row.fields.empty());
    }
}

TEST_CASE("a saved asset reads back from its indexed path as the cache held it", "[editor][edit][assets][save][os]") {
    AssetEditProject project{"assetEditSave"};
    project.selectAssets({PAINT_ID});
    bool changed = false;
    FieldValue oldValue;
    REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_METALLIC_FIELD, FieldValue{0.5f}, changed, oldValue) == std::error_code{});
    REQUIRE(project.editor.setField(PAINT_ID, MATERIAL_BASE_TEXTURE_FIELD, FieldValue{OTHER_TEXTURE_ID}, changed, oldValue) == std::error_code{});
    CHECK(project.readMaterialFile(TechEngineTests::PAINT_PATH) == AssetEditProject::makePaint());

    REQUIRE(project.editor.save(PAINT_ID) == std::error_code{});

    CHECK(project.readMaterialFile(TechEngineTests::PAINT_PATH) == project.getMaterial(PAINT_ID));
    CHECK(project.readMaterialFile(TechEngineTests::PAINT_PATH).metallicFactor == 0.5f);
}

TEST_CASE("a save that cannot write returns the error and keeps the edit", "[editor][edit][assets][save][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    AssetEditProject project{"assetEditSaveFails"};
    project.selectAssets({SECOND_PAINT_ID});
    bool changed = false;
    FieldValue oldValue;
    REQUIRE(project.editor.setField(SECOND_PAINT_ID, MATERIAL_METALLIC_FIELD, FieldValue{0.5f}, changed, oldValue) == std::error_code{});
    std::filesystem::remove_all(project.root() / TechEngineTests::SECOND_PAINT_FOLDER);

    CHECK(project.editor.save(SECOND_PAINT_ID) != std::error_code{});

    CHECK(project.getMaterial(SECOND_PAINT_ID).metallicFactor == 0.5f);
}

TEST_CASE("a sampler edit swaps the texture's payload, keeps its pixels and sends an upload marked as the same pixels", "[editor][edit][assets][texture][os]") {
    AssetEditProject project{"assetEditSampler"};
    project.selectAssets({BASE_TEXTURE_ID});
    project.finishUploads();
    Texture expected;
    REQUIRE(project.copyHeld(BASE_TEXTURE_ID, expected));
    expected.sampler.filter = TechEngine::TextureFilter::Nearest;
    bool changed = false;
    FieldValue oldValue;

    REQUIRE(project.editor.setField(BASE_TEXTURE_ID, TechEngineTests::TEXTURE_FILTER_FIELD, FieldValue{std::uint8_t{1}}, changed, oldValue) == std::error_code{});

    CHECK(changed);
    CHECK(oldValue == FieldValue{std::uint8_t{0}});
    Texture edited;
    REQUIRE(project.copyHeld(BASE_TEXTURE_ID, edited));
    CHECK(edited == expected);
    const std::vector<ResourceUploadRecord> uploads = project.finishUploads();
    REQUIRE(uploads.size() == 1);
    CHECK(uploads[0].id == BASE_TEXTURE_ID);
    CHECK(uploads[0].isSamePixels);
    AssetRow row;
    project.editor.collectRow(BASE_TEXTURE_ID, project.scene, row);
    REQUIRE(row.fields.size() == TechEngineTests::TEXTURE_FIELD_COUNT);
    CHECK(row.fields[TechEngineTests::TEXTURE_FILTER_FIELD].value == FieldValue{std::uint8_t{1}});
    CHECK(row.fields[TechEngineTests::TEXTURE_FILTER_FIELD].options == std::vector<std::string>{"Linear", "Nearest"});
}
