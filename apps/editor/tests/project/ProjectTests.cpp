#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/assets/AssetSource.hpp>
#include <TechEngine/core/assets/PackSource.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/BootRecord.hpp>
#include <TechEngine/core/resources/PackReader.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <edit/project/ExportCommand.hpp>
#include <edit/project/SetStartupSceneCommand.hpp>
#include <edit/session/EditSession.hpp>
#include <project/Project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::AssetAvailability;
using TechEngine::AssetIndex;
using TechEngine::BootRecord;
using TechEngine::ComponentRegistry;
using TechEngine::FileAccess;
using TechEngine::FileError;
using TechEngine::FileStatus;
using TechEngine::MESH_TYPE_TAG;
using TechEngine::MountTable;
using TechEngine::PackEntry;
using TechEngine::PackReader;
using TechEngine::PackSource;
using TechEngine::Project;
using TechEngine::ProjectError;
using TechEngine::RENDERER_SETTINGS_SYSTEM;
using TechEngine::RENDERER_SETTINGS_TYPE_TAG;
using TechEngine::ResourceId;
using TechEngine::Role;
using TechEngine::SCENE_KIND;
using TechEngine::SCENE_TYPE_TAG;
using TechEngine::SHADER_TYPE_TAG;
using TechEngine::Side;
using TechEngineTests::assetBytes;
using TechEngineTests::ScratchDirectory;
using TechEngineTests::writeBytes;

namespace {
    // mounts is declared before files, so the reference files captures is already alive; the
    // mount() call lands afterwards because FileAccess only stores a pointer to the table.
    struct MountedProject {
        ScratchDirectory scratch;
        MountTable mounts;
        FileAccess files;

        explicit MountedProject(std::string_view name) : scratch{name}, files{mounts} {
            mounts.mount("project", scratch.root());
        }
    };

    constexpr std::string_view GOOD_MANIFEST = "name = \"Sandbox\"\n";

    constexpr ResourceId EXPORT_SCENE_ID{0x1100000000000001};
    constexpr ResourceId EXPORT_CLIENT_ID{0x2200000000000002};
    constexpr ResourceId EXPORT_SERVER_ID{0x3300000000000003};
    constexpr ResourceId EXPORT_UNINDEXED_ID{0x4400000000000004};
    constexpr ResourceId EXPORT_MESH_ID{0x5500000000000005};
    constexpr ResourceId EXPORT_SERVER_MESH_ID{0x6600000000000006};
    constexpr ResourceId EXPORT_LINKED_SCENE_ID{0x7700000000000007};
    constexpr ResourceId EXPORT_MATERIAL_ID{0x8800000000000008};
    constexpr ResourceId EXPORT_SECOND_MATERIAL_ID{0x9900000000000009};
    constexpr ResourceId EXPORT_TEXTURE_ID{0xaa0000000000000a};
    constexpr ResourceId EXPORT_SETTINGS_ID{0xbb0000000000000b};
    constexpr ResourceId EXPORT_SHADER_ID{0xcc0000000000000c};
    constexpr ResourceId EXPORT_SHADED_SETTINGS_ID{0xee0000000000000e};

    constexpr std::string_view RUNTIME_STAND_IN = "a stand-in for the runtime executable";

    void registerExportComponents(ComponentRegistry& registry) {
        registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
        registry.registerComponent<TechEngine::Transform>(TechEngine::Transform::tag);
        registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
        registry.registerComponent<TechEngine::MeshRenderer>(TechEngine::MeshRenderer::tag);
    }

    void registerExportLoaders(TechEngine::ResourceCache& cache) {
        cache.registerLoader<TechEngine::SceneBytes>(SCENE_KIND, SCENE_TYPE_TAG, &TechEngine::SceneBytes::loadPayload);
        cache.registerLoader<TechEngine::Mesh>(TechEngine::MESH_KIND, MESH_TYPE_TAG, &TechEngine::Mesh::loadPayload);
        cache.registerLoader<TechEngine::Material>(TechEngine::MATERIAL_KIND, TechEngine::MATERIAL_TYPE_TAG, &TechEngine::Material::loadPayload);
        cache.registerLoader<TechEngine::Texture>(TechEngine::TEXTURE_KIND, TechEngine::TEXTURE_TYPE_TAG, &TechEngine::Texture::loadPayload);
        cache.registerLoader<TechEngine::Shader>(TechEngine::SHADER_KIND, SHADER_TYPE_TAG, &TechEngine::Shader::loadPayload);
        cache.registerLoader<TechEngine::RendererSettings>(TechEngine::RENDERER_SETTINGS_KIND, RENDERER_SETTINGS_TYPE_TAG, &TechEngine::RendererSettings::loadPayload);
        cache.closeLoaders();
    }

    std::vector<std::byte> rendererSettingsNaming(const ResourceId id, const ResourceId forwardShader) {
        TechEngine::RendererSettings settings;
        settings.id = id;
        settings.forwardShader.id = forwardShader;
        std::vector<std::byte> bytes;
        settings.write(bytes);
        return bytes;
    }

    std::vector<std::byte> shaderBytes(const ResourceId id) {
        TechEngine::Shader shader;
        shader.id = id;
        shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Vertex, "assets/client/Forward.vert.glsl", {}, "void main() {}\n"});
        shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Fragment, "assets/client/Forward.frag.glsl", {}, "void main() {}\n"});
        std::vector<std::byte> bytes;
        shader.write(bytes);
        return bytes;
    }

    std::vector<std::byte> sceneReferencing(const ResourceId id, const std::vector<ResourceId>& meshes) {
        ComponentRegistry registry;
        registerExportComponents(registry);
        TechEngine::Scene scene(registry);
        for (const ResourceId mesh: meshes) {
            const TechEngine::Entity entity = scene.createEntity();
            scene.addComponent<TechEngine::MeshRenderer>(entity, TechEngine::MeshRenderer{TechEngine::AssetRef<TechEngine::Mesh>{mesh, {}}});
        }
        std::vector<std::byte> bytes;
        TechEngine::SceneAsset{id}.write(scene, bytes);
        return bytes;
    }

    class ExportScratch {
    public:
        explicit ExportScratch(const std::string_view name) : m_scratch(name), m_files(m_mounts), m_outputFiles(m_outputMounts) {
            m_scratch.makeDirectory("assets/common");
            m_scratch.makeDirectory("assets/client");
            m_scratch.makeDirectory("assets/server");
            m_mounts.mount("project", m_scratch.root());
            m_outputMounts.mount("out", outFolder() / "Export" / "assets");
            registerExportComponents(m_registry);
            registerExportLoaders(m_resources);

            m_sceneBytes = sceneReferencing(EXPORT_SCENE_ID, {});
            writeBytes(m_scratch, "assets/common/start.tescene", m_sceneBytes);
            writeBytes(m_scratch, "assets/client/menu.tescene", sceneReferencing(EXPORT_CLIENT_ID, {}));
            writeBytes(m_scratch, "assets/server/arena.tescene", sceneReferencing(EXPORT_SERVER_ID, {}));
            writeBytes(m_scratch, "assets/client/Renderer.terenderer", rendererSettingsNaming(EXPORT_SETTINGS_ID, {}));
            m_scratch.writeFile("bin/runtime", RUNTIME_STAND_IN);
        }

        void writeAsset(const std::string_view relative, const std::vector<std::byte>& bytes) const {
            writeBytes(m_scratch, std::filesystem::path(relative), bytes);
        }

        void open(const std::string_view manifest) {
            m_scratch.writeFile("project.toml", manifest);
            REQUIRE(m_project.load(m_files, "project://project.toml") == std::error_code{});
            REQUIRE(m_index.build(m_files, "project://assets") == std::error_code{});
        }

        std::error_code runExport() {
            return m_project.exportTo(Role::Client, m_index, m_files, m_registry, m_resources, runtimePath(), outFolder());
        }

        void applyExportCommand(const TechEngine::EditSession& session) {
            TechEngine::Scene unused(m_registry);
            TechEngine::ExportCommand command{session, m_project, m_index, m_files, m_registry, m_resources, runtimePath(), outFolder(), [this](const bool exported) {
                                                  m_finishedCount++;
                                                  m_exported = exported;
                                              }};
            command.apply(unused);
        }

        void applySetStartupSceneCommand(const ResourceId id) {
            TechEngine::Scene unused(m_registry);
            TechEngine::SetStartupSceneCommand command{m_project, m_files, m_index, id};
            command.apply(unused);
        }

        std::filesystem::path outFolder() const {
            return m_scratch.root() / "export";
        }

        std::filesystem::path runtimePath() const {
            return m_scratch.root() / "bin" / "runtime";
        }

        const FileAccess& outputFiles() const {
            return m_outputFiles;
        }

        const std::vector<std::byte>& sceneBytes() const {
            return m_sceneBytes;
        }

        int finishedCount() const {
            return m_finishedCount;
        }

        bool exported() const {
            return m_exported;
        }

        BootRecord readBootRecord() const {
            PackReader common{m_outputFiles};
            REQUIRE(common.open("out://common.tepack") == std::error_code{});
            PackEntry entry;
            REQUIRE(common.bootRecord(entry));
            std::vector<std::byte> bytes;
            REQUIRE(common.read(entry, bytes) == std::error_code{});
            BootRecord record;
            REQUIRE(record.read(bytes) == std::error_code{});
            return record;
        }

    private:
        ScratchDirectory m_scratch;
        MountTable m_mounts;
        FileAccess m_files;
        MountTable m_outputMounts;
        FileAccess m_outputFiles;
        Project m_project;
        AssetIndex m_index;
        ComponentRegistry m_registry;
        TechEngine::JobSystem m_jobs;
        TechEngine::ResourceCache m_resources{m_jobs};
        std::vector<std::byte> m_sceneBytes;
        int m_finishedCount = 0;
        bool m_exported = false;
    };
}

static std::string manifestNaming(const ResourceId scene, const ResourceId rendererSettings = EXPORT_SETTINGS_ID) {
    return std::format("name = \"Export\"\n\n[export.client]\nstartupScene = \"{:#018x}\"\n\n[settings]\nrenderer = \"{:#018x}\"\n", scene.value(), rendererSettings.value());
}

static std::string manifestWithoutSettings(const ResourceId scene) {
    return std::format("name = \"Export\"\n\n[export.client]\nstartupScene = \"{:#018x}\"\n", scene.value());
}

static std::size_t entryCount(const FileAccess& files, const std::string_view pack) {
    PackReader reader{files};
    REQUIRE(reader.open(pack) == std::error_code{});
    return reader.getEntries().size();
}

TEST_CASE("load reads the name and derives the root", "[editor][project][os]") {
    MountedProject env{"projectLoadGood"};
    env.scratch.writeFile("project.toml", GOOD_MANIFEST);

    Project project;

    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});
    CHECK(project.name() == "Sandbox");
    CHECK(project.root() == env.scratch.root());
}

TEST_CASE("load returns ParseFailed on a malformed manifest", "[editor][project][os]") {
    MountedProject env{"projectLoadMalformed"};
    env.scratch.writeFile("project.toml", "name = [unclosed\n");

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == ProjectError::ParseFailed);
}

TEST_CASE("load passes NotFound through when the manifest is missing", "[editor][project][os]") {
    MountedProject env{"projectLoadMissing"};

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == FileError::NotFound);
}

TEST_CASE("load passes InvalidPath through for a manifest path that escapes the root", "[editor][project][os]") {
    MountedProject env{"projectLoadEscapes"};
    env.scratch.writeFile("project.toml", GOOD_MANIFEST);

    Project project;

    CHECK(project.load(env.files, "project://../project.toml") == FileError::InvalidPath);
}

TEST_CASE("load returns SchemaInvalid when name is missing", "[editor][project][os]") {
    MountedProject env{"projectLoadNoName"};
    env.scratch.writeFile("project.toml", "unrelated = 1\n");

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == ProjectError::SchemaInvalid);
}

TEST_CASE("load returns SchemaInvalid when name is not a string", "[editor][project][os]") {
    MountedProject env{"projectLoadBadName"};
    env.scratch.writeFile("project.toml", "name = 7\n");

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == ProjectError::SchemaInvalid);
}

TEST_CASE("save round-trips through load", "[editor][project][os]") {
    MountedProject env{"projectSaveRoundTrip"};
    env.scratch.writeFile("project.toml", GOOD_MANIFEST);

    Project source;
    REQUIRE(source.load(env.files, "project://project.toml") == std::error_code{});
    REQUIRE(source.save(env.files, "project://copy.toml") == std::error_code{});

    Project reloaded;
    REQUIRE(reloaded.load(env.files, "project://copy.toml") == std::error_code{});
    CHECK(reloaded.name() == source.name());
}

TEST_CASE("load reads an optional client startup scene", "[editor][project][os]") {
    MountedProject env{"projectLoadClientStartupScene"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[export.client]\nstartupScene = \"0x3f9a2c41d07e88b5\"\n");

    Project project;

    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});
    CHECK(project.getExportStartupScene(Role::Client) == ResourceId(0x3f9a2c41d07e88b5));
}

TEST_CASE("load leaves the client startup scene null when the key is absent", "[editor][project][os]") {
    MountedProject env{"projectLoadNoClientStartupScene"};
    env.scratch.writeFile("project.toml", GOOD_MANIFEST);

    Project project;

    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});
    CHECK_FALSE(project.getExportStartupScene(Role::Client).valid());
}

TEST_CASE("load returns SchemaInvalid when the client startup scene is not a string", "[editor][project][os]") {
    MountedProject env{"projectLoadClientStartupSceneInteger"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[export.client]\nstartupScene = 42\n");

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == ProjectError::SchemaInvalid);
}

TEST_CASE("load returns SchemaInvalid when the client startup scene is not a hex id", "[editor][project][os]") {
    MountedProject env{"projectLoadClientStartupSceneText"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[export.client]\nstartupScene = \"level one\"\n");

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == ProjectError::SchemaInvalid);
}

TEST_CASE("a failed load keeps the previous client startup scene and name", "[editor][project][os]") {
    MountedProject env{"projectLoadClientStartupSceneKept"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[export.client]\nstartupScene = \"0x00000000000000aa\"\n");
    env.scratch.writeFile("broken.toml", "name = \"Other\"\n\n[export.client]\nstartupScene = \"level one\"\n");

    Project project;
    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});

    CHECK(project.load(env.files, "project://broken.toml") == ProjectError::SchemaInvalid);
    CHECK(project.name() == "Sandbox");
    CHECK(project.getExportStartupScene(Role::Client) == ResourceId(0xaa));
}

TEST_CASE("save round-trips the client startup scene through load", "[editor][project][os]") {
    MountedProject env{"projectSaveClientStartupScene"};
    env.scratch.writeFile("project.toml", GOOD_MANIFEST);

    Project source;
    REQUIRE(source.load(env.files, "project://project.toml") == std::error_code{});

    SECTION("a set id, including one with the top bit set") {
        source.setExportStartupScene(Role::Client, ResourceId(0xf00dcafe12345678));
        REQUIRE(source.save(env.files, "project://copy.toml") == std::error_code{});

        Project reloaded;
        REQUIRE(reloaded.load(env.files, "project://copy.toml") == std::error_code{});
        CHECK(reloaded.getExportStartupScene(Role::Client) == ResourceId(0xf00dcafe12345678));
        CHECK(reloaded.name() == "Sandbox");
    }

    SECTION("a null id") {
        REQUIRE(source.save(env.files, "project://copy.toml") == std::error_code{});

        Project reloaded;
        REQUIRE(reloaded.load(env.files, "project://copy.toml") == std::error_code{});
        CHECK_FALSE(reloaded.getExportStartupScene(Role::Client).valid());
    }
}

TEST_CASE("load reads each [settings] entry", "[editor][project][os]") {
    MountedProject env{"projectLoadSettings"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings]\nrenderer = \"0x9d01e6a2b4c7f315\"\naudio = \"0x00000000000000a1\"\n");

    Project project;

    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});
    CHECK(project.getSystemSettings(RENDERER_SETTINGS_SYSTEM) == ResourceId(0x9d01e6a2b4c7f315));
    CHECK(project.getSystemSettings("audio") == ResourceId(0xa1));
    CHECK_FALSE(project.getSystemSettings("physics").valid());
}

TEST_CASE("load leaves every system's settings null when [settings] is absent or empty", "[editor][project][os]") {
    MountedProject env{"projectLoadNoSettings"};

    SECTION("absent") {
        env.scratch.writeFile("project.toml", GOOD_MANIFEST);
    }

    SECTION("empty") {
        env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings]\n");
    }

    Project project;

    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});
    CHECK_FALSE(project.getSystemSettings(RENDERER_SETTINGS_SYSTEM).valid());
}

TEST_CASE("load returns SchemaInvalid when a [settings] value is not an id string", "[editor][project][os]") {
    MountedProject env{"projectLoadBadSettings"};

    SECTION("an integer") {
        env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings]\nrenderer = 42\n");
    }

    SECTION("text that is not a hex id") {
        env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings]\nrenderer = \"forward\"\n");
    }

    SECTION("too few hex digits") {
        env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings]\nrenderer = \"0x9d01\"\n");
    }

    SECTION("a table instead of a value") {
        env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings.renderer]\nid = \"0x9d01e6a2b4c7f315\"\n");
    }

    SECTION("settings that is not a table") {
        env.scratch.writeFile("project.toml", "name = \"Sandbox\"\nsettings = \"0x9d01e6a2b4c7f315\"\n");
    }

    Project project;

    CHECK(project.load(env.files, "project://project.toml") == ProjectError::SchemaInvalid);
}

TEST_CASE("a failed load keeps the previous settings", "[editor][project][os]") {
    MountedProject env{"projectLoadSettingsKept"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[settings]\nrenderer = \"0x00000000000000bb\"\n");
    env.scratch.writeFile("broken.toml", "name = \"Other\"\n\n[settings]\nrenderer = \"forward\"\n");

    Project project;
    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});

    CHECK(project.load(env.files, "project://broken.toml") == ProjectError::SchemaInvalid);
    CHECK(project.getSystemSettings(RENDERER_SETTINGS_SYSTEM) == ResourceId(0xbb));
}

TEST_CASE("save round-trips [settings] through load, an id with the top bit set included", "[editor][project][os]") {
    MountedProject env{"projectSaveSettings"};
    env.scratch.writeFile("project.toml", "name = \"Sandbox\"\n\n[export.client]\nstartupScene = \"0x00000000000000aa\"\n\n[settings]\nrenderer = \"0xf00dcafe12345678\"\naudio = \"0x00000000000000a1\"\n");

    Project source;
    REQUIRE(source.load(env.files, "project://project.toml") == std::error_code{});
    REQUIRE(source.save(env.files, "project://copy.toml") == std::error_code{});

    Project reloaded;
    REQUIRE(reloaded.load(env.files, "project://copy.toml") == std::error_code{});
    CHECK(reloaded.getSystemSettings(RENDERER_SETTINGS_SYSTEM) == ResourceId(0xf00dcafe12345678));
    CHECK(reloaded.getSystemSettings("audio") == ResourceId(0xa1));
    CHECK(reloaded.getExportStartupScene(Role::Client) == ResourceId(0xaa));
}

TEST_CASE("save writes no settings table when the project names no settings", "[editor][project][os]") {
    MountedProject env{"projectSaveNoSettings"};
    env.scratch.writeFile("project.toml", GOOD_MANIFEST);

    Project project;
    REQUIRE(project.load(env.files, "project://project.toml") == std::error_code{});
    REQUIRE(project.save(env.files, "project://copy.toml") == std::error_code{});

    std::vector<std::byte> bytes;
    REQUIRE(env.files.read("project://copy.toml", bytes) == std::error_code{});
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    CHECK(text.find("settings") == std::string_view::npos);
}

TEST_CASE("exportTo writes only the client target's packs under <folder>/<project name>/assets", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportWritesPacks"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));

    REQUIRE(scratch.runExport() == std::error_code{});

    FileStatus status;
    CHECK(scratch.outputFiles().status("out://common.tepack", status) == std::error_code{});
    CHECK(scratch.outputFiles().status("out://client.tepack", status) == std::error_code{});
    CHECK(scratch.outputFiles().status("out://server.tepack", status) == FileError::NotFound);
}

TEST_CASE("exportTo packs only what its roots reach: the common scene into common, the renderer settings into client", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportPacksReached"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    REQUIRE(scratch.runExport() == std::error_code{});

    PackReader common{scratch.outputFiles()};
    REQUIRE(common.open("out://common.tepack") == std::error_code{});
    REQUIRE(common.getEntries().size() == 1);
    PackEntry entry;
    REQUIRE(common.find(EXPORT_SCENE_ID, entry));
    CHECK(entry.typeTag == SCENE_TYPE_TAG);
    std::vector<std::byte> payload;
    REQUIRE(common.read(entry, payload) == std::error_code{});
    CHECK(payload == scratch.sceneBytes());

    PackReader client{scratch.outputFiles()};
    REQUIRE(client.open("out://client.tepack") == std::error_code{});
    REQUIRE(client.getEntries().size() == 1);
    PackEntry settings;
    REQUIRE(client.find(EXPORT_SETTINGS_ID, settings));
    CHECK(settings.typeTag == RENDERER_SETTINGS_TYPE_TAG);
}

TEST_CASE("exportTo puts a boot record for the client role in common", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportBootRecord"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    REQUIRE(scratch.runExport() == std::error_code{});

    const BootRecord record = scratch.readBootRecord();

    CHECK(record.startupScene == EXPORT_SCENE_ID);
    REQUIRE(record.systemSettings.size() == 1);
    CHECK(record.systemSettings[0].system == RENDERER_SETTINGS_SYSTEM);
    CHECK(record.systemSettings[0].settings == EXPORT_SETTINGS_ID);
    REQUIRE(record.rolePacks.size() == 1);
    CHECK(record.rolePacks[0].role == Role::Client);
    CHECK(std::ranges::is_permutation(record.rolePacks[0].packs, std::vector<std::string>{"common.tepack", "client.tepack"}));
    REQUIRE(record.sides.size() == 2);
    const auto sceneSide = std::ranges::find(record.sides, EXPORT_SCENE_ID, &TechEngine::ResourceSide::id);
    REQUIRE(sceneSide != record.sides.end());
    CHECK(sceneSide->side == Side::Common);
    const auto settingsSide = std::ranges::find(record.sides, EXPORT_SETTINGS_ID, &TechEngine::ResourceSide::id);
    REQUIRE(settingsSide != record.sides.end());
    CHECK(settingsSide->side == Side::Client);
}

TEST_CASE("the client role reads the startup scene from the exported packs", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportClientReads"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    REQUIRE(scratch.runExport() == std::error_code{});
    const BootRecord record = scratch.readBootRecord();

    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    REQUIRE(source.find(EXPORT_SCENE_ID) == AssetAvailability::Present);
    std::vector<std::byte> bytes;
    REQUIRE(source.read(EXPORT_SCENE_ID, bytes) == std::error_code{});
    CHECK(bytes == scratch.sceneBytes());
}

TEST_CASE("exportTo packs a client startup scene into client.tepack", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportClientScene"};
    scratch.open(manifestNaming(EXPORT_CLIENT_ID));
    REQUIRE(scratch.runExport() == std::error_code{});
    const BootRecord record = scratch.readBootRecord();

    CHECK(record.startupScene == EXPORT_CLIENT_ID);
    REQUIRE(record.sides.size() == 2);
    const auto sceneSide = std::ranges::find(record.sides, EXPORT_CLIENT_ID, &TechEngine::ResourceSide::id);
    REQUIRE(sceneSide != record.sides.end());
    CHECK(sceneSide->side == Side::Client);
    CHECK(entryCount(scratch.outputFiles(), "out://common.tepack") == 0);
    CHECK(entryCount(scratch.outputFiles(), "out://client.tepack") == 2);

    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    CHECK(source.find(EXPORT_CLIENT_ID) == AssetAvailability::Present);
}

TEST_CASE("exportTo returns NoStartupScene when the target names none", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportNoScene"};
    scratch.open(GOOD_MANIFEST);

    CHECK(scratch.runExport() == ProjectError::NoStartupScene);
}

TEST_CASE("exportTo returns UnknownStartupScene when the startup scene is not indexed", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportUnknownScene"};
    scratch.open(manifestNaming(EXPORT_UNINDEXED_ID));

    CHECK(scratch.runExport() == ProjectError::UnknownStartupScene);
}

TEST_CASE("exportTo returns StartupSceneNotInTarget for a client target whose scene is a server asset", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportServerScene"};
    scratch.open(manifestNaming(EXPORT_SERVER_ID));

    CHECK(scratch.runExport() == ProjectError::StartupSceneNotInTarget);
}

TEST_CASE("a repeat export reuses the project folder and keeps the files it does not own", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportReusesFolder"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    const std::filesystem::path out = scratch.outFolder();
    std::filesystem::create_directories(out / "Export" / "assets");
    {
        std::ofstream keep{out / "Export" / "keep.txt"};
        keep << "keep";
        std::ofstream stale{out / "Export" / "assets" / "server.tepack"};
        stale << "a pack this target does not ship";
        std::ofstream oldRuntime{out / "Export" / "runtime"};
        oldRuntime << "an older runtime";
    }

    REQUIRE(scratch.runExport() == std::error_code{});
    REQUIRE(scratch.runExport() == std::error_code{});

    std::vector<std::filesystem::path> folders;
    for (const std::filesystem::directory_entry& entry: std::filesystem::directory_iterator(out)) {
        folders.push_back(entry.path().filename());
    }
    CHECK(folders == std::vector<std::filesystem::path>{"Export"});
    CHECK(std::filesystem::exists(out / "Export" / "keep.txt"));
    CHECK(std::filesystem::exists(out / "Export" / "assets" / "common.tepack"));
    CHECK(std::filesystem::exists(out / "Export" / "assets" / "client.tepack"));
    CHECK_FALSE(std::filesystem::exists(out / "Export" / "assets" / "server.tepack"));
    CHECK(std::filesystem::file_size(out / "Export" / "runtime") == RUNTIME_STAND_IN.size());
    CHECK(scratch.readBootRecord().startupScene == EXPORT_SCENE_ID);
}

TEST_CASE("exportTo puts the runtime beside the target's assets folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportCopiesRuntime"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));

    REQUIRE(scratch.runExport() == std::error_code{});

    const std::filesystem::path copied = scratch.outFolder() / "Export" / "runtime";
    REQUIRE(std::filesystem::is_regular_file(copied));
    std::ifstream file{copied, std::ios::binary};
    const std::string contents{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    CHECK(contents == RUNTIME_STAND_IN);
}

TEST_CASE("the copied runtime keeps the source's permissions, execute bit included", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportKeepsExecuteBit"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    std::filesystem::permissions(scratch.runtimePath(), std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);

    REQUIRE(scratch.runExport() == std::error_code{});

    const std::filesystem::perms source = std::filesystem::status(scratch.runtimePath()).permissions();
    const std::filesystem::perms copied = std::filesystem::status(scratch.outFolder() / "Export" / "runtime").permissions();
    CHECK(copied == source);
#if !defined(_WIN32)
    CHECK((copied & std::filesystem::perms::owner_exec) != std::filesystem::perms::none);
#endif
}

TEST_CASE("exportTo returns NotFound when the runtime is missing, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportMissingRuntime"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    std::filesystem::remove(scratch.runtimePath());

    CHECK(scratch.runExport() == FileError::NotFound);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo refuses a runtime path that is a folder, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportRuntimeIsFolder"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    std::filesystem::remove(scratch.runtimePath());
    std::filesystem::create_directories(scratch.runtimePath());

    CHECK(scratch.runExport() == FileError::IsADirectory);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("the export command exports the saved files with or without unsaved edits", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportCommand"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    TechEngine::EditSession session;

    SECTION("no unsaved edits") {
        scratch.applyExportCommand(session);
    }

    SECTION("unsaved edits") {
        session.recordSceneChange();
        REQUIRE(session.hasUnsavedEdits());
        scratch.applyExportCommand(session);
    }

    CHECK(scratch.readBootRecord().startupScene == EXPORT_SCENE_ID);
    CHECK(std::filesystem::exists(scratch.outFolder() / "Export" / "runtime"));
    CHECK(scratch.finishedCount() == 1);
    CHECK(scratch.exported());
}

TEST_CASE("an export after the startup scene is set boots the new scene", "[editor][project][export][startup][os]") {
    ExportScratch scratch{"projectExportSetStartupScene"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID));
    REQUIRE(scratch.runExport() == std::error_code{});
    REQUIRE(scratch.readBootRecord().startupScene == EXPORT_SCENE_ID);

    scratch.applySetStartupSceneCommand(EXPORT_CLIENT_ID);
    REQUIRE(scratch.runExport() == std::error_code{});

    const BootRecord record = scratch.readBootRecord();
    CHECK(record.startupScene == EXPORT_CLIENT_ID);
    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    CHECK(source.find(EXPORT_CLIENT_ID) == AssetAvailability::Present);
}

TEST_CASE("a failed export command writes nothing", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportCommandFails"};
    scratch.open(GOOD_MANIFEST);
    const TechEngine::EditSession session;

    scratch.applyExportCommand(session);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
    CHECK(scratch.finishedCount() == 1);
    CHECK_FALSE(scratch.exported());
}

TEST_CASE("the dev project exports into a folder the runtime opens beside itself", "[editor][project][export][os][lfs]") {
    const ScratchDirectory scratch{"projectExportDevProject"};
    const std::filesystem::path runtimePath = scratch.writeFile("bin/runtime", RUNTIME_STAND_IN);
    MountTable mounts;
    FileAccess files{mounts};
    mounts.mount("project", TE_EDITOR_DEFAULT_PROJECT_ROOT);
    mounts.mount("engine", TE_EDITOR_TEST_ENGINE_ROOT);
    Project project;
    REQUIRE(project.load(files, "project://project.toml") == std::error_code{});
    AssetIndex index;
    REQUIRE(index.build(files, "project://assets", "engine://assets") == std::error_code{});
    ComponentRegistry registry;
    registerExportComponents(registry);
    TechEngine::JobSystem jobs;
    TechEngine::ResourceCache resources{jobs};
    registerExportLoaders(resources);

    REQUIRE(project.exportTo(Role::Client, index, files, registry, resources, runtimePath, scratch.root() / "out") == std::error_code{});

    const std::filesystem::path runtimeFolder = scratch.root() / "out" / project.name();
    CHECK(std::filesystem::is_regular_file(runtimeFolder / "runtime"));
    MountTable runtimeMounts;
    runtimeMounts.mount("assets", runtimeFolder / "assets");
    const FileAccess runtimeFiles{runtimeMounts};
    PackReader common{runtimeFiles};
    REQUIRE(common.open("assets://common.tepack") == std::error_code{});
    PackEntry bootEntry;
    REQUIRE(common.bootRecord(bootEntry));
    std::vector<std::byte> bootBytes;
    REQUIRE(common.read(bootEntry, bootBytes) == std::error_code{});
    BootRecord record;
    REQUIRE(record.read(bootBytes) == std::error_code{});
    CHECK(record.startupScene == project.getExportStartupScene(Role::Client));
    REQUIRE(record.systemSettings.size() == 1);
    CHECK(record.systemSettings[0].system == RENDERER_SETTINGS_SYSTEM);
    CHECK(record.systemSettings[0].settings == project.getSystemSettings(RENDERER_SETTINGS_SYSTEM));

    PackSource source{runtimeFiles};
    REQUIRE(source.open(record, Role::Client, "assets://") == std::error_code{});
    REQUIRE(source.find(record.startupScene) == AssetAvailability::Present);
    CHECK(source.find(record.systemSettings[0].settings) == AssetAvailability::Present);
    std::vector<std::byte> sceneBytes;
    REQUIRE(source.read(record.startupScene, sceneBytes) == std::error_code{});
    TechEngine::Scene scene(registry);
    CHECK(TechEngine::SceneAsset{}.read(sceneBytes, scene) == std::error_code{});
}

TEST_CASE("a failed export claims no project folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportFailsCleanly"};
    scratch.open(GOOD_MANIFEST);

    REQUIRE(scratch.runExport() == ProjectError::NoStartupScene);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

static std::vector<std::byte> meshBytes(const ResourceId id) {
    TechEngine::Mesh mesh;
    mesh.id = id;
    mesh.positions = {TechEngine::Vec3(-0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.0f, 0.5f, 0.0f)};
    mesh.indices = {0, 1, 2};
    mesh.slots = {TechEngine::MeshSlot{"Slot 0", 0, 3, TechEngine::ResourceId{}}};
    mesh.updateSlotBounds();
    std::vector<std::byte> bytes;
    mesh.write(bytes);
    return bytes;
}

static std::vector<std::byte> meshWithDefaults(const ResourceId id, const ResourceId firstMaterial, const ResourceId secondMaterial) {
    TechEngine::Mesh mesh;
    mesh.id = id;
    mesh.positions = {TechEngine::Vec3(-0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.0f, 0.5f, 0.0f)};
    mesh.indices = {0, 1, 2, 0, 2, 1};
    mesh.slots = {TechEngine::MeshSlot{"First", 0, 3, firstMaterial}, TechEngine::MeshSlot{"Second", 3, 3, secondMaterial}};
    mesh.updateSlotBounds();
    std::vector<std::byte> bytes;
    mesh.write(bytes);
    return bytes;
}

static std::vector<std::byte> materialNaming(const ResourceId id, const ResourceId baseColorTexture) {
    TechEngine::Material material;
    material.id = id;
    material.baseColorTexture.id = baseColorTexture;
    std::vector<std::byte> bytes;
    material.write(bytes);
    return bytes;
}

static std::vector<std::byte> textureBytes(const ResourceId id) {
    TechEngine::Texture texture;
    texture.id = id;
    texture.width = 4;
    texture.height = 4;
    const std::uint32_t levels = TechEngine::Texture::mipCount(texture.width, texture.height);
    for (std::uint32_t level = 0; level < levels; level++) {
        texture.mips.emplace_back(static_cast<std::size_t>(TechEngine::Texture::mipByteSize(texture.format, texture.width, texture.height, level)));
    }
    std::vector<std::byte> bytes;
    texture.write(bytes);
    return bytes;
}

static bool clientPacks(const ExportScratch& scratch, const ResourceId id) {
    PackReader client{scratch.outputFiles()};
    REQUIRE(client.open("out://client.tepack") == std::error_code{});
    PackEntry entry;
    return client.find(id, entry);
}

TEST_CASE("exportTo packs what each reached asset depends on: a mesh's default materials and a material's textures", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportPacksDependencies"};
    scratch.writeAsset("assets/client/Ship.temesh", meshWithDefaults(EXPORT_MESH_ID, EXPORT_MATERIAL_ID, EXPORT_SECOND_MATERIAL_ID));
    scratch.writeAsset("assets/client/Hull.tematerial", materialNaming(EXPORT_MATERIAL_ID, EXPORT_TEXTURE_ID));
    scratch.writeAsset("assets/client/Sail.tematerial", materialNaming(EXPORT_SECOND_MATERIAL_ID, EXPORT_TEXTURE_ID));
    scratch.writeAsset("assets/client/Wood.tetexture", textureBytes(EXPORT_TEXTURE_ID));
    scratch.writeAsset("assets/common/linked.tescene", sceneReferencing(EXPORT_LINKED_SCENE_ID, {EXPORT_MESH_ID}));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    REQUIRE(scratch.runExport() == std::error_code{});

    CHECK(clientPacks(scratch, EXPORT_MESH_ID));
    CHECK(clientPacks(scratch, EXPORT_MATERIAL_ID));
    CHECK(clientPacks(scratch, EXPORT_SECOND_MATERIAL_ID));
    CHECK(clientPacks(scratch, EXPORT_TEXTURE_ID));
    CHECK(entryCount(scratch.outputFiles(), "out://client.tepack") == 5);
    const BootRecord record = scratch.readBootRecord();
    CHECK(record.sides.size() == 6);
    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    CHECK(source.find(EXPORT_TEXTURE_ID) == AssetAvailability::Present);
}

TEST_CASE("exportTo returns UnknownReference when a reached asset depends on an unindexed asset, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportUnknownDependency"};
    scratch.writeAsset("assets/client/Ship.temesh", meshWithDefaults(EXPORT_MESH_ID, EXPORT_MATERIAL_ID, EXPORT_MATERIAL_ID));
    scratch.writeAsset("assets/client/Hull.tematerial", materialNaming(EXPORT_MATERIAL_ID, EXPORT_UNINDEXED_ID));
    scratch.writeAsset("assets/common/linked.tescene", sceneReferencing(EXPORT_LINKED_SCENE_ID, {EXPORT_MESH_ID}));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    REQUIRE(scratch.runExport() == ProjectError::UnknownReference);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo returns the read error of a reached asset whose dependencies cannot be listed, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportBrokenDependency"};
    std::vector<std::byte> broken = materialNaming(EXPORT_MATERIAL_ID, EXPORT_TEXTURE_ID);
    broken.resize(broken.size() - 4);
    scratch.writeAsset("assets/client/Ship.temesh", meshWithDefaults(EXPORT_MESH_ID, EXPORT_MATERIAL_ID, EXPORT_MATERIAL_ID));
    scratch.writeAsset("assets/client/Hull.tematerial", broken);
    scratch.writeAsset("assets/common/linked.tescene", sceneReferencing(EXPORT_LINKED_SCENE_ID, {EXPORT_MESH_ID}));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    CHECK(scratch.runExport() == TechEngine::ReadError::Truncated);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo packs the mesh the startup scene references into client.tepack", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportPacksMesh"};
    const std::vector<std::byte> mesh = meshBytes(EXPORT_MESH_ID);
    scratch.writeAsset("assets/client/Triangle.temesh", mesh);
    scratch.writeAsset("assets/common/linked.tescene", sceneReferencing(EXPORT_LINKED_SCENE_ID, {EXPORT_MESH_ID, EXPORT_MESH_ID}));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    REQUIRE(scratch.runExport() == std::error_code{});

    CHECK(entryCount(scratch.outputFiles(), "out://common.tepack") == 1);
    PackReader client{scratch.outputFiles()};
    REQUIRE(client.open("out://client.tepack") == std::error_code{});
    REQUIRE(client.getEntries().size() == 2);
    PackEntry entry;
    REQUIRE(client.find(EXPORT_MESH_ID, entry));
    CHECK(entry.typeTag == MESH_TYPE_TAG);
    std::vector<std::byte> payload;
    REQUIRE(client.read(entry, payload) == std::error_code{});
    CHECK(payload == mesh);

    const BootRecord record = scratch.readBootRecord();
    REQUIRE(record.sides.size() == 3);
    const auto meshSide = std::ranges::find(record.sides, EXPORT_MESH_ID, &TechEngine::ResourceSide::id);
    REQUIRE(meshSide != record.sides.end());
    CHECK(meshSide->side == Side::Client);

    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    CHECK(source.find(EXPORT_MESH_ID) == AssetAvailability::Present);
}

TEST_CASE("exportTo lists a referenced server asset as absent for the client without packing it", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportServerReference"};
    scratch.writeAsset("assets/server/Collider.temesh", meshBytes(EXPORT_SERVER_MESH_ID));
    scratch.writeAsset("assets/common/linked.tescene", sceneReferencing(EXPORT_LINKED_SCENE_ID, {EXPORT_SERVER_MESH_ID}));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    REQUIRE(scratch.runExport() == std::error_code{});

    CHECK(entryCount(scratch.outputFiles(), "out://common.tepack") == 1);
    CHECK(entryCount(scratch.outputFiles(), "out://client.tepack") == 1);
    const BootRecord record = scratch.readBootRecord();
    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    CHECK(source.find(EXPORT_SERVER_MESH_ID) == AssetAvailability::AbsentForRole);
}

TEST_CASE("exportTo returns UnknownReference when the startup scene references an unindexed asset, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportUnknownReference"};
    scratch.writeAsset("assets/common/linked.tescene", sceneReferencing(EXPORT_LINKED_SCENE_ID, {EXPORT_UNINDEXED_ID}));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    REQUIRE(scratch.runExport() == ProjectError::UnknownReference);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo returns the read error of a startup scene that does not parse, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportSceneDoesNotParse"};
    scratch.writeAsset("assets/common/broken.tescene", assetBytes(SCENE_KIND, EXPORT_LINKED_SCENE_ID, "not a scene"));
    scratch.open(manifestNaming(EXPORT_LINKED_SCENE_ID));

    CHECK(scratch.runExport() == TechEngine::ReadError::Truncated);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo returns NoSystemSettings when project.toml names no renderer settings, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportNoRendererSettings"};
    scratch.open(manifestWithoutSettings(EXPORT_SCENE_ID));

    REQUIRE(scratch.runExport() == ProjectError::NoSystemSettings);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo returns UnknownSystemSettings when the renderer settings are not indexed, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportUnknownRendererSettings"};
    scratch.open(manifestNaming(EXPORT_SCENE_ID, EXPORT_UNINDEXED_ID));

    REQUIRE(scratch.runExport() == ProjectError::UnknownSystemSettings);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo packs the renderer settings and the shader they name, and lists them in the boot record", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportPacksShaders"};
    scratch.writeAsset("assets/client/Shaded.terenderer", rendererSettingsNaming(EXPORT_SHADED_SETTINGS_ID, EXPORT_SHADER_ID));
    scratch.writeAsset("assets/client/Forward.teshader", shaderBytes(EXPORT_SHADER_ID));
    scratch.open(manifestNaming(EXPORT_SCENE_ID, EXPORT_SHADED_SETTINGS_ID));

    REQUIRE(scratch.runExport() == std::error_code{});

    CHECK(clientPacks(scratch, EXPORT_SHADED_SETTINGS_ID));
    CHECK(clientPacks(scratch, EXPORT_SHADER_ID));
    CHECK_FALSE(clientPacks(scratch, EXPORT_SETTINGS_ID));
    CHECK(entryCount(scratch.outputFiles(), "out://client.tepack") == 2);

    const BootRecord record = scratch.readBootRecord();
    REQUIRE(record.systemSettings.size() == 1);
    CHECK(record.systemSettings[0].system == RENDERER_SETTINGS_SYSTEM);
    CHECK(record.systemSettings[0].settings == EXPORT_SHADED_SETTINGS_ID);
    PackSource source{scratch.outputFiles()};
    REQUIRE(source.open(record, Role::Client, "out://") == std::error_code{});
    CHECK(source.find(EXPORT_SHADED_SETTINGS_ID) == AssetAvailability::Present);
    CHECK(source.find(EXPORT_SHADER_ID) == AssetAvailability::Present);
}

TEST_CASE("exportTo returns UnknownReference when the renderer settings name an unindexed shader, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportUnknownShader"};
    scratch.writeAsset("assets/client/Shaded.terenderer", rendererSettingsNaming(EXPORT_SHADED_SETTINGS_ID, EXPORT_UNINDEXED_ID));
    scratch.open(manifestNaming(EXPORT_SCENE_ID, EXPORT_SHADED_SETTINGS_ID));

    REQUIRE(scratch.runExport() == ProjectError::UnknownReference);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}

TEST_CASE("exportTo returns SystemSettingsNotInTarget for renderer settings on a side the client target does not ship, and claims no folder", "[editor][project][export][os]") {
    ExportScratch scratch{"projectExportServerRendererSettings"};
    scratch.writeAsset("assets/server/Shaded.terenderer", rendererSettingsNaming(EXPORT_SHADED_SETTINGS_ID, {}));
    scratch.open(manifestNaming(EXPORT_SCENE_ID, EXPORT_SHADED_SETTINGS_ID));

    REQUIRE(scratch.runExport() == ProjectError::SystemSettingsNotInTarget);

    CHECK_FALSE(std::filesystem::exists(scratch.outFolder()));
}
