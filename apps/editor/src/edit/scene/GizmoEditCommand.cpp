#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/components/Transform.hpp>

#include <edit/scene/GizmoEditCommand.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>

#include <utility>

namespace TechEngine {
    GizmoEditCommand::GizmoEditCommand(EditSession& session, std::vector<Entity> entities, const Entity active, const Mat4& world, const std::uint64_t gesture) : m_session(&session), m_entities(std::move(entities)), m_active(active), m_world(world), m_gesture(gesture) {
    }

    void GizmoEditCommand::apply(Scene& scene) {
        if (!scene.contains(m_active)) {
            TE_LOGGER_WARN("GizmoEditCommand applied with a dead active entity");
            return;
        }
        // Read before any write: moving an ancestor of the active entity moves the active entity too.
        const Mat4 activeWorld = scene.getComponent<Transform>(m_active).getWorldMatrix();

        bool changed = false;
        for (const Entity entity: m_entities) {
            if (!entity.valid()) {
                TE_LOGGER_WARN("GizmoEditCommand applied with an invalid entity");
                continue;
            }
            if (!scene.contains(entity)) {
                TE_LOGGER_WARN("GizmoEditCommand applied with a dead entity");
                continue;
            }

            Transform& transform = scene.getComponent<Transform>(entity);
            const Mat4 target = getTargetWorld(entity, transform.getWorldMatrix(), activeWorld);
            if (target == transform.getWorldMatrix()) {
                continue;
            }

            const TransformValues oldLocal = transform.getLocal();
            const bool written = transform.setWorld(target);
            if (!written) {
                TE_LOGGER_WARN("GizmoEditCommand: entity {0} refused its new world transform", entity);
                continue;
            }

            LocalTransformRecord record;
            record.entity = entity;
            record.oldLocal = oldLocal;
            m_session->record(std::move(record), m_gesture);
            changed = true;
        }

        if (changed) {
            m_session->recordSceneChange();
        }
    }

    Mat4 GizmoEditCommand::getTargetWorld(const Entity entity, const Mat4& entityWorld, const Mat4& activeWorld) const {
        if (entity == m_active) {
            return m_world;
        }
        const Mat4 delta = m_world * glm::inverse(activeWorld);
        return delta * entityWorld;
    }
}
