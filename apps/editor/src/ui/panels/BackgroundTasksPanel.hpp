#pragma once

#include <ui/panels/Panel.hpp>

namespace TechEngine {
    class TaskList;

    class BackgroundTasksPanel final : public Panel {
    private:
        TaskList* m_list = nullptr;

    public:
        explicit BackgroundTasksPanel(TaskList& list);

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;
    };
}
