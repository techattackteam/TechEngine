#include <edit/tasks/TaskList.hpp>
#include <ui/widgets/TaskProgress.hpp>

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <string>

namespace TechEngine {
    static constexpr ImVec4 FAILED_COLOR = ImVec4(0.95f, 0.40f, 0.35f, 1.00f);

    static std::string formatElapsed(const double elapsedSeconds) {
        const long long total = static_cast<long long>(std::floor(elapsedSeconds));
        if (total < 60) {
            return std::format("{0}s", total);
        }
        if (total < 3600) {
            return std::format("{0}m {1:02}s", total / 60, total % 60);
        }
        return std::format("{0}h {1:02}m", total / 3600, total % 3600 / 60);
    }

    TaskAction drawTaskProgress(const ListedTask& listed, const double elapsedSeconds) {
        const BackgroundTask& task = listed.task;
        ImGui::PushID(static_cast<int>(task.id));
        ImGui::TextUnformatted(task.title.c_str());
        const std::string elapsed = formatElapsed(elapsedSeconds);
        const float elapsedWidth = ImGui::CalcTextSize(elapsed.c_str()).x;
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - elapsedWidth, 0.0f));
        ImGui::TextDisabled("%s", elapsed.c_str());
        TaskAction action = TaskAction::None;
        switch (task.state) {
            case TaskState::Submitting:
            case TaskState::Running:
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("%s", task.step.c_str());
                ImGui::PopStyleColor();
                break;
            case TaskState::Cancelling:
                ImGui::TextDisabled("Cancelling");
                break;
            case TaskState::Succeeded:
                ImGui::TextDisabled("Done");
                break;
            case TaskState::Cancelled:
                ImGui::TextDisabled("Cancelled");
                break;
            case TaskState::Failed: {
                const std::string message = task.error.message();
                ImGui::PushStyleColor(ImGuiCol_Text, FAILED_COLOR);
                ImGui::TextWrapped("%s", message.c_str());
                ImGui::PopStyleColor();
                break;
            }
        }
        // An empty overlay, because ImGui draws its own just past the fill, so it would travel along the bar.
        ImGui::ProgressBar(task.fraction, ImVec2(-FLT_MIN, 0.0f), "");
        const ImVec2 barMin = ImGui::GetItemRectMin();
        const ImVec2 barMax = ImGui::GetItemRectMax();
        const std::string percent = std::format("{0}%", static_cast<int>(std::lround(task.fraction * 100.0f)));
        const ImVec2 percentSize = ImGui::CalcTextSize(percent.c_str());
        const ImVec2 percentPosition = ImVec2(std::floor((barMin.x + barMax.x - percentSize.x) * 0.5f), std::floor((barMin.y + barMax.y - percentSize.y) * 0.5f));
        ImGui::GetWindowDrawList()->AddText(percentPosition, ImGui::GetColorU32(ImGuiCol_Text), percent.c_str());
        if (task.state == TaskState::Failed && ImGui::SmallButton("Dismiss")) {
            action = TaskAction::Dismiss;
        }
        if (task.state == TaskState::Running && ImGui::SmallButton("Cancel")) {
            action = TaskAction::Cancel;
        }
        ImGui::PopID();
        return action;
    }
}
