#include <edit/tasks/TaskList.hpp>
#include <ui/TaskToasts.hpp>
#include <ui/widgets/TaskProgress.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cfloat>
#include <cstdint>
#include <format>
#include <string>

namespace TechEngine {
    static constexpr float TOAST_WIDTH = 320.0f;
    static constexpr float TOAST_MARGIN = 12.0f;
    static constexpr float TOAST_SPACING = 6.0f;
    static constexpr ImVec4 TOAST_BACKGROUND = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    static constexpr ImGuiWindowFlags TOAST_FLAGS = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize;
    // One window per slot, not per task: ImGui never forgets a window, so a name per task would leave one behind for every
    // create in the session.
    static constexpr std::array<const char*, TaskList::TOAST_CAPACITY> TOAST_NAMES = {"##TaskToast0", "##TaskToast1", "##TaskToast2"};
    static constexpr const char* MORE_LINE_NAME = "##TaskToastMore";

    TaskToasts::TaskToasts(TaskList& list) : m_list(&list) {
    }

    bool TaskToasts::draw() {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImVec2 corner = ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - TOAST_MARGIN, viewport->WorkPos.y + viewport->WorkSize.y - TOAST_MARGIN);

        bool openWindow = false;
        const std::size_t more = m_list->getMoreCount();
        if (more > 0) {
            corner.y -= drawMoreLine(corner, more, openWindow) + TOAST_SPACING;
        }

        bool dismissed = false;
        std::uint64_t dismissedId = 0;
        for (std::size_t slot = 0; slot < m_list->getToastCount(); slot++) {
            bool slotDismissed = false;
            corner.y -= drawToast(slot, corner, slotDismissed) + TOAST_SPACING;
            if (slotDismissed) {
                dismissed = true;
                dismissedId = m_list->get(slot).task.id;
            }
        }
        // After the loop, because a dismiss shifts every later task down one index.
        if (dismissed) {
            m_list->dismiss(dismissedId);
        }
        return openWindow;
    }

    float TaskToasts::drawMoreLine(const ImVec2 corner, const std::size_t more, bool& clicked) {
        ImGui::SetNextWindowPos(corner, ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(TOAST_WIDTH, 0.0f), ImVec2(TOAST_WIDTH, FLT_MAX));
        float height = 0.0f;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, TOAST_BACKGROUND);
        const bool visible = ImGui::Begin(MORE_LINE_NAME, nullptr, TOAST_FLAGS);
        ImGui::PopStyleColor();
        if (visible) {
            keepInFront();
            const std::string label = std::format("+{0} more", more);
            clicked = ImGui::Selectable(label.c_str());
            height = ImGui::GetWindowHeight();
        }
        ImGui::End();
        return height;
    }

    float TaskToasts::drawToast(const std::size_t slot, const ImVec2 corner, bool& dismissed) {
        ImGui::SetNextWindowPos(corner, ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(TOAST_WIDTH, 0.0f), ImVec2(TOAST_WIDTH, FLT_MAX));
        float height = 0.0f;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, TOAST_BACKGROUND);
        const bool visible = ImGui::Begin(TOAST_NAMES[slot], nullptr, TOAST_FLAGS);
        ImGui::PopStyleColor();
        if (visible) {
            keepInFront();
            dismissed = drawTaskProgress(m_list->get(slot), m_list->getElapsedSeconds(slot, ImGui::GetTime()));
            height = ImGui::GetWindowHeight();
        }
        ImGui::End();
        return height;
    }

    void TaskToasts::keepInFront() {
        // A panel clicked after the toast appeared would otherwise cover it. A popup goes to the front only on the frame
        // it opens, so while one is open the toast must stay put, or it would hide the popup and take its clicks.
        const bool popupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        if (!popupOpen) {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        }
    }
}
