#include <ui/widgets/DragControls.hpp>

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

namespace TechEngine {
    struct HeldDrag {
        ImGuiID id = 0;
        std::array<std::byte, std::max(sizeof(double), sizeof(Vec3))> value{};
    };

    static HeldDrag g_heldDrag;

    static constexpr float VEC3_DRAG_SPEED = 0.1f;
    static constexpr const char* VEC3_FORMAT = "%.2f";
    static constexpr float AXIS_GAP = 4.0f;
    static constexpr float AXIS_HOVER_LIFT = 0.1f;
    static constexpr std::array<const char*, 3> AXIS_LETTERS = {"X", "Y", "Z"};
    static constexpr std::array<ImVec4, 3> AXIS_COLORS = {
        ImVec4(0.80f, 0.15f, 0.15f, 1.0f),
        ImVec4(0.20f, 0.65f, 0.20f, 1.0f),
        ImVec4(0.15f, 0.35f, 0.85f, 1.0f),
    };

    static void takeHeldValue(const ImGuiID id, void* value, const std::size_t size) {
        if (g_heldDrag.id == id) {
            std::memcpy(value, g_heldDrag.value.data(), size);
        }
    }

    static void holdActiveValue(const ImGuiID id, const void* value, const std::size_t size) {
        if (ImGui::IsItemActive()) {
            g_heldDrag.id = id;
            std::memcpy(g_heldDrag.value.data(), value, size);
        } else if (g_heldDrag.id == id) {
            g_heldDrag.id = 0;
        }
    }

    bool dragScalar(const char* label, const ImGuiDataType type, void* value, const float speed, const void* min, const void* max, const char* format) {
        const std::size_t size = ImGui::DataTypeGetInfo(type)->Size;
        const ImGuiID id = ImGui::GetID(label);
        takeHeldValue(id, value, size);
        const bool changed = ImGui::DragScalar(label, type, value, speed, min, max, format, ImGuiSliderFlags_ClampOnInput);
        holdActiveValue(id, value, size);
        return changed;
    }

    bool colorEdit3(const char* label, Vec3& value) {
        const ImGuiID id = ImGui::GetID(label);
        takeHeldValue(id, &value, sizeof(Vec3));
        const bool changed = ImGui::ColorEdit3(label, &value.x, ImGuiColorEditFlags_Float);
        holdActiveValue(id, &value, sizeof(Vec3));
        return changed;
    }

    bool drawVec3Control(const char* id, Vec3& values, const float resetValue, const std::array<bool, 3>& mixedAxes, std::array<bool, 3>& changedAxes) {
        ImGui::PushID(id);
        const float lineHeight = ImGui::GetFrameHeight();
        const ImVec2 letterSize(lineHeight, lineHeight);
        const float dragWidth = std::max(1.0f, (ImGui::GetContentRegionAvail().x - 2.0f * AXIS_GAP) / 3.0f - letterSize.x);

        bool changed = false;
        for (std::size_t axis = 0; axis < 3; axis++) {
            const int component = static_cast<int>(axis);
            ImGui::PushID(component);
            if (axis > 0) {
                ImGui::SameLine(0.0f, AXIS_GAP);
            }
            changedAxes[axis] = false;

            const ImVec4& color = AXIS_COLORS[axis];
            ImGui::PushStyleColor(ImGuiCol_Button, color);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x + AXIS_HOVER_LIFT, color.y + AXIS_HOVER_LIFT, color.z + AXIS_HOVER_LIFT, color.w));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, color);
            if (ImGui::Button(AXIS_LETTERS[axis], letterSize)) {
                values[component] = resetValue;
                changedAxes[axis] = true;
            }
            ImGui::PopStyleColor(3);

            ImGui::SameLine(0.0f, 0.0f);
            ImGui::SetNextItemWidth(dragWidth);
            ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixedAxes[axis]);
            const bool dragged = dragScalar("##drag", ImGuiDataType_Float, &values[component], VEC3_DRAG_SPEED, nullptr, nullptr, VEC3_FORMAT);
            ImGui::PopItemFlag();
            changedAxes[axis] = changedAxes[axis] || dragged;
            changed = changed || changedAxes[axis];
            ImGui::PopID();
        }

        ImGui::PopID();
        return changed;
    }
}
