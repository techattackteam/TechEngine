#pragma once

#include <TechEngine/core/TimingMetrics.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

#include <edit/camera/FlyCamera.hpp>
#include <ui/SceneViewOptions.hpp>
#include <ui/ShortcutList.hpp>
#include <ui/TaskToasts.hpp>
#include <ui/TransformSpace.hpp>
#include <ui/panels/AssetBrowserPanel.hpp>
#include <ui/panels/BackgroundTasksPanel.hpp>
#include <ui/panels/ConsolePanel.hpp>
#include <ui/panels/GameViewPanel.hpp>
#include <ui/panels/HierarchyPanel.hpp>
#include <ui/panels/InspectorPanel.hpp>
#include <ui/panels/ProjectSettingsPanel.hpp>
#include <ui/panels/RendererPanel.hpp>
#include <ui/panels/SceneViewPanel.hpp>
#include <ui/panels/TimelinePanel.hpp>

#include <imgui.h>

#include <functional>
#include <string>
#include <vector>

namespace TechEngine {
    class ConsoleHistory;
    class EditorCommands;
    struct EditorSnapshot;
    class TaskList;

    class PanelsManager {
    private:
        EditorCommands* m_commands = nullptr;
        std::function<void()> m_exportProject;
        std::function<void()> m_runProject;
        ShortcutList m_shortcuts;
        TransformSpace m_transformSpace = TransformSpace::Local;
        // The number of the last drag that edits, of any panel.
        std::uint64_t m_gestureCounter = 0;
        SceneViewOptions m_sceneViewOptions;
        FlyCamera m_sceneCamera;
        RenderTiming m_renderTiming;
        HierarchyPanel m_hierarchy;
        InspectorPanel m_inspector;
        SceneViewPanel m_sceneView;
        GameViewPanel m_gameView;
        ConsolePanel m_console;
        AssetBrowserPanel m_assetBrowser;
        RendererPanel m_renderer;
        BackgroundTasksPanel m_backgroundTasks;
        TimelinePanel m_timeline;
        ProjectSettingsPanel m_projectSettings;
        TaskToasts m_taskToasts;
        bool m_sceneViewDrawn = false;
        bool m_rendererDrawn = false;
        bool m_timelineDrawn = false;

    public:
        PanelsManager(EditorCommands& commands, ConsoleHistory& consoleHistory, TaskList& taskList, std::function<void()> exportProject, std::function<void()> runProject, std::function<void(ResourceId scene, std::string path)> openScene);

        // Call right after the ImGui context is created, before the layout loads.
        void registerSettings();

        // Drops what the panels hold about the scene the editor leaves. The scene view's camera stays where it is.
        void resetForScene();

        FlyCamera& getSceneCamera();

        // Fills `views` with one request per view panel, hidden or not.
        void draw(const EditorSnapshot& snapshot, const RenderTiming& renderTiming, bool canRun, std::vector<ViewRequest>& views);

        // Both are false while the scene view is hidden, so a hidden panel never keeps the cursor locked.
        bool wantsCursorLocked() const;

        bool isSceneCameraMoving() const;

        // False while the Timeline is hidden, since a hidden panel does not advance its playhead.
        bool isCameraPathPlaying() const;

        // False while the Renderer panel does not show its stats.
        bool getRenderStatsRefresh(double& seconds) const;

    private:
        void drawMainMenuBar(bool canRun);

        void drawDockSpace();

        void buildDefaultLayout(ImGuiID dockSpaceId);
    };
}
