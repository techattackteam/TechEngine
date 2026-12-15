#include <edit/tasks/TaskList.hpp>
#include <ui/panels/BackgroundTasksPanel.hpp>
#include <ui/widgets/TaskProgress.hpp>

#include <imgui.h>

#include <cstddef>
#include <cstdint>

namespace TechEngine {
    BackgroundTasksPanel::BackgroundTasksPanel(TaskList& list) : Panel("Background Tasks"), m_list(&list) {
        makeClosable();
    }

    void BackgroundTasksPanel::onDraw(const EditorSnapshot&) {
        if (m_list->getCount() == 0) {
            ImGui::TextDisabled("No background tasks");
            return;
        }
        bool dismissed = false;
        std::uint64_t dismissedId = 0;
        for (std::size_t i = 0; i < m_list->getCount(); i++) {
            if (i > 0) {
                ImGui::Separator();
            }
            const ListedTask& listed = m_list->get(i);
            const bool rowDismissed = drawTaskProgress(listed, m_list->getElapsedSeconds(i, ImGui::GetTime()));
            if (rowDismissed) {
                dismissed = true;
                dismissedId = listed.task.id;
            }
        }
        // After the loop, because a dismiss shifts every later task down one index.
        if (dismissed) {
            m_list->dismiss(dismissedId);
        }
    }
}
