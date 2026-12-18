#pragma once

#include <ui/widgets/TaskProgress.hpp>

#include <imgui.h>

#include <cstddef>

namespace TechEngine {
    class TaskList;

    class TaskToasts {
    private:
        TaskList* m_list = nullptr;

    public:
        explicit TaskToasts(TaskList& list);

        // Call after every panel, so the toasts draw over them. True when the "+N more" line was clicked.
        bool draw();

    private:
        // Each returns the height it took, so the next one stacks above it.
        float drawMoreLine(ImVec2 corner, std::size_t more, bool& clicked);

        float drawToast(std::size_t slot, ImVec2 corner, TaskAction& action);

        // The caller must call ImGui::End() whatever this returns.
        bool beginToastWindow(const char* name, ImVec2 corner);

        // Call between the toast's Begin and End.
        void keepInFront();
    };
}
