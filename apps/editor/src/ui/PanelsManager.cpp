#include <edit/EditorCommands.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/PanelsManager.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <utility>

namespace TechEngine {
    static constexpr const char* DOCK_SPACE_NAME = "EditorDockSpace";
    static constexpr float HIERARCHY_WIDTH_RATIO = 0.2f;
    // Split from what the hierarchy leaves, so 0.25 of the remaining 80% is a fifth of the window.
    static constexpr float INSPECTOR_WIDTH_RATIO = 0.25f;
    static constexpr float CONSOLE_HEIGHT_RATIO = 0.3f;
    static constexpr ImGuiKeyChord SAVE_CHORD = ImGuiMod_Ctrl | ImGuiKey_S;

    PanelsManager::PanelsManager(EditorCommands& commands, ConsoleHistory& consoleHistory, TaskList& taskList, std::function<void()> exportProject, std::function<void()> runProject, std::function<void(ResourceId scene, std::string path)> openScene)
        : m_commands(&commands), m_exportProject(std::move(exportProject)), m_runProject(std::move(runProject)), m_hierarchy(commands), m_inspector(commands, m_transformSpace, m_gestureCounter),
          m_sceneView(commands, m_sceneCamera, m_transformSpace, m_sceneViewOptions, m_gestureCounter), m_console(consoleHistory), m_assetBrowser(commands, m_hierarchy, std::move(openScene)), m_renderer(m_sceneViewOptions, m_renderTiming), m_backgroundTasks(taskList),
          m_timeline(commands, m_sceneCamera, m_hierarchy), m_projectSettings(commands), m_taskToasts(taskList) {
        m_shortcuts.add(SAVE_CHORD, ShortcutScope::Global, [this](const EditorSnapshot&) {
            m_commands->save();
        });
    }

    void PanelsManager::registerSettings() {
        m_assetBrowser.registerSettings();
    }

    void PanelsManager::resetForScene() {
        m_hierarchy.resetForScene();
        m_inspector.resetForScene();
        m_sceneView.resetForScene();
        m_timeline.resetForScene();
    }

    FlyCamera& PanelsManager::getSceneCamera() {
        return m_sceneCamera;
    }

    void PanelsManager::draw(const EditorSnapshot& snapshot, const RenderTiming& renderTiming, const bool canRun, std::vector<ViewRequest>& views) {
        m_renderTiming = renderTiming;
        // The menu bar takes its height from the viewport's work area, which the dockspace then fills.
        drawMainMenuBar(canRun);
        m_shortcuts.run(snapshot);
        // A dockspace hosts only the windows submitted after it in the same frame.
        drawDockSpace();
        m_hierarchy.draw(snapshot);
        m_inspector.draw(snapshot);
        m_sceneViewDrawn = m_sceneView.draw(snapshot);
        const bool gameViewVisible = m_gameView.draw(snapshot);
        m_console.draw(snapshot);
        m_assetBrowser.draw(snapshot);
        m_rendererDrawn = m_renderer.draw(snapshot);
        m_backgroundTasks.draw(snapshot);
        m_timelineDrawn = m_timeline.draw(snapshot);
        m_projectSettings.draw(snapshot);
        const bool openTaskWindow = m_taskToasts.draw();
        if (openTaskWindow) {
            m_backgroundTasks.open();
        }
        views.clear();
        views.push_back(m_sceneView.describe(snapshot, m_sceneViewDrawn));
        views.push_back(m_gameView.describe(snapshot, gameViewVisible));
    }

    bool PanelsManager::wantsCursorLocked() const {
        return m_sceneViewDrawn && m_sceneView.wantsCursorLocked();
    }

    bool PanelsManager::isSceneCameraMoving() const {
        return m_sceneViewDrawn && m_sceneView.isCameraMoving();
    }

    bool PanelsManager::isCameraPathPlaying() const {
        return m_timelineDrawn && m_timeline.isPlaying();
    }

    bool PanelsManager::getRenderStatsRefresh(double& seconds) const {
        return m_rendererDrawn && m_renderer.getStatsRefresh(seconds);
    }

    void PanelsManager::drawMainMenuBar(const bool canRun) {
        if (!ImGui::BeginMainMenuBar()) {
            return;
        }
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Save", ImGui::GetKeyChordName(SAVE_CHORD))) {
                m_commands->save();
            }
            if (ImGui::MenuItem("Export")) {
                m_exportProject();
            }
            if (ImGui::MenuItem("Run", nullptr, false, canRun)) {
                m_runProject();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Project Settings...")) {
                m_projectSettings.open();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Tools")) {
            if (ImGui::MenuItem("Reload shaders")) {
                m_commands->reloadShaders();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            if (ImGui::MenuItem(m_backgroundTasks.getName().c_str())) {
                m_backgroundTasks.open();
            }
            if (ImGui::MenuItem(m_timeline.getName().c_str())) {
                m_timeline.open();
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

    void PanelsManager::drawDockSpace() {
        const ImGuiID dockSpaceId = ImGui::GetID(DOCK_SPACE_NAME);
        const ImGuiDockNode* existing = ImGui::DockBuilderGetNode(dockSpaceId);
        if (existing == nullptr) {
            buildDefaultLayout(dockSpaceId);
        }
        ImGui::DockSpaceOverViewport(dockSpaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
    }

    void PanelsManager::buildDefaultLayout(const ImGuiID dockSpaceId) {
        ImGui::DockBuilderAddNode(dockSpaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockSpaceId, ImGui::GetMainViewport()->WorkSize);

        ImGuiID centre = dockSpaceId;
        const ImGuiID left = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, HIERARCHY_WIDTH_RATIO, nullptr, &centre);
        const ImGuiID right = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, INSPECTOR_WIDTH_RATIO, nullptr, &centre);
        const ImGuiID bottom = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, CONSOLE_HEIGHT_RATIO, nullptr, &centre);
        ImGui::DockBuilderDockWindow(m_hierarchy.getName().c_str(), left);
        ImGui::DockBuilderDockWindow(m_inspector.getName().c_str(), right);
        ImGui::DockBuilderDockWindow(m_renderer.getName().c_str(), right);
        ImGui::DockBuilderDockWindow(m_console.getName().c_str(), bottom);
        ImGui::DockBuilderDockWindow(m_assetBrowser.getName().c_str(), bottom);
        ImGui::DockBuilderDockWindow(m_timeline.getName().c_str(), bottom);
        ImGui::DockBuilderDockWindow(m_sceneView.getName().c_str(), centre);
        ImGui::DockBuilderDockWindow(m_gameView.getName().c_str(), centre);
        ImGui::DockBuilderFinish(dockSpaceId);
    }
}
