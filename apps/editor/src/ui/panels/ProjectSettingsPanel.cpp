#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>

#include <edit/EditorCommands.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/ProjectSettingsPanel.hpp>
#include <ui/widgets/AssetPicker.hpp>

#include <imgui.h>

#include <string>

namespace TechEngine {
    // In font sizes, wide enough for a scene's path in a window that opens at the size of its content.
    static constexpr float PICKER_WIDTH = 26.0f;

    ProjectSettingsPanel::ProjectSettingsPanel(EditorCommands& commands) : Panel("Project Settings"), m_commands(&commands) {
        makeClosable();
    }

    void ProjectSettingsPanel::onDraw(const EditorSnapshot& snapshot) {
        const std::string shown = assetLabelOf(snapshot, snapshot.startupScene);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * PICKER_WIDTH);
        if (!ImGui::BeginCombo("Startup scene", shown.c_str())) {
            return;
        }
        ResourceId picked;
        const bool changed = drawAssetChoices(snapshot, SCENE_TYPE_TAG, snapshot.startupScene, picked);
        ImGui::EndCombo();
        if (changed) {
            m_commands->setStartupScene(picked);
        }
    }
}
