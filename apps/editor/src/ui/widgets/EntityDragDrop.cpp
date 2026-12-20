#include <ui/widgets/EntityDragDrop.hpp>

#include <imgui.h>

#include <cstddef>
#include <cstring>

namespace TechEngine {
    void setEntityDragPayload(const std::span<const Entity> entities) {
        ImGui::SetDragDropPayload(ENTITY_DRAG_PAYLOAD, entities.data(), entities.size() * sizeof(Entity));
    }

    bool peekEntityDrag(std::vector<Entity>& out) {
        const ImGuiPayload* payload = ImGui::GetDragDropPayload();
        if (payload == nullptr || !payload->IsDataType(ENTITY_DRAG_PAYLOAD) || payload->DataSize <= 0 || payload->DataSize % static_cast<int>(sizeof(Entity)) != 0) {
            return false;
        }
        out.resize(static_cast<std::size_t>(payload->DataSize) / sizeof(Entity));
        std::memcpy(out.data(), payload->Data, static_cast<std::size_t>(payload->DataSize));
        return true;
    }
}
