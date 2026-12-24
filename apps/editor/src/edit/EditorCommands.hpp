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
#include <system_error>
#include <vector>

namespace TechEngine {
    class App;
    class AssetEditor;
    class AssetIndex;
    class BackgroundTasks;
    class Command;
    class ComponentRegistry;
    class EditSession;
    class FileAccess;
    class Project;
    class ResourceCache;
    struct CameraPathPreview;
    struct CameraPathSample;
    struct FolderCreateRequest;
    struct MaterialCreateRequest;
    struct ModelImportRequest;
    struct SceneBytes;
    struct SceneCreateRequest;
    struct SkyImportRequest;
    enum class CameraPathTiming : std::uint8_t;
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
        ResourceHandle<SceneBytes>* m_sceneHandle = nullptr;
        AssetIndex* m_assets = nullptr;
        Project* m_project = nullptr;
        // Only handed to commands: a create starts its task on it on the simulation thread, and a delete asks it there.
        BackgroundTasks* m_tasks = nullptr;
        // Only handed to commands, like the session.
        AssetEditor* m_assetEditor = nullptr;

    public:
        EditorCommands(App& app, EditSession& session, ComponentRegistry& registry, FileAccess& files, ResourceCache& resources, ResourceHandle<SceneBytes>& sceneHandle, AssetIndex& assets, Project& project, BackgroundTasks& tasks, AssetEditor& assetEditor);

        std::error_code create(Entity parent);

        std::error_code destroy(std::vector<Entity> entities);

        std::error_code reparent(std::vector<Entity> children, Entity parent, std::size_t position);

        std::error_code rename(std::vector<Entity> entities, std::string name);

        std::error_code select(std::vector<Entity> selection, Entity active, std::uint64_t sequence);

        std::error_code selectAssets(std::vector<ResourceId> assets, std::uint64_t sequence);

        // Here and below, the frames of one drag share a gesture, and 0 is an edit of its own.
        std::error_code setField(std::vector<Entity> entities, ComponentTypeId component, std::uint32_t field, FieldValue value, std::uint64_t gesture = 0);

        std::error_code setAssetField(std::vector<Entity> entities, ComponentTypeId component, std::uint32_t field, ResourceId id);

        std::error_code editAssetField(ResourceId asset, std::uint32_t field, FieldValue value, std::uint64_t gesture = 0);

        std::error_code setRotationAxis(std::vector<Entity> entities, Entity active, Quat activeRotation, std::uint32_t axis, float degrees, std::uint64_t gesture = 0);

        std::error_code setWorldAxis(std::vector<Entity> entities, Entity active, Quat activeRotation, TransformPart part, std::uint32_t axis, float value, std::uint64_t gesture = 0);

        std::error_code gizmoEdit(std::vector<Entity> entities, Entity active, const Mat4& world, std::uint64_t gesture);

        std::error_code addComponent(std::vector<Entity> entities, ComponentTypeId component);

        std::error_code removeComponent(std::vector<Entity> entities, ComponentTypeId component);

        std::error_code placeModel(std::string path, Entity parent);

        std::error_code refreshAssets();

        std::error_code reloadShaders();

        std::error_code createModel(ModelImportRequest request);

        std::error_code createSky(SkyImportRequest request);

        std::error_code createMaterial(MaterialCreateRequest request);

        std::error_code createFolder(FolderCreateRequest request);

        std::error_code createScene(SceneCreateRequest request);

        std::error_code setCameraPathPreview(CameraPathPreview preview);

        std::error_code addCameraPathKey(Entity path, float time, const CameraPathSample& pose);

        std::error_code updateCameraPathKey(Entity key, const CameraPathSample& pose);

        std::error_code setCameraPathRamps(Entity key, float speedUp, float slowDown);

        std::error_code distributeCameraPathTimes(Entity path, CameraPathTiming timing, float value);

        std::error_code previewDelete(std::vector<std::string> paths, std::uint64_t sequence);

        std::error_code deleteAssets(std::vector<std::string> paths);

        std::error_code save();

        std::error_code saveAndClose();

        std::error_code openScene(ResourceId id);

        std::error_code saveAndOpen(ResourceId id);

        std::error_code setStartupScene(ResourceId id);

    private:
        std::error_code submit(std::unique_ptr<Command> command);
    };
}
