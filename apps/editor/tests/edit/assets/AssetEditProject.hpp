#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetTestFiles.hpp>
#include <assets/index/LooseSource.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace TechEngineTests {
    inline constexpr TechEngine::ResourceId PAINT_ID{0xED17000000000001};
    inline constexpr TechEngine::ResourceId SECOND_PAINT_ID{0xED17000000000002};
    inline constexpr TechEngine::ResourceId BROKEN_PAINT_ID{0xED17000000000003};
    inline constexpr TechEngine::ResourceId ENGINE_PAINT_ID{0xED17000000000004};
    inline constexpr TechEngine::ResourceId BASE_TEXTURE_ID{0xED17000000000010};
    inline constexpr TechEngine::ResourceId NORMAL_TEXTURE_ID{0xED17000000000011};
    inline constexpr TechEngine::ResourceId OTHER_TEXTURE_ID{0xED17000000000012};
    inline constexpr TechEngine::ResourceId BROKEN_TEXTURE_ID{0xED17000000000013};
    inline constexpr TechEngine::ResourceId SERVER_TEXTURE_ID{0xED17000000000014};
    inline constexpr TechEngine::ResourceId PLAIN_MESH_ID{0xED17000000000020};
    inline constexpr TechEngine::ResourceId EDITED_SETTINGS_ID{0xED17000000000030};
    inline constexpr TechEngine::ResourceId FORWARD_SHADER_ID{0xED17000000000031};
    inline constexpr TechEngine::ResourceId NOT_INDEXED_ID{0xED170000000000FF};

    inline constexpr std::string_view PAINT_FILE = "assets/client/Paint.tematerial";
    inline constexpr std::string_view PAINT_PATH = "project://assets/client/Paint.tematerial";
    inline constexpr std::string_view SECOND_PAINT_FILE = "assets/client/walls/Second.tematerial";
    inline constexpr std::string_view SECOND_PAINT_FOLDER = "assets/client/walls";
    inline constexpr std::string_view EDITED_SETTINGS_FILE = "assets/client/Renderer.terenderer";
    inline constexpr std::string_view EDITED_SETTINGS_PATH = "project://assets/client/Renderer.terenderer";

    // The position of each field in the asset type's visit.
    inline constexpr std::uint32_t MATERIAL_BASE_TEXTURE_FIELD = 6;
    inline constexpr std::uint32_t MATERIAL_ROUGHNESS_FIELD = 8;
    inline constexpr std::uint32_t MATERIAL_METALLIC_FIELD = 9;
    inline constexpr std::uint32_t MATERIAL_ORM_TEXTURE_FIELD = 10;
    inline constexpr std::uint32_t MATERIAL_FIELD_COUNT = 16;
    inline constexpr std::uint32_t TEXTURE_FILTER_FIELD = 2;
    inline constexpr std::uint32_t TEXTURE_FIELD_COUNT = 3;
    inline constexpr std::uint32_t SETTINGS_TONEMAP_FIELD = 0;
    inline constexpr std::uint32_t SETTINGS_FIELD_COUNT = 2;

    // On disk, with who names whom:
    //   Paint.tematerial names the Base texture as its base color and the Normal texture as its normal.
    //   walls/Second.tematerial names nothing. Broken.tematerial holds only a header.
    //   Renderer.terenderer names the Forward shader.
    //   The textures Base, Normal and Other load, Broken does not, and Server is on the server side.
    //   The engine folder holds Engine.tematerial, which names nothing.
    class AssetEditProject {
    private:
        ScratchDirectory m_scratch;
        TechEngine::MountTable m_mounts;
        TechEngine::ComponentRegistry m_registry;
        std::uint64_t m_selectionSequence = 0;

    public:
        TechEngine::FileAccess files;
        TechEngine::Scene scene;
        TechEngine::EditSession session;
        TechEngine::JobSystem jobs;
        TechEngine::AssetIndex index;
        TechEngine::LooseSource source;
        TechEngine::ResourceCache cache;
        TechEngine::AssetEditor editor;

        explicit AssetEditProject(const std::string_view name) : m_scratch(name), files(m_mounts), scene(registerEditComponents(m_registry)), source(files, index), cache(jobs), editor(session, cache, index, files) {
            m_scratch.makeDirectory("assets/common");
            m_scratch.makeDirectory(SECOND_PAINT_FOLDER);
            m_scratch.makeDirectory("assets/server");
            m_scratch.makeDirectory("engine/assets/common");
            m_scratch.makeDirectory("engine/assets/client");
            m_mounts.mount("project", m_scratch.root());
            m_mounts.mount("engine", m_scratch.root() / "engine");

            cache.registerLoader<TechEngine::Mesh>(TechEngine::MESH_KIND, TechEngine::MESH_TYPE_TAG, &TechEngine::Mesh::loadPayload);
            cache.registerLoader<TechEngine::Texture>(TechEngine::TEXTURE_KIND, TechEngine::TEXTURE_TYPE_TAG, &TechEngine::Texture::loadPayload);
            cache.registerLoader<TechEngine::Material>(TechEngine::MATERIAL_KIND, TechEngine::MATERIAL_TYPE_TAG, &TechEngine::Material::loadPayload);
            cache.registerLoader<TechEngine::Shader>(TechEngine::SHADER_KIND, TechEngine::SHADER_TYPE_TAG, &TechEngine::Shader::loadPayload);
            cache.registerLoader<TechEngine::RendererSettings>(TechEngine::RENDERER_SETTINGS_KIND, TechEngine::RENDERER_SETTINGS_TYPE_TAG, &TechEngine::RendererSettings::loadPayload);
            cache.markUploaded<TechEngine::Texture>();
            cache.markUploaded<TechEngine::Material>();
            cache.markUploaded<TechEngine::RendererSettings>();
            cache.closeLoaders();
            cache.setSource(source);

            writeMaterial(PAINT_FILE, makePaint());
            TechEngine::Material plain;
            plain.id = SECOND_PAINT_ID;
            writeMaterial(SECOND_PAINT_FILE, plain);
            plain.id = ENGINE_PAINT_ID;
            writeMaterial("engine/assets/client/Engine.tematerial", plain);
            writeBytes(m_scratch, "assets/client/Broken.tematerial", assetBytes(TechEngine::MATERIAL_KIND, BROKEN_PAINT_ID, "x"));
            writeTexture("assets/client/Base.tetexture", BASE_TEXTURE_ID);
            writeTexture("assets/client/Normal.tetexture", NORMAL_TEXTURE_ID);
            writeTexture("assets/client/Other.tetexture", OTHER_TEXTURE_ID);
            writeTexture("assets/server/Server.tetexture", SERVER_TEXTURE_ID);
            writeBytes(m_scratch, "assets/client/Broken.tetexture", assetBytes(TechEngine::TEXTURE_KIND, BROKEN_TEXTURE_ID, "x"));
            writeBytes(m_scratch, "assets/client/Plain.temesh", assetBytes(TechEngine::MESH_KIND, PLAIN_MESH_ID, "x"));
            writeForwardShader();
            std::vector<std::byte> bytes;
            makeSettings().write(bytes);
            writeBytes(m_scratch, EDITED_SETTINGS_FILE, bytes);

            REQUIRE(index.build(files, "project://assets", "engine://assets") == std::error_code{});
        }

        ~AssetEditProject() {
            editor.releaseAll();
            finishUploads();
            cache.drainFrees();
        }

        AssetEditProject(const AssetEditProject&) = delete;

        AssetEditProject& operator=(const AssetEditProject&) = delete;

        static TechEngine::Material makePaint() {
            TechEngine::Material paint;
            paint.id = PAINT_ID;
            paint.baseColorFactor = TechEngine::Vec4(0.8f, 0.1f, 0.2f, 1.0f);
            paint.roughnessFactor = 0.75f;
            paint.baseColorTexture = TechEngine::AssetRef<TechEngine::Texture>{BASE_TEXTURE_ID, {}};
            paint.normalTexture = TechEngine::AssetRef<TechEngine::Texture>{NORMAL_TEXTURE_ID, {}};
            return paint;
        }

        static TechEngine::RendererSettings makeSettings() {
            TechEngine::RendererSettings settings;
            settings.id = EDITED_SETTINGS_ID;
            settings.forwardShader = TechEngine::AssetRef<TechEngine::Shader>{FORWARD_SHADER_ID, {}};
            settings.tonemap = TechEngine::Tonemap::AcesFitted;
            settings.antiAliasing = TechEngine::AntiAliasing::Msaa8x;
            return settings;
        }

        const std::filesystem::path& root() const {
            return m_scratch.root();
        }

        // As a browser click and the publish after it.
        void selectAssets(std::vector<TechEngine::ResourceId> assets) {
            m_selectionSequence++;
            session.setAssetSelection(std::move(assets), m_selectionSequence);
            editor.updateHolds();
        }

        TechEngine::EditorSnapshot snapshot() const {
            TechEngine::EditorSnapshot out;
            session.buildSnapshot(scene, m_registry, out);
            return out;
        }

        // Adds no hold of its own, so it is false for an asset that nothing holds.
        template<typename T>
        bool copyHeld(const TechEngine::ResourceId id, T& out) {
            TechEngine::ResourceHandle<T> handle;
            REQUIRE(cache.request(id, handle) == std::error_code{});
            const T* payload = cache.resolve(handle);
            const bool isHeld = payload != nullptr;
            if (isHeld) {
                out = *payload;
            }
            cache.release(handle);
            cache.drainFrees();
            return isHeld;
        }

        TechEngine::Material getMaterial(const TechEngine::ResourceId id) {
            TechEngine::Material material;
            REQUIRE(copyHeld(id, material));
            return material;
        }

        TechEngine::RendererSettings getSettings() {
            TechEngine::RendererSettings settings;
            REQUIRE(copyHeld(EDITED_SETTINGS_ID, settings));
            return settings;
        }

        bool isHeld(const TechEngine::ResourceId material) {
            TechEngine::Material unused;
            return copyHeld(material, unused);
        }

        TechEngine::Material readMaterialFile(const std::string_view path) const {
            std::vector<std::byte> bytes;
            REQUIRE(files.read(path, bytes) == std::error_code{});
            TechEngine::Material material;
            REQUIRE(material.read(bytes) == std::error_code{});
            return material;
        }

        // What render receives, with every upload finished as it finishes them.
        std::vector<TechEngine::ResourceUploadRecord> finishUploads() {
            std::vector<TechEngine::ResourceUploadRecord> records;
            cache.takeUploads(records);
            std::vector<TechEngine::FinishedUpload> finished;
            for (const TechEngine::ResourceUploadRecord& record: records) {
                if (record.kind == TechEngine::ResourceUploadKind::Upload) {
                    finished.push_back(TechEngine::FinishedUpload{record.slot, record.token});
                }
            }
            cache.finishUploads(finished);
            return records;
        }

        TechEngine::ResourceSlotId slotOf(const TechEngine::ResourceId texture) {
            TechEngine::ResourceHandle<TechEngine::Texture> handle;
            REQUIRE(cache.request(texture, handle) == std::error_code{});
            const TechEngine::ResourceSlotId slot = handle.slot();
            cache.release(handle);
            return slot;
        }

    private:
        void writeMaterial(const std::string_view file, const TechEngine::Material& material) const {
            std::vector<std::byte> bytes;
            material.write(bytes);
            writeBytes(m_scratch, file, bytes);
        }

        void writeTexture(const std::string_view file, const TechEngine::ResourceId id) const {
            TechEngine::Texture texture;
            texture.id = id;
            texture.format = TechEngine::TextureFormat::Bc7Unorm;
            texture.width = 1;
            texture.height = 1;
            texture.mips.emplace_back(static_cast<std::size_t>(TechEngine::Texture::mipByteSize(texture.format, 1, 1, 0)));
            std::vector<std::byte> bytes;
            texture.write(bytes);
            writeBytes(m_scratch, file, bytes);
        }

        void writeForwardShader() const {
            TechEngine::Shader shader;
            shader.id = FORWARD_SHADER_ID;
            shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Vertex, "assets/client/Forward.vert.glsl", {}, "void main() {}\n"});
            shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Fragment, "assets/client/Forward.frag.glsl", {}, "void main() {}\n"});
            std::vector<std::byte> bytes;
            shader.write(bytes);
            writeBytes(m_scratch, "assets/client/Forward.teshader", bytes);
        }
    };
}
