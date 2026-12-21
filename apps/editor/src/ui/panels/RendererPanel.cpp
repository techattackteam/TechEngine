#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/RendererPanel.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace TechEngine {
    static constexpr double STATS_REFRESH_SECONDS = 0.25;

    // Indexed by Tonemap's value.
    static constexpr std::array<const char*, TONEMAP_COUNT> TONEMAP_NAMES{"PBR Neutral", "Reinhard", "ACES fitted", "None"};

    RendererPanel::RendererPanel(SceneViewOptions& sceneViewOptions, const RenderTiming& renderTiming) : Panel("Renderer"), m_sceneViewOptions(&sceneViewOptions), m_renderTiming(&renderTiming) {
    }

    bool RendererPanel::getStatsRefresh(double& seconds) const {
        if (!m_showingStats) {
            return false;
        }
        seconds = std::max(m_nextRefreshTime - ImGui::GetTime(), 0.0);
        return true;
    }

    const RenderTiming& RendererPanel::getShownTiming() const {
        return m_shownTiming;
    }

    void RendererPanel::onDraw(const EditorSnapshot& snapshot) {
        drawSettingsSection(snapshot);
        drawDebugSection(snapshot);
    }

    void RendererPanel::drawSettingsSection(const EditorSnapshot& snapshot) {
        if (!ImGui::CollapsingHeader("Settings", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        if (snapshot.hasRendererSettings) {
            ImGui::Text("Tonemap: %s", TONEMAP_NAMES[static_cast<std::size_t>(snapshot.rendererTonemap)]);
        } else {
            ImGui::TextDisabled("No renderer settings are loaded");
        }
    }

    void RendererPanel::drawDebugSection(const EditorSnapshot& snapshot) {
        m_showingStats = false;
        if (!ImGui::CollapsingHeader("Debug", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        int selected = static_cast<int>(m_sceneViewOptions->viewMode);
        if (ImGui::Combo("Scene view mode", &selected, "Lit\0Unlit\0Wireframe\0Normals\0Roughness\0Metallic\0Occlusion\0")) {
            m_sceneViewOptions->viewMode = static_cast<ViewMode>(selected);
        }
        // With no settings loaded, render falls back to PBR Neutral, the Tonemap default.
        const Tonemap projectTonemap = snapshot.hasRendererSettings ? snapshot.rendererTonemap : Tonemap{};
        const Tonemap shownTonemap = m_sceneViewOptions->overridesTonemap ? m_sceneViewOptions->tonemap : projectTonemap;
        if (ImGui::BeginCombo("Scene view tonemap (preview)", TONEMAP_NAMES[static_cast<std::size_t>(shownTonemap)])) {
            for (std::size_t i = 0; i < TONEMAP_NAMES.size(); i++) {
                const Tonemap tonemap = static_cast<Tonemap>(i);
                if (ImGui::Selectable(TONEMAP_NAMES[i], tonemap == shownTonemap)) {
                    m_sceneViewOptions->overridesTonemap = tonemap != projectTonemap;
                    m_sceneViewOptions->tonemap = tonemap;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::Text("Scene view exposure: EV100 %.1f (%s)", snapshot.getSceneViewExposure(), snapshot.hasMainCamera ? "main camera" : "no main camera, default");
        drawStats();
    }

    void RendererPanel::drawStats() {
        m_showingStats = true;
        const double now = ImGui::GetTime();
        if (now >= m_nextRefreshTime) {
            m_shownTiming = *m_renderTiming;
            m_nextRefreshTime = now + STATS_REFRESH_SECONDS;
        }
        const RenderStats& stats = m_shownTiming.stats;
        ImGui::SeparatorText("Stats");
        ImGui::Text("%.0f FPS, %.2f ms a frame", m_shownTiming.framesPerSecond, m_shownTiming.frameInterval * 1000.0);
        ImGui::Text("Views drawn: %u", stats.views);
        ImGui::Text("Draw commands per view: %u", stats.drawCommands);
        ImGui::Text("Instances per view: %u", stats.instances);
        ImGui::Text("Triangles per view: %llu", static_cast<unsigned long long>(stats.triangles));
        ImGui::Text("Lights: %u", stats.lights);
    }
}
