#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <cstdint>
#include <vector>

namespace TechEngine {
    class EditSession;

    // The active entity lands on world. Every other entity moves by the same change, so it keeps its place relative to
    // the active one; entities holds the topmost selected, so the active entity may move only through an ancestor.
    class GizmoEditCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        std::vector<Entity> m_entities;
        Entity m_active;
        Mat4 m_world = Mat4(1.0f);
        std::uint64_t m_gesture = 0;

    public:
        GizmoEditCommand(EditSession& session, std::vector<Entity> entities, Entity active, const Mat4& world, std::uint64_t gesture);

        void apply(Scene& scene) override;

    private:
        Mat4 getTargetWorld(Entity entity, const Mat4& entityWorld, const Mat4& activeWorld) const;
    };
}
