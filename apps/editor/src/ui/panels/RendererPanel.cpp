#include <TechEngine/core/TimingMetrics.hpp>

#include <ui/panels/RendererPanel.hpp>

#include <imgui.h>

namespace TechEngine {
    RendererPanel::RendererPanel(ViewMode& sceneViewMode, const RenderTiming& renderTiming) : Panel("Renderer"), m_sceneViewMode(&sceneViewMode), m_renderTiming(&renderTiming) {
    }

    bool RendererPanel::isShowingStats() const {
        return m_showingStats;
    }

    void RendererPanel::onDraw(const EditorSnapshot& snapshot) {
        drawDebugSection();
    }

    void RendererPanel::drawDebugSection() {
        m_showingStats = false;
        if (!ImGui::CollapsingHeader("Debug", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        int selected = static_cast<int>(*m_sceneViewMode);
        if (ImGui::Combo("Scene view mode", &selected, "Lit\0Unlit\0Wireframe\0Normals\0")) {
            *m_sceneViewMode = static_cast<ViewMode>(selected);
        }
        drawStats();
    }

    void RendererPanel::drawStats() {
        m_showingStats = true;
        const RenderStats& stats = m_renderTiming->stats;
        ImGui::SeparatorText("Stats");
        ImGui::Text("%.0f FPS, %.2f ms a frame", m_renderTiming->framesPerSecond, m_renderTiming->frameInterval * 1000.0);
        ImGui::Text("Views drawn: %u", stats.views);
        ImGui::Text("Draw commands per view: %u", stats.drawCommands);
        ImGui::Text("Instances per view: %u", stats.instances);
        ImGui::Text("Triangles per view: %llu", static_cast<unsigned long long>(stats.triangles));
        ImGui::Text("Lights: %u", stats.lights);
    }
}
