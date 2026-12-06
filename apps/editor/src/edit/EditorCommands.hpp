#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/fields/FieldValue.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace TechEngine {
    class App;
    class AssetIndex;
    class Command;
    class ComponentRegistry;
    class EditSession;
    class FileAccess;
    class JobSystem;
    class Project;
    class ResourceCache;
    struct BatchId;
    struct FolderCreateRequest;
    struct MaterialCreateRequest;
    struct ModelImportRequest;
    struct SceneBytes;
    struct SkyImportRequest;
    enum class TransformPart : std::uint8_t;

    class EditorCommands {
    private:
        App* m_app = nullptr;
        // Only handed to commands; reading or writing through it on main races the simulation thread.
        EditSession* m_session = nullptr;
        ComponentRegistry* m_registry = nullptr;
        FileAccess* m_files = nullptr;
        // The cache, the scene handle, the index and the project are only handed to commands, like the session.
        ResourceCache* m_resources = nullptr;
        const ResourceHandle<SceneBytes>* m_sceneHandle = nullptr;
        AssetIndex* m_assets = nullptr;
        const Project* m_project = nullptr;
        // Only handed to commands: a create adds its job's batch to it on the simulation thread, and a delete reads it there.
        JobSystem* m_jobs = nullptr;
        std::vector<BatchId>* m_importBatches = nullptr;

    public:
        EditorCommands(App& app, EditSession& session, ComponentRegistry& registry, FileAccess& files, ResourceCache& resources, const ResourceHandle<SceneBytes>& sceneHandle, AssetIndex& assets, const Project& project, JobSystem& jobs, std::vector<BatchId>& importBatches);

        void create(Entity parent);

        void destroy(std::vector<Entity> entities);

        void reparent(std::vector<Entity> children, Entity parent, std::size_t position);

        void rename(std::vector<Entity> entities, std::string name);

        void select(std::vector<Entity> selection, Entity active, std::uint64_t sequence);

        void setField(std::vector<Entity> entities, ComponentTypeId component, std::uint32_t field, FieldValue value);

        void setAssetField(std::vector<Entity> entities, ComponentTypeId component, std::uint32_t field, ResourceId id);

        void setRotationAxis(std::vector<Entity> entities, Entity active, Quat activeRotation, std::uint32_t axis, float degrees);

        void setWorldAxis(std::vector<Entity> entities, Entity active, Quat activeRotation, TransformPart part, std::uint32_t axis, float value);

        void gizmoEdit(std::vector<Entity> entities, Entity active, const Mat4& world, std::uint64_t gesture);

        void addComponent(std::vector<Entity> entities, ComponentTypeId component);

        void removeComponent(std::vector<Entity> entities, ComponentTypeId component);

        void placeModel(std::string path, Entity parent);

        void refreshAssets();

        void reloadShaders();

        void createModel(ModelImportRequest request);

        void createSky(SkyImportRequest request);

        void createMaterial(MaterialCreateRequest request);

        void createFolder(FolderCreateRequest request);

        void previewDelete(std::vector<std::string> paths, std::uint64_t sequence);

        void deleteAssets(std::vector<std::string> paths);

        void save();

        void saveAndClose();

    private:
        void submit(std::unique_ptr<Command> command);
    };
}
