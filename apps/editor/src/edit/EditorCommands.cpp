#include <TechEngine/app/App.hpp>
#include <TechEngine/app/Command.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>

#include <assets/import/ModelImporter.hpp>
#include <assets/import/TextureImporter.hpp>
#include <edit/EditorCommands.hpp>
#include <edit/assets/AssetEditCommands.hpp>
#include <edit/assets/CreateFolderCommand.hpp>
#include <edit/assets/CreateMaterialCommand.hpp>
#include <edit/assets/CreateSceneCommand.hpp>
#include <edit/assets/DeleteAssetsCommand.hpp>
#include <edit/assets/ImportModelCommand.hpp>
#include <edit/assets/ImportSkyCommand.hpp>
#include <edit/assets/PreviewDeleteCommand.hpp>
#include <edit/assets/RefreshAssetsCommand.hpp>
#include <edit/assets/ReloadShadersCommand.hpp>
#include <edit/project/OpenSceneCommand.hpp>
#include <edit/project/SaveSceneCommand.hpp>
#include <edit/project/SetStartupSceneCommand.hpp>
#include <edit/scene/CameraPathCommands.hpp>
#include <edit/scene/GizmoEditCommand.hpp>
#include <edit/scene/HierarchyCommands.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/scene/PlaceModelCommand.hpp>

#include <system_error>
#include <utility>

namespace TechEngine {
    EditorCommands::EditorCommands(App& app, EditSession& session, ComponentRegistry& registry, FileAccess& files, ResourceCache& resources, ResourceHandle<SceneBytes>& sceneHandle, AssetIndex& assets, Project& project, BackgroundTasks& tasks, AssetEditor& assetEditor)
        : m_app(&app), m_session(&session), m_registry(&registry), m_files(&files), m_resources(&resources), m_sceneHandle(&sceneHandle), m_assets(&assets), m_project(&project), m_tasks(&tasks), m_assetEditor(&assetEditor) {
    }

    std::error_code EditorCommands::create(const Entity parent) {
        return submit(std::make_unique<CreateEntityCommand>(*m_session, parent));
    }

    std::error_code EditorCommands::destroy(std::vector<Entity> entities) {
        return submit(std::make_unique<DestroyEntityCommand>(*m_session, *m_registry, std::move(entities)));
    }

    std::error_code EditorCommands::reparent(std::vector<Entity> children, const Entity parent, const std::size_t position) {
        return submit(std::make_unique<ReparentEntityCommand>(*m_session, *m_registry, std::move(children), parent, position));
    }

    std::error_code EditorCommands::rename(std::vector<Entity> entities, std::string name) {
        return submit(std::make_unique<RenameEntityCommand>(*m_session, *m_registry, std::move(entities), std::move(name)));
    }

    std::error_code EditorCommands::select(std::vector<Entity> selection, const Entity active, const std::uint64_t sequence) {
        return submit(std::make_unique<SelectEntityCommand>(*m_session, std::move(selection), active, sequence));
    }

    std::error_code EditorCommands::selectAssets(std::vector<ResourceId> assets, const std::uint64_t sequence) {
        return submit(std::make_unique<SelectAssetsCommand>(*m_session, std::move(assets), sequence));
    }

    std::error_code EditorCommands::setField(std::vector<Entity> entities, const ComponentTypeId component, const std::uint32_t field, FieldValue value, const std::uint64_t gesture) {
        return submit(std::make_unique<SetFieldCommand>(*m_session, *m_registry, std::move(entities), component, field, std::move(value), gesture));
    }

    std::error_code EditorCommands::setAssetField(std::vector<Entity> entities, const ComponentTypeId component, const std::uint32_t field, const ResourceId id) {
        return submit(std::make_unique<SetAssetFieldCommand>(*m_session, *m_registry, *m_resources, *m_sceneHandle, *m_assets, std::move(entities), component, field, id));
    }

    std::error_code EditorCommands::editAssetField(const ResourceId asset, const std::uint32_t field, FieldValue value, const std::uint64_t gesture) {
        return submit(std::make_unique<EditAssetFieldCommand>(*m_session, *m_assetEditor, asset, field, std::move(value), gesture));
    }

    std::error_code EditorCommands::setRotationAxis(std::vector<Entity> entities, const Entity active, const Quat activeRotation, const std::uint32_t axis, const float degrees, const std::uint64_t gesture) {
        return submit(std::make_unique<SetRotationAxisCommand>(*m_session, *m_registry, std::move(entities), active, activeRotation, axis, degrees, gesture));
    }

    std::error_code EditorCommands::setWorldAxis(std::vector<Entity> entities, const Entity active, const Quat activeRotation, const TransformPart part, const std::uint32_t axis, const float value, const std::uint64_t gesture) {
        return submit(std::make_unique<SetWorldAxisCommand>(*m_session, std::move(entities), active, activeRotation, part, axis, value, gesture));
    }

    std::error_code EditorCommands::gizmoEdit(std::vector<Entity> entities, const Entity active, const Mat4& world, const std::uint64_t gesture) {
        return submit(std::make_unique<GizmoEditCommand>(*m_session, std::move(entities), active, world, gesture));
    }

    std::error_code EditorCommands::addComponent(std::vector<Entity> entities, const ComponentTypeId component) {
        return submit(std::make_unique<AddComponentCommand>(*m_session, *m_registry, std::move(entities), component));
    }

    std::error_code EditorCommands::removeComponent(std::vector<Entity> entities, const ComponentTypeId component) {
        return submit(std::make_unique<RemoveComponentCommand>(*m_session, *m_registry, std::move(entities), component));
    }

    std::error_code EditorCommands::placeModel(std::string path, const Entity parent) {
        return submit(std::make_unique<PlaceModelCommand>(*m_session, *m_files, *m_resources, *m_sceneHandle, *m_assets, std::move(path), parent));
    }

    std::error_code EditorCommands::refreshAssets() {
        return submit(std::make_unique<RefreshAssetsCommand>(*m_files, *m_assets));
    }

    std::error_code EditorCommands::reloadShaders() {
        return submit(std::make_unique<ReloadShadersCommand>(*m_session, *m_files, *m_assets, *m_resources));
    }

    std::error_code EditorCommands::createModel(ModelImportRequest request) {
        return submit(std::make_unique<ImportModelCommand>(*m_app, *m_files, *m_assets, *m_tasks, std::move(request)));
    }

    std::error_code EditorCommands::createSky(SkyImportRequest request) {
        return submit(std::make_unique<ImportSkyCommand>(*m_app, *m_files, *m_assets, *m_tasks, std::move(request)));
    }

    std::error_code EditorCommands::createMaterial(MaterialCreateRequest request) {
        return submit(std::make_unique<CreateMaterialCommand>(*m_files, *m_assets, std::move(request)));
    }

    std::error_code EditorCommands::createFolder(FolderCreateRequest request) {
        return submit(std::make_unique<CreateFolderCommand>(*m_files, *m_assets, std::move(request)));
    }

    std::error_code EditorCommands::createScene(SceneCreateRequest request) {
        return submit(std::make_unique<CreateSceneCommand>(*m_files, *m_assets, *m_registry, std::move(request)));
    }

    std::error_code EditorCommands::setCameraPathPreview(const CameraPathPreview preview) {
        return submit(std::make_unique<SetCameraPathPreviewCommand>(*m_session, preview));
    }

    std::error_code EditorCommands::addCameraPathKey(const Entity path, const float time, const CameraPathSample& pose) {
        return submit(std::make_unique<AddCameraPathKeyCommand>(*m_session, path, time, pose));
    }

    std::error_code EditorCommands::updateCameraPathKey(const Entity key, const CameraPathSample& pose) {
        return submit(std::make_unique<UpdateCameraPathKeyCommand>(*m_session, key, pose));
    }

    std::error_code EditorCommands::setCameraPathRamps(const Entity key, const float speedUp, const float slowDown) {
        return submit(std::make_unique<SetCameraPathRampsCommand>(*m_session, key, speedUp, slowDown));
    }

    std::error_code EditorCommands::distributeCameraPathTimes(const Entity path, const CameraPathTiming timing, const float value) {
        return submit(std::make_unique<DistributeCameraPathTimesCommand>(*m_session, path, timing, value));
    }

    std::error_code EditorCommands::previewDelete(std::vector<std::string> paths, const std::uint64_t sequence) {
        return submit(std::make_unique<PreviewDeleteCommand>(*m_session, *m_registry, *m_files, *m_resources, *m_assets, *m_project, *m_tasks, std::move(paths), sequence));
    }

    std::error_code EditorCommands::deleteAssets(std::vector<std::string> paths) {
        return submit(std::make_unique<DeleteAssetsCommand>(*m_session, *m_files, *m_assets, *m_project, *m_tasks, std::move(paths)));
    }

    std::error_code EditorCommands::save() {
        return submit(std::make_unique<SaveSceneCommand>(*m_session, *m_files, *m_assetEditor, *m_app, AfterSave::KeepOpen));
    }

    std::error_code EditorCommands::saveAndClose() {
        return submit(std::make_unique<SaveSceneCommand>(*m_session, *m_files, *m_assetEditor, *m_app, AfterSave::Close));
    }

    std::error_code EditorCommands::openScene(const ResourceId id) {
        return submit(std::make_unique<OpenSceneCommand>(*m_session, *m_resources, *m_sceneHandle, *m_assets, id));
    }

    std::error_code EditorCommands::saveAndOpen(const ResourceId id) {
        std::unique_ptr<OpenSceneCommand> open = std::make_unique<OpenSceneCommand>(*m_session, *m_resources, *m_sceneHandle, *m_assets, id);
        return submit(std::make_unique<SaveSceneCommand>(*m_session, *m_files, *m_assetEditor, *m_app, std::move(open)));
    }

    std::error_code EditorCommands::setStartupScene(const ResourceId id) {
        return submit(std::make_unique<SetStartupSceneCommand>(*m_project, *m_files, *m_assets, id));
    }

    std::error_code EditorCommands::submit(std::unique_ptr<Command> command) {
        const std::error_code submitError = m_app->submitCommand(std::move(command));
        if (submitError) {
            TE_LOGGER_WARN("The simulation refused an edit: {0}", submitError.message());
        }
        return submitError;
    }
}
