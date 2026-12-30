#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <edit/scene/ComponentCapture.hpp>
#include <edit/scene/HierarchyCommands.hpp>
#include <edit/scene/SceneEdit.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>

#include <algorithm>
#include <utility>

namespace TechEngine {
    struct OrderedParent {
        void (*order)(Scene& scene, Entity parent) = nullptr;
        Entity parent;
    };

    static std::vector<Entity> getChildrenOrRoots(const Scene& scene, const Entity parent) {
        return parent.valid() ? scene.getChildren(parent) : scene.getRoots();
    }

    static std::size_t getSiblingPosition(const Scene& scene, const Entity entity) {
        const std::vector<Entity> siblings = getChildrenOrRoots(scene, scene.getParent(entity));
        return static_cast<std::size_t>(std::ranges::find(siblings, entity) - siblings.begin());
    }

    CreateEntityCommand::CreateEntityCommand(EditSession& session, const Entity parent) : m_session(&session), m_parent(parent) {
    }

    void CreateEntityCommand::apply(Scene& scene) {
        SceneEdit edit(*m_session, scene, "CreateEntityCommand");
        const Entity newEntity = scene.createEntity();

        if (m_parent.valid()) {
            const bool parented = scene.setParent(newEntity, m_parent, 0, ReparentMode::PreserveWorld);
            if (!parented) {
                TE_LOGGER_WARN("Failed to parent new entity {0} under {1}", newEntity, m_parent);
                scene.destroyEntity(newEntity);
                return;
            }
        }

        edit.record(EntityCreatedRecord{newEntity});
        edit.commit();
    }

    DestroyEntityCommand::DestroyEntityCommand(EditSession& session, const ComponentRegistry& registry, std::vector<Entity> entities) : m_session(&session), m_registry(&registry), m_entities(std::move(entities)) {
    }

    void DestroyEntityCommand::apply(Scene& scene) {
        SceneEdit edit(*m_session, scene, "DestroyEntityCommand");
        std::vector<OrderedParent> orderedParents;
        for (const Entity entity: m_entities) {
            if (!edit.isLive(entity)) {
                continue;
            }

            // Read before the destroy, which takes the entity's components and its parent with it.
            const ComponentTypeRecord* ordered = m_registry->findOrderedByParent(scene, entity);
            const Entity parent = scene.getParent(entity);
            std::vector<EntityDestroyedRecord> records;
            captureSubtree(scene, entity, records);
            const bool destroyed = scene.destroyEntity(entity);
            if (!destroyed) {
                TE_LOGGER_WARN("DestroyEntityCommand failed to destroy entity {0}", entity);
                continue;
            }
            for (EntityDestroyedRecord& record: records) {
                edit.record(std::move(record));
            }
            if (ordered != nullptr) {
                orderedParents.push_back(OrderedParent{ordered->orderUnderParent, parent});
            }
        }

        if (!edit.hasChanged()) {
            return;
        }
        for (const OrderedParent& ordered: orderedParents) {
            ordered.order(scene, ordered.parent);
        }
        m_session->removeDeadFromSelection(scene);
        edit.commit();
    }

    void DestroyEntityCommand::captureSubtree(Scene& scene, const Entity root, std::vector<EntityDestroyedRecord>& out) const {
        const std::vector<Entity> children = scene.getChildren(root);
        for (auto child = children.rbegin(); child != children.rend(); child++) {
            captureSubtree(scene, *child, out);
        }

        EntityDestroyedRecord record;
        record.entity = root;
        record.parent = scene.getParent(root);
        record.position = getSiblingPosition(scene, root);
        for (const ComponentTypeRecord& type: m_registry->records()) {
            if (type.id == componentTypeId<Hierarchy>()) {
                continue;
            }
            void* component = scene.componentRaw(root, type.id);
            if (component != nullptr) {
                captureComponent(type, component, record.components.emplace_back());
            }
        }
        out.push_back(std::move(record));
    }

    ReparentEntityCommand::ReparentEntityCommand(EditSession& session, const ComponentRegistry& registry, std::vector<Entity> children, const Entity parent, const std::size_t position)
        : m_session(&session), m_registry(&registry), m_children(std::move(children)), m_parent(parent), m_position(position) {
    }

    void ReparentEntityCommand::apply(Scene& scene) {
        SceneEdit edit(*m_session, scene, "ReparentEntityCommand");
        for (const Entity child: m_children) {
            if (!edit.isLive(child)) {
                return;
            }
            if (m_registry->findOrderedByParent(scene, child) != nullptr) {
                TE_LOGGER_WARN("ReparentEntityCommand refused to move entity {0} that is ordered by its parent", child);
                return;
            }
        }

        if (m_parent.valid() && !scene.contains(m_parent)) {
            TE_LOGGER_WARN("ReparentEntityCommand applied with a dead parent {0}", m_parent);
            return;
        }
        if (isInMovedSubtree(scene, m_parent)) {
            TE_LOGGER_WARN("ReparentEntityCommand refused to move entities into their own subtree under {0}", m_parent);
            return;
        }

        Entity previous = getInsertAnchor(scene);
        for (const Entity child: m_children) {
            const std::size_t position = getPositionAfter(scene, child, previous);
            ReparentRecord record = captureReparent(scene, child);
            if (record.oldParent == m_parent && record.oldPosition == position) {
                previous = child;
                continue;
            }
            const bool moved = moveChild(scene, child, position);
            if (!moved) {
                TE_LOGGER_WARN("ReparentEntityCommand failed to move entity {0} to position {1}", child, position);
                continue;
            }
            previous = child;
            edit.record(std::move(record));
        }
        edit.commit();
    }

    bool ReparentEntityCommand::isMoved(const Entity entity) const {
        return std::ranges::find(m_children, entity) != m_children.end();
    }

    bool ReparentEntityCommand::isInMovedSubtree(const Scene& scene, const Entity entity) const {
        for (Entity ancestor = entity; ancestor.valid(); ancestor = scene.getParent(ancestor)) {
            if (isMoved(ancestor)) {
                return true;
            }
        }
        return false;
    }

    Entity ReparentEntityCommand::getInsertAnchor(const Scene& scene) const {
        Entity anchor;
        std::size_t kept = 0;
        for (const Entity sibling: getChildrenOrRoots(scene, m_parent)) {
            if (kept == m_position) {
                break;
            }
            if (!isMoved(sibling)) {
                anchor = sibling;
                kept++;
            }
        }
        return anchor;
    }

    std::size_t ReparentEntityCommand::getPositionAfter(const Scene& scene, const Entity child, const Entity anchor) const {
        if (!anchor.valid()) {
            return 0;
        }
        std::size_t position = 0;
        for (const Entity sibling: getChildrenOrRoots(scene, m_parent)) {
            if (sibling == child) {
                continue;
            }
            position++;
            if (sibling == anchor) {
                break;
            }
        }
        return position;
    }

    bool ReparentEntityCommand::moveChild(Scene& scene, const Entity child, const std::size_t position) const {
        if (scene.getParent(child) == m_parent) {
            return scene.reorderChild(child, position);
        }
        if (!m_parent.valid()) {
            return scene.unparent(child, position, ReparentMode::PreserveWorld);
        }
        return scene.setParent(child, m_parent, position, ReparentMode::PreserveWorld);
    }

    ReparentRecord ReparentEntityCommand::captureReparent(const Scene& scene, const Entity child) const {
        ReparentRecord record;
        record.entity = child;
        record.oldLocal = scene.getComponent<Transform>(child).getLocal();
        record.oldParent = scene.getParent(child);
        record.oldPosition = getSiblingPosition(scene, child);
        return record;
    }

    RenameEntityCommand::RenameEntityCommand(EditSession& session, const ComponentRegistry& registry, std::vector<Entity> entities, std::string name) : m_session(&session), m_registry(&registry), m_entities(std::move(entities)), m_name(std::move(name)) {
    }

    void RenameEntityCommand::apply(Scene& scene) {
        SceneEdit edit(*m_session, scene, "RenameEntityCommand");
        for (Entity entity: m_entities) {
            if (!edit.isLive(entity)) {
                continue;
            }
            if (m_registry->findOrderedByParent(scene, entity) != nullptr) {
                TE_LOGGER_WARN("RenameEntityCommand refused to rename entity {0} that is ordered by its parent", entity);
                continue;
            }

            Name& name = scene.getComponent<Name>(entity);
            if (name.value == m_name) {
                continue;
            }

            RenameRecord record;
            record.entity = entity;
            record.oldName = std::move(name.value);
            name.value = m_name;
            edit.record(std::move(record));
        }

        edit.commit();
    }

    SelectEntityCommand::SelectEntityCommand(EditSession& session, std::vector<Entity> selection, const Entity active, const std::uint64_t sequence) : m_session(&session), m_selection(std::move(selection)), m_active(active), m_sequence(sequence) {
    }

    void SelectEntityCommand::apply(Scene& scene) {
        m_session->setSelection(std::move(m_selection), m_active, m_sequence);
        m_session->removeDeadFromSelection(scene);
    }
}
