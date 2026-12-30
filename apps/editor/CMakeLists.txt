# editor: host of app; owns the asset pipeline (import + bake).
# Composition = app + client + core (ADR-006 §1). ADR-017 decided no `tooling` tier is
# created for now, so editor-only code lives in the app itself.
techengine_app(editor
  MAIN    src/main.cpp
  SOURCES src/EditorApp.cpp
          src/assets/import/ImageDecoder.cpp
          src/assets/import/ImportProgress.cpp
          src/assets/import/MaterialImporter.cpp
          src/assets/import/MeshImporter.cpp
          src/assets/import/ModelImporter.cpp
          src/assets/import/ShaderImporter.cpp
          src/assets/import/TextureImporter.cpp
          src/assets/index/AssetIndex.cpp
          src/assets/index/AssetPaths.cpp
          src/assets/index/LooseSource.cpp
          src/edit/EditorCommands.cpp
          src/edit/assets/AssetDragPayload.cpp
          src/edit/assets/AssetEditCommands.cpp
          src/edit/assets/AssetEditor.cpp
          src/edit/assets/AssetReferenceClearer.cpp
          src/edit/assets/CreateFolderCommand.cpp
          src/edit/assets/CreateMaterialCommand.cpp
          src/edit/assets/CreateSceneCommand.cpp
          src/edit/assets/DeleteAssetsCommand.cpp
          src/edit/assets/ImportModelCommand.cpp
          src/edit/assets/ImportSkyCommand.cpp
          src/edit/assets/PreviewDeleteCommand.cpp
          src/edit/assets/RefreshAssetsCommand.cpp
          src/edit/assets/ReloadShadersCommand.cpp
          src/edit/camera/FlyCamera.cpp
          src/edit/console/ConsoleHistory.cpp
          src/edit/console/ConsoleLog.cpp
          src/edit/fields/FieldCollector.cpp
          src/edit/fields/FieldSetter.cpp
          src/edit/fields/FieldValue.cpp
          src/edit/project/ExportCommand.cpp
          src/edit/project/OpenSceneCommand.cpp
          src/edit/project/SaveSceneCommand.cpp
          src/edit/project/SetStartupSceneCommand.cpp
          src/edit/scene/CameraPathCommands.cpp
          src/edit/scene/ComponentCapture.cpp
          src/edit/scene/GizmoEditCommand.cpp
          src/edit/scene/HierarchyCommands.cpp
          src/edit/scene/InspectorCommands.cpp
          src/edit/scene/MaterialSlotRebuild.cpp
          src/edit/scene/PlaceModelCommand.cpp
          src/edit/scene/SceneEdit.cpp
          src/edit/session/EditSession.cpp
          src/edit/session/RememberedScenes.cpp
          src/edit/snapshot/EditorSnapshot.cpp
          src/edit/snapshot/EditorSnapshotSlot.cpp
          src/edit/tasks/BackgroundTasks.cpp
          src/edit/tasks/TaskList.cpp
          src/project/Project.cpp
          src/project/ProjectError.cpp
          src/project/ResourceIdText.cpp
          src/ui/ClosePrompt.cpp
          src/ui/EditorTheme.cpp
          src/ui/ImGuiBridge.cpp
          src/ui/PanelsManager.cpp
          src/ui/ShortcutList.cpp
          src/ui/TaskToasts.cpp
          src/ui/ViewTextureSwap.cpp
          src/ui/creators/AssetCreators.cpp
          src/ui/panels/AssetBrowserPanel.cpp
          src/ui/panels/BackgroundTasksPanel.cpp
          src/ui/panels/ConsolePanel.cpp
          src/ui/panels/GameViewPanel.cpp
          src/ui/panels/HierarchyPanel.cpp
          src/ui/panels/InspectorPanel.cpp
          src/ui/panels/Panel.cpp
          src/ui/panels/ProjectSettingsPanel.cpp
          src/ui/panels/RendererPanel.cpp
          src/ui/panels/SceneViewPanel.cpp
          src/ui/panels/TimelinePanel.cpp
          src/ui/panels/ViewPanel.cpp
          src/ui/widgets/AssetDragDrop.cpp
          src/ui/widgets/AssetPicker.cpp
          src/ui/widgets/DragControls.cpp
          src/ui/widgets/EntityDragDrop.cpp
          src/ui/widgets/PropertyTable.cpp
          src/ui/widgets/TaskProgress.cpp
          src/ui/widgets/TextEditField.cpp
  HEADERS src/EditorApp.hpp
          src/assets/import/ImageDecoder.hpp
          src/assets/import/ImportProgress.hpp
          src/assets/import/MaterialImporter.hpp
          src/assets/import/MeshImporter.hpp
          src/assets/import/ModelImporter.hpp
          src/assets/import/ShaderImporter.hpp
          src/assets/import/TextureImporter.hpp
          src/assets/index/AssetIndex.hpp
          src/assets/index/AssetPaths.hpp
          src/assets/index/LooseSource.hpp
          src/edit/EditorCommands.hpp
          src/edit/assets/AssetDragPayload.hpp
          src/edit/assets/AssetEditCommands.hpp
          src/edit/assets/AssetEditor.hpp
          src/edit/assets/AssetReferenceClearer.hpp
          src/edit/assets/CreateFolderCommand.hpp
          src/edit/assets/CreateMaterialCommand.hpp
          src/edit/assets/CreateSceneCommand.hpp
          src/edit/assets/DeleteAssetsCommand.hpp
          src/edit/assets/DeletePreview.hpp
          src/edit/assets/ImportModelCommand.hpp
          src/edit/assets/ImportSkyCommand.hpp
          src/edit/assets/PreviewDeleteCommand.hpp
          src/edit/assets/RefreshAssetsCommand.hpp
          src/edit/assets/ReloadShadersCommand.hpp
          src/edit/camera/FlyCamera.hpp
          src/edit/console/ConsoleHistory.hpp
          src/edit/console/ConsoleLog.hpp
          src/edit/fields/FieldCollector.hpp
          src/edit/fields/FieldRange.hpp
          src/edit/fields/FieldSetter.hpp
          src/edit/fields/FieldValue.hpp
          src/edit/project/ExportCommand.hpp
          src/edit/project/SaveSceneCommand.hpp
          src/edit/project/SetStartupSceneCommand.hpp
          src/edit/scene/CameraPathCommands.hpp
          src/edit/scene/ComponentCapture.hpp
          src/edit/scene/GizmoEditCommand.hpp
          src/edit/scene/HierarchyCommands.hpp
          src/edit/scene/InspectorCommands.hpp
          src/edit/scene/MaterialSlotRebuild.hpp
          src/edit/scene/PlaceModelCommand.hpp
          src/edit/scene/SceneEdit.hpp
          src/edit/session/EditRecord.hpp
          src/edit/session/EditSession.hpp
          src/edit/session/EditTransaction.hpp
          src/edit/session/RememberedScenes.hpp
          src/edit/snapshot/EditorSnapshot.hpp
          src/edit/snapshot/EditorSnapshotSlot.hpp
          src/edit/tasks/BackgroundTasks.hpp
          src/edit/tasks/TaskList.hpp
          src/project/Project.hpp
          src/project/ProjectError.hpp
          src/project/ResourceIdText.hpp
          src/ui/ClosePrompt.hpp
          src/ui/EditorTheme.hpp
          src/ui/ImGuiBridge.hpp
          src/ui/PanelsManager.hpp
          src/ui/ShortcutList.hpp
          src/ui/SceneViewOptions.hpp
          src/ui/TaskToasts.hpp
          src/ui/TransformSpace.hpp
          src/ui/ViewTextureSwap.hpp
          src/ui/creators/AssetCreator.hpp
          src/ui/creators/AssetCreators.hpp
          src/ui/panels/AssetBrowserPanel.hpp
          src/ui/panels/BackgroundTasksPanel.hpp
          src/ui/panels/ConsolePanel.hpp
          src/ui/panels/GameViewPanel.hpp
          src/ui/panels/HierarchyPanel.hpp
          src/ui/panels/InspectorPanel.hpp
          src/ui/panels/Panel.hpp
          src/ui/panels/ProjectSettingsPanel.hpp
          src/ui/panels/RendererPanel.hpp
          src/ui/panels/SceneViewPanel.hpp
          src/ui/panels/ViewPanel.hpp
          src/ui/widgets/AssetDragDrop.hpp
          src/ui/widgets/AssetPicker.hpp
          src/ui/widgets/DragControls.hpp
          src/ui/widgets/PropertyTable.hpp
          src/ui/widgets/TaskProgress.hpp
          src/ui/widgets/TextEditField.hpp
  DEPS    clientapp app core
  LIBS    TechEngine::imgui TechEngine::imguizmo assimp::assimp TechEngine::mikktspace meshoptimizer TechEngine::stb TechEngine::bcdec TechEngine::bc7enc
  LIBS_PRIVATE TechEngine::tomlplusplus
  TESTS   tests/EditorAppTests.cpp
          tests/assets/import/AssimpTests.cpp
          tests/assets/import/ImageDecoderTests.cpp
          tests/assets/import/ImportProgressTests.cpp
          tests/assets/import/MaterialImportTests.cpp
          tests/assets/import/MergedMeshImportTests.cpp
          tests/assets/import/ModelImporterTests.cpp
          tests/assets/import/ShaderImporterTests.cpp
          tests/assets/import/SkyImportTests.cpp
          tests/assets/import/TextureImporterTests.cpp
          tests/assets/index/AssetIndexTests.cpp
          tests/assets/index/AssetPathsTests.cpp
          tests/assets/index/LooseSourceTests.cpp
          tests/edit/EditorCommandsTests.cpp
          tests/edit/assets/AssetDragPayloadTests.cpp
          tests/edit/assets/AssetEditCommandsTests.cpp
          tests/edit/assets/AssetEditorTests.cpp
          tests/edit/assets/CreateFolderCommandTests.cpp
          tests/edit/assets/CreateMaterialCommandTests.cpp
          tests/edit/assets/CreateSceneCommandTests.cpp
          tests/edit/assets/DeleteAssetsCommandTests.cpp
          tests/edit/assets/ImportModelCommandTests.cpp
          tests/edit/assets/ImportSkyCommandTests.cpp
          tests/edit/assets/PreviewDeleteCommandTests.cpp
          tests/edit/assets/RefreshAssetsCommandTests.cpp
          tests/edit/assets/ReloadShadersCommandTests.cpp
          tests/edit/camera/FlyCameraTests.cpp
          tests/edit/console/ConsoleHistoryTests.cpp
          tests/edit/console/ConsoleLogTests.cpp
          tests/edit/fields/FieldValueTests.cpp
          tests/edit/project/OpenSceneCommandTests.cpp
          tests/edit/project/SaveSceneCommandTests.cpp
          tests/edit/project/SetStartupSceneCommandTests.cpp
          tests/edit/scene/CameraPathCommandsTests.cpp
          tests/edit/scene/GizmoEditCommandTests.cpp
          tests/edit/scene/HierarchyCommandsTests.cpp
          tests/edit/scene/InspectorCommandsTests.cpp
          tests/edit/scene/FlaggedComponentCommandsTests.cpp
          tests/edit/scene/MaterialSlotRebuildTests.cpp
          tests/edit/scene/PlaceModelCommandTests.cpp
          tests/edit/scene/SceneEditTests.cpp
          tests/edit/session/EditSessionTests.cpp
          tests/edit/session/RememberedScenesTests.cpp
          tests/edit/session/SubtreeBoundsTests.cpp
          tests/edit/snapshot/EditorSnapshotSlotTests.cpp
          tests/edit/snapshot/EditorSnapshotTests.cpp
          tests/edit/tasks/BackgroundTasksTests.cpp
          tests/edit/tasks/TaskListTests.cpp
          tests/project/ProjectErrorTests.cpp
          tests/project/ProjectTests.cpp
          tests/ui/AssetBrowserPanelTests.cpp
          tests/ui/HierarchyPanelTests.cpp
          tests/ui/InspectorPanelTests.cpp
          tests/ui/ProjectSettingsPanelTests.cpp
          tests/ui/RendererPanelTests.cpp
          tests/ui/SceneViewPanelTests.cpp
          tests/ui/ShortcutListTests.cpp
          tests/ui/TimelinePanelTests.cpp
          tests/ui/ViewTextureSwapTests.cpp)

# On the object library, so the editor's tests can export the dev project too.
target_compile_definitions(te_editor_objects PUBLIC
  TE_EDITOR_DEFAULT_PROJECT_ROOT="${PROJECT_SOURCE_DIR}/projects/dev")
# The editor reads the engine's own assets in place from the checkout, so an edit to one is what
# the editor sees. Only the exe gets it: its startup writes missing shader assets there, so a test
# must hand EditorApp a scratch engine root instead.
target_compile_definitions(editor PRIVATE
  TE_EDITOR_ENGINE_ROOT="${PROJECT_SOURCE_DIR}/engine"
  TE_EDITOR_RUNTIME_FILE_NAME="$<TARGET_FILE_NAME:runtime>")
# The same folder for the tests, which only read it: the dev project's renderer settings name an
# engine shader, so exporting the dev project needs the engine's assets indexed.
if (TE_BUILD_TESTS)
  target_compile_definitions(TechEngineEditorTests PRIVATE
    TE_EDITOR_TEST_ENGINE_ROOT="${PROJECT_SOURCE_DIR}/engine")
endif ()

# File -> Export copies the runtime from the editor's folder.
add_dependencies(editor runtime)

# Slice 2+: tooling deps (ImGui, ImGuizmo, assimp, stb) link here only.
