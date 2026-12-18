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
        TaskAction action = TaskAction::None;
        std::uint64_t actionId = 0;
        for (std::size_t i = 0; i < m_list->getCount(); i++) {
            if (i > 0) {
                ImGui::Separator();
            }
            const ListedTask& listed = m_list->get(i);
            const TaskAction rowAction = drawTaskProgress(listed, m_list->getElapsedSeconds(i, ImGui::GetTime()));
            if (rowAction != TaskAction::None) {
                action = rowAction;
                actionId = listed.task.id;
            }
        }
        // After the loop, because a dismiss shifts every later task down one index.
        if (action == TaskAction::Dismiss) {
            m_list->dismiss(actionId);
        } else if (action == TaskAction::Cancel) {
            m_list->cancel(actionId);
        }
    }
}
