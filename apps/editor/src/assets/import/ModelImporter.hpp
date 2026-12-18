#pragma once

#include <TechEngine/core/assets/ImportBlock.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>

#include <assets/import/ImportProgress.hpp>
#include <assets/index/AssetIndex.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

struct aiMesh;
struct aiNode;
struct aiScene;

namespace TechEngine {
    class FileAccess;
    class MaterialImporter;
    class MeshImporter;
    struct MaterialPlan;
    struct Mesh;
    struct Model;
    struct ModelNode;
    struct TransformValues;

    enum class ImportMode : std::uint8_t {
        Model,
        MergedMesh,
    };

    struct ModelImportRequest {
        std::string sourcePath;
        // The side of the assets folder the source file is in, which its outputs share.
        Side side = Side::Client;
        ImportSettings settings;
        ImportMode mode = ImportMode::Model;
        // The output folder's name, beside the source. Empty takes the source file's name.
        std::string name;
    };

    struct ModelImportResult {
        std::string folder;
        // Zero for a merged mesh.
        std::uint32_t nodeCount = 0;
        // The root asset first: the model, then one record per written mesh in the order assimp lists the meshes, or the
        // merged mesh alone. Then each written texture and each material.
        std::vector<AssetRecord> records;
    };

    class ModelImporter {
    private:
        struct SourceMesh;
        struct MergedPart;
        class ReadProgress;

        FileAccess* m_files = nullptr;
        std::function<ResourceId()> m_generateId;

    public:
        // generateId must return a new id on every call.
        ModelImporter(FileAccess& files, std::function<ResourceId()> generateId);

        // The folder beside the source named name, or the source's own name when name is empty. A suffix of 0 adds
        // nothing, and 1 turns Sponza.gltf into Sponza_1.
        static std::string importFolder(std::string_view sourcePath, std::string_view name, std::uint32_t suffix);

        static std::string rootAssetPath(std::string_view folder, ImportMode mode);

        // Writes into the first importFolder whose name is free. Writes nothing when it fails, and two imports at once never
        // share a folder. Reports the MODEL_*_STEP steps to progress.
        std::error_code importFile(const ModelImportRequest& request, ModelImportResult& out, ImportProgress progress = {}) const;

    private:
        // meshCount is the number of meshes made of triangles. Fails only with ProjectError::ImportCancelled.
        std::error_code readMeshes(const aiScene& scene, std::string_view sourcePath, const std::string& folder, const MeshImporter& meshImporter, const ImportProgress& progress, std::vector<SourceMesh>& out, std::uint32_t& meshCount) const;

        std::error_code
        importMergedMesh(const aiScene& scene, const ModelImportRequest& request, std::string_view sourcePath, const std::string& folder, const MeshImporter& meshImporter, const MaterialImporter& materialImporter, ImportProgress& progress, ModelImportResult& out) const;

        void assignOutputs(const std::string& folder, MaterialPlan& plan) const;

        std::error_code writeMaterials(const MaterialImporter& materialImporter, const MaterialPlan& plan, Side side, const std::string& folder, const ImportProgress& progress, std::vector<AssetRecord>& records) const;

        std::error_code claimImportFolder(const ModelImportRequest& request, std::string& out) const;

        void removeUnfinishedFolder(const std::string& folder) const;

        std::error_code writeOutputs(const Model& model, const std::vector<SourceMesh>& meshes, const MaterialImporter& materialImporter, const MaterialPlan& materials, Side side, const std::string& folder, const ImportProgress& progress, std::vector<AssetRecord>& records) const;

        std::error_code checkGltfExtensions(std::string_view sourcePath) const;

        static void buildNodes(const aiScene& scene, const std::vector<SourceMesh>& meshes, std::string_view rootName, const MeshImporter& meshImporter, std::vector<ModelNode>& out);

        // Fails only with ProjectError::ImportCancelled.
        static std::error_code readMergedParts(const aiScene& scene, const MeshImporter& meshImporter, ImportProgress& progress, std::vector<MergedPart>& out);

        static void joinParts(const aiScene& scene, const MaterialPlan& materials, std::vector<MergedPart>& parts, Mesh& out);

        static TransformValues bakeLocal(const aiNode& node, const MeshImporter& meshImporter);

        static std::string slotName(const aiScene& scene, unsigned int materialIndex);

        static std::string_view meshName(const aiMesh& mesh);

        template<typename Item>
        static std::string uniqueName(const std::string& name, std::span<const Item> taken, std::string Item::* field);

        static char toLowerAscii(char character);

        static std::string toFileName(std::string_view name);

        static std::string uniqueFileName(std::string_view name, std::vector<std::string>& taken);

        static bool validImportScale(float scale);

        static bool isGltfSource(std::string_view sourcePath);

        static std::uint32_t readLittleEndianU32(std::span<const std::byte> bytes, std::size_t offset);

        static bool gltfJson(std::span<const std::byte> bytes, std::string_view& out);

        static std::size_t skipJsonWhitespace(std::string_view text, std::size_t position);

        static std::size_t readJsonString(std::string_view text, std::size_t position, std::string_view& out);

        static bool arrayListsRefusedExtension(std::string_view text, std::size_t position);

        static bool listsRefusedExtension(std::string_view json);
    };
}
