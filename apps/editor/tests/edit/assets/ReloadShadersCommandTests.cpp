#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/import/ShaderImporter.hpp>
#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <assets/index/LooseSource.hpp>
#include <edit/assets/ReloadShadersCommand.hpp>
#include <edit/session/EditSession.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::ReloadShadersCommand;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceUploadRecord;
using TechEngine::Shader;
using TechEngine::ShaderStage;
using TechEngineTests::ScratchDirectory;

static constexpr std::uint64_t FIRST_RELOAD_TEST_ID = 0x5A00;
static constexpr ResourceId RELOAD_SCENE_ID{0x5C00};
static constexpr std::string_view RELOAD_ASSETS_ROOT = "project://assets";
static constexpr std::string_view RELOAD_SHADERS_FOLDER = "assets/client/shaders";

class ReloadShadersScratch {
public:
    ScratchDirectory scratch;
    TechEngine::MountTable mounts;
    TechEngine::FileAccess files{mounts};
    TechEngine::AssetIndex index;
    TechEngine::LooseSource source{files, index};
    TechEngine::JobSystem jobs;
    TechEngine::ResourceCache cache{jobs};
    TechEngine::EditSession session;
    TechEngine::ComponentRegistry registry;
    TechEngine::Scene scene{registry};
    std::vector<ResourceHandle<Shader>> handles;
    std::uint64_t nextId = FIRST_RELOAD_TEST_ID;

    explicit ReloadShadersScratch(const std::string_view name) : scratch(name) {
        scratch.makeDirectory("assets/common");
        scratch.makeDirectory("assets/client/shaders");
        scratch.makeDirectory("assets/server");
        mounts.mount("project", scratch.root());
        cache.registerLoader<Shader>(TechEngine::SHADER_KIND, TechEngine::SHADER_TYPE_TAG, &Shader::loadPayload);
        cache.markUploaded<Shader>();
        cache.closeLoaders();
        cache.setSource(source);
    }

    ~ReloadShadersScratch() {
        for (const ResourceHandle<Shader> handle: handles) {
            cache.release(handle);
        }
        cache.drainFrees();
    }

    ReloadShadersScratch(const ReloadShadersScratch&) = delete;

    ReloadShadersScratch& operator=(const ReloadShadersScratch&) = delete;

    void writeStages(const std::string_view name, const std::string_view vertexText, const std::string_view fragmentText) const {
        scratch.writeFile(std::string(RELOAD_SHADERS_FOLDER) + "/" + std::string(name) + ".vert.glsl", vertexText);
        scratch.writeFile(std::string(RELOAD_SHADERS_FOLDER) + "/" + std::string(name) + ".frag.glsl", fragmentText);
    }

    ResourceId importShader(const std::string_view name, const std::string_view vertexText, const std::string_view fragmentText) {
        writeStages(name, vertexText, fragmentText);
        return importSource(std::string(name) + ".vert.glsl");
    }

    // The source's file name, already written under the shaders folder.
    ResourceId importSource(const std::string_view fileName) {
        const TechEngine::ShaderImporter importer(files, [this] {
            return ResourceId{nextId++};
        });
        TechEngine::ShaderImportRequest request;
        request.sourcePath = "project://" + std::string(RELOAD_SHADERS_FOLDER) + "/" + std::string(fileName);
        TechEngine::ShaderImportResult result;
        REQUIRE(importer.importFile(request, result) == std::error_code{});
        REQUIRE(result.records.size() == 1);
        return result.records[0].id;
    }

    void buildIndex() {
        REQUIRE(index.build(files, RELOAD_ASSETS_ROOT) == std::error_code{});
    }

    ResourceHandle<Shader> load(const ResourceId id) {
        ResourceHandle<Shader> handle;
        REQUIRE(cache.request(id, handle) == std::error_code{});
        REQUIRE(cache.runLoadingPhase() == std::error_code{});
        TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
        REQUIRE(cache.getState(handle, state));
        REQUIRE(state == TechEngine::ResourceState::Ready);
        handles.push_back(handle);
        return handle;
    }

    std::vector<ResourceUploadRecord> takeAndFinishUploads() {
        std::vector<ResourceUploadRecord> records;
        cache.takeUploads(records);
        std::vector<TechEngine::FinishedUpload> finished;
        for (const ResourceUploadRecord& record: records) {
            if (record.kind == TechEngine::ResourceUploadKind::Upload) {
                finished.push_back(TechEngine::FinishedUpload{record.slot, record.token});
            }
        }
        cache.finishUploads(finished);
        return records;
    }

    std::string loadedStage(const ResourceHandle<Shader> handle, const ShaderStage stage) const {
        const Shader* shader = cache.resolve(handle);
        REQUIRE(shader != nullptr);
        const TechEngine::ShaderStageSource* found = shader->findStage(stage);
        REQUIRE(found != nullptr);
        return found->source;
    }

    std::filesystem::path shaderFile(const std::string_view name) const {
        return scratch.root() / RELOAD_SHADERS_FOLDER / (std::string(name) + ".teshader");
    }

    void apply() {
        ReloadShadersCommand command{session, files, index, cache};
        command.apply(scene);
    }
};

static void ageFile(const std::filesystem::path& file, std::filesystem::file_time_type& out) {
    out = std::filesystem::last_write_time(file) - std::chrono::hours(24);
    std::filesystem::last_write_time(file, out);
}

TEST_CASE("reload shaders re-imports a shader whose source changed and swaps the new text in behind the same handle", "[editor][edit][shader][reload][os]") {
    ReloadShadersScratch env{"reloadShadersChanged"};
    const ResourceId forward = env.importShader("Forward", "// vertex\n", "// fragment, first\n");
    env.buildIndex();
    const ResourceHandle<Shader> handle = env.load(forward);
    env.takeAndFinishUploads();

    env.writeStages("Forward", "// vertex\n", "// fragment, second\n");
    env.apply();

    CHECK(env.loadedStage(handle, ShaderStage::Fragment) == "// fragment, second\n");
    CHECK(env.loadedStage(handle, ShaderStage::Vertex) == "// vertex\n");
    TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
    REQUIRE(env.cache.getState(handle, state));
    CHECK(state == TechEngine::ResourceState::Ready);

    const std::vector<ResourceUploadRecord> uploads = env.takeAndFinishUploads();
    REQUIRE(uploads.size() == 1);
    CHECK(uploads[0].kind == TechEngine::ResourceUploadKind::Upload);
    CHECK(uploads[0].slot == handle.slot());
    CHECK(uploads[0].typeTag == TechEngine::SHADER_TYPE_TAG);
    CHECK(uploads[0].id == forward);
}

TEST_CASE("reload shaders swaps in a compute shader's new text under the same id and handle", "[editor][edit][shader][compute][reload][os]") {
    ReloadShadersScratch env{"reloadShadersCompute"};
    const std::string tilesSource = std::string(RELOAD_SHADERS_FOLDER) + "/Tiles.comp.glsl";
    env.scratch.writeFile(tilesSource, "// first\n");
    const ResourceId tiles = env.importSource("Tiles.comp.glsl");
    env.buildIndex();
    const ResourceHandle<Shader> handle = env.load(tiles);
    env.takeAndFinishUploads();

    env.scratch.writeFile(tilesSource, "// second\n");
    env.apply();

    CHECK(env.loadedStage(handle, ShaderStage::Compute) == "// second\n");
    const std::vector<ResourceUploadRecord> uploads = env.takeAndFinishUploads();
    REQUIRE(uploads.size() == 1);
    CHECK(uploads[0].slot == handle.slot());
    CHECK(uploads[0].id == tiles);
}

TEST_CASE("reload shaders reloads only the shaders whose sources or includes changed and leaves the others alone", "[editor][edit][shader][reload][os]") {
    ReloadShadersScratch env{"reloadShadersOnlyChanged"};
    env.scratch.writeFile(std::string(RELOAD_SHADERS_FOLDER) + "/Common.glsl", "// common, first\n");
    const ResourceId forward = env.importShader("Forward", "#include \"Common.glsl\"\n// vertex\n", "// fragment\n");
    const ResourceId grid = env.importShader("Grid", "// grid vertex\n", "// grid fragment\n");
    const std::vector<std::byte> sceneBytes = TechEngineTests::assetBytes(TechEngine::SCENE_KIND, RELOAD_SCENE_ID, "scene");
    TechEngineTests::writeBytes(env.scratch, "assets/common/Reload.tescene", sceneBytes);
    env.buildIndex();
    const ResourceHandle<Shader> forwardHandle = env.load(forward);
    const ResourceHandle<Shader> gridHandle = env.load(grid);
    env.takeAndFinishUploads();
    std::filesystem::file_time_type gridWritten;
    ageFile(env.shaderFile("Grid"), gridWritten);

    env.scratch.writeFile(std::string(RELOAD_SHADERS_FOLDER) + "/Common.glsl", "// common, second\n");
    env.apply();

    CHECK(env.loadedStage(forwardHandle, ShaderStage::Vertex) == "// common, second\n// vertex\n");
    CHECK(env.loadedStage(gridHandle, ShaderStage::Vertex) == "// grid vertex\n");
    CHECK(std::filesystem::last_write_time(env.shaderFile("Grid")) == gridWritten);
    std::vector<std::byte> sceneAfter;
    REQUIRE(env.files.read("project://assets/common/Reload.tescene", sceneAfter) == std::error_code{});
    CHECK(sceneAfter == sceneBytes);

    const std::vector<ResourceUploadRecord> uploads = env.takeAndFinishUploads();
    REQUIRE(uploads.size() == 1);
    CHECK(uploads[0].slot == forwardHandle.slot());
}

TEST_CASE("a shader whose re-import fails keeps its previous version, and the other shaders still reload", "[editor][edit][shader][reload][os]") {
    ReloadShadersScratch env{"reloadShadersReimportFails"};
    env.scratch.writeFile(std::string(RELOAD_SHADERS_FOLDER) + "/Common.glsl", "// common\n");
    const ResourceId forward = env.importShader("Forward", "#include \"Common.glsl\"\n// vertex\n", "// fragment\n");
    const ResourceId grid = env.importShader("Grid", "// grid vertex\n", "// grid fragment, first\n");
    env.buildIndex();
    const ResourceHandle<Shader> forwardHandle = env.load(forward);
    const ResourceHandle<Shader> gridHandle = env.load(grid);
    env.takeAndFinishUploads();
    std::vector<std::byte> forwardBefore;
    REQUIRE(env.files.read("project://" + std::string(RELOAD_SHADERS_FOLDER) + "/Forward.teshader", forwardBefore) == std::error_code{});

    std::filesystem::remove(env.scratch.root() / RELOAD_SHADERS_FOLDER / "Common.glsl");
    env.writeStages("Grid", "// grid vertex\n", "// grid fragment, second\n");
    env.apply();

    std::vector<std::byte> forwardAfter;
    REQUIRE(env.files.read("project://" + std::string(RELOAD_SHADERS_FOLDER) + "/Forward.teshader", forwardAfter) == std::error_code{});
    CHECK(forwardAfter == forwardBefore);
    CHECK(env.loadedStage(forwardHandle, ShaderStage::Vertex) == "// common\n// vertex\n");
    CHECK(env.loadedStage(gridHandle, ShaderStage::Fragment) == "// grid fragment, second\n");

    const std::vector<ResourceUploadRecord> uploads = env.takeAndFinishUploads();
    REQUIRE(uploads.size() == 1);
    CHECK(uploads[0].slot == gridHandle.slot());
}

TEST_CASE("reload shaders with no source changed writes no shader and sends no upload", "[editor][edit][shader][reload][os]") {
    ReloadShadersScratch env{"reloadShadersNothingChanged"};
    const ResourceId forward = env.importShader("Forward", "// vertex\n", "// fragment\n");
    env.buildIndex();
    env.load(forward);
    env.takeAndFinishUploads();
    std::filesystem::file_time_type written;
    ageFile(env.shaderFile("Forward"), written);

    env.apply();

    CHECK(std::filesystem::last_write_time(env.shaderFile("Forward")) == written);
    CHECK(env.takeAndFinishUploads().empty());
}

TEST_CASE("reload shaders rewrites a changed shader that nothing has loaded and sends no upload for it", "[editor][edit][shader][reload][os]") {
    ReloadShadersScratch env{"reloadShadersNotLoaded"};
    env.importShader("Forward", "// vertex\n", "// fragment, first\n");
    env.buildIndex();

    env.writeStages("Forward", "// vertex\n", "// fragment, second\n");
    env.apply();

    Shader written;
    std::vector<std::byte> bytes;
    REQUIRE(env.files.read("project://" + std::string(RELOAD_SHADERS_FOLDER) + "/Forward.teshader", bytes) == std::error_code{});
    REQUIRE(written.read(bytes) == std::error_code{});
    const TechEngine::ShaderStageSource* fragment = written.findStage(ShaderStage::Fragment);
    REQUIRE(fragment != nullptr);
    CHECK(fragment->source == "// fragment, second\n");
    CHECK(env.takeAndFinishUploads().empty());
}

TEST_CASE("reload shaders while the editor is not Stopped changes no file and reloads nothing", "[editor][edit][shader][reload][os]") {
    ReloadShadersScratch env{"reloadShadersNotStopped"};
    const ResourceId forward = env.importShader("Forward", "// vertex\n", "// fragment, first\n");
    env.buildIndex();
    const ResourceHandle<Shader> handle = env.load(forward);
    env.takeAndFinishUploads();
    std::filesystem::file_time_type written;
    ageFile(env.shaderFile("Forward"), written);

    SECTION("Playing") {
        env.session.setPlayState(TechEngine::PlayState::Playing);
    }

    SECTION("Paused") {
        env.session.setPlayState(TechEngine::PlayState::Paused);
    }

    env.writeStages("Forward", "// vertex\n", "// fragment, second\n");
    env.apply();

    CHECK(std::filesystem::last_write_time(env.shaderFile("Forward")) == written);
    CHECK(env.loadedStage(handle, ShaderStage::Fragment) == "// fragment, first\n");
    CHECK(env.takeAndFinishUploads().empty());
}
