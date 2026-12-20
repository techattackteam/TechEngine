#pragma once

#include <TechEngine/core/scene/Entity.hpp>

#include <span>
#include <vector>

namespace TechEngine {
    inline constexpr const char* ENTITY_DRAG_PAYLOAD = "TE_HIERARCHY_ENTITY";

    // Call between BeginDragDropSource and EndDragDropSource. entities must not be empty.
    void setEntityDragPayload(std::span<const Entity> entities);

    // The entities the drag in flight carries. False when nothing is dragged, or the drag carries no entities.
    bool peekEntityDrag(std::vector<Entity>& out);
}
