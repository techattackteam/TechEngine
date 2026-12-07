#include <ui/panels/RendererPanel.hpp>

#include <imgui.h>

namespace TechEngine {
    RendererPanel::RendererPanel(ViewMode& sceneViewMode) : Panel("Renderer"), m_sceneViewMode(&sceneViewMode) {
    }

    void RendererPanel::onDraw(const EditorSnapshot& snapshot) {
        drawDebugSection();
    }

    void RendererPanel::drawDebugSection() {
        if (!ImGui::CollapsingHeader("Debug", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        int selected = static_cast<int>(*m_sceneViewMode);
        if (ImGui::Combo("Scene view mode", &selected, "Lit\0Unlit\0Wireframe\0Normals\0")) {
            *m_sceneViewMode = static_cast<ViewMode>(selected);
        }
    }
}
