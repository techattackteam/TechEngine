#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/VirtualPath.hpp>

#include "TechEngine/core/components/Name.hpp"
#include "TechEngine/core/components/Transform.hpp"
#include <assets/index/AssetIndex.hpp>
#include <assets/index/AssetPaths.hpp>
#include <edit/assets/CreateSceneCommand.hpp>
#include <edit/assets/RefreshAssetsCommand.hpp>

#include <span>
#include <system_error>
#include <utility>

namespace TechEngine {
    static constexpr std::string_view SCENE_EXTENSION = ".tescene";

    CreateSceneCommand::CreateSceneCommand(FileAccess& files, AssetIndex& index, ComponentRegistry& registry, SceneCreateRequest request) : m_files(&files), m_index(&index), m_registry(&registry), m_request(std::move(request)) {
    }

    std::string CreateSceneCommand::outputPath(const std::string_view folder, const std::string_view name, const std::uint32_t suffix) {
        return AssetPaths::join(folder, AssetPaths::withSuffix(name, suffix)) + std::string(SCENE_EXTENSION);
    }

    void CreateSceneCommand::writeNewScene(ComponentRegistry& registry, const ResourceId id, std::vector<std::byte>& out) {
        Scene scene(registry);
        Camera mainCamera;
        mainCamera.main = true;
        Entity cameraEntity = scene.createEntity();
        scene.addComponent<Camera>(cameraEntity, mainCamera);
        scene.getComponent<Camera>(cameraEntity).main = true;
        TransformValues values;
        values.position = Vec3(0.0f, 0.0f, 5.0f);
        scene.getComponent<Transform>(cameraEntity).setWorld(values);
        scene.getComponent<Name>(cameraEntity).value = "Main Camera";

        // Create the Sun
        DirectionalLight sun;
        sun.sun = true;
        Entity sunEntity = scene.createEntity();
        scene.addComponent<DirectionalLight>(sunEntity, sun);
        scene.getComponent<DirectionalLight>(sunEntity).sun = true;
        TransformValues sunValues;
        sunValues.rotation = Transform::fromEulerDegrees(Vec3(-50.0f, 30.0f, 0.0f));
        scene.getComponent<Transform>(sunEntity).setWorld(sunValues);
        scene.getComponent<Name>(sunEntity).value = "Sun";

        // Write the scene to the output bytes
        SceneAsset{id}.write(scene, out);
    }

    void CreateSceneCommand::apply(Scene& scene) {
        if (!AssetPaths::isValidName(m_request.name)) {
            TE_LOGGER_WARN("A scene cannot be named '{0}', so none is created in {1}", m_request.name, m_request.folder);
            return;
        }

        // sideOf needs a path below the side folder, so it is asked about the output, not the folder.
        const std::string firstOutput = outputPath(m_request.folder, m_request.name, 0);
        VirtualPathParts parts;
        const std::error_code splitError = splitVirtualPath(firstOutput, parts);
        Side side = Side::Common;
        const bool sided = !splitError && AssetPaths::sideOf(parts.relative, side);
        if (sided && side == Side::Server) {
            TE_LOGGER_WARN("A scene cannot be created on the server side, so none is created in {0}", m_request.folder);
            return;
        }

        std::vector<std::byte> sceneBytes;
        writeNewScene(*m_registry, m_index->generateId(), sceneBytes);

        const auto candidate = [this](const std::uint32_t suffix) {
            return outputPath(m_request.folder, m_request.name, suffix);
        };
        const auto create = [this, &sceneBytes](const std::string& path) {
            return m_files->createFile(path, std::span<const std::byte>(sceneBytes));
        };

        std::string path;
        const std::error_code createError = AssetPaths::claimFirstFree(candidate, create, path);

        if (createError) {
            TE_LOGGER_ERROR("Failed to create the scene {0} in {1}: {2}", m_request.name, m_request.folder, createError.message());
            return;
        }

        RefreshAssetsCommand(*m_files, *m_index).apply(scene);
    }
}
