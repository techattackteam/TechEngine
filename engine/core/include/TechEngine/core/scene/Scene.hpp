#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/events/EventRegistry.hpp>
#include <TechEngine/core/events/EventStreamManager.hpp>
#include <TechEngine/core/events/EventTypeId.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Query.hpp>
#include <TechEngine/core/scene/SceneCommandBuffer.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace TechEngine {
    class ArchetypeStorage;
    class ComponentRegistry;
    struct Name;
    class ScheduleAccess;
    class Transform;
    struct TransformValues;

    enum class ReparentMode { PreserveLocal, PreserveWorld };

    class Scene {
    private:
        friend class Transform;
        friend class SceneCommandBuffer;
        friend class SerialExecutor;
        friend struct SceneAsset;

        ComponentRegistry* m_registry = nullptr;
        std::unique_ptr<ArchetypeStorage> m_storage;
        // Roots are linked as siblings, like children; this holds their first, last and count, and its other links stay null.
        Hierarchy m_roots;
        internal::QuerySource* m_querySource = nullptr;
        std::optional<EventStreamManager> m_events;

    public:
        explicit Scene(ComponentRegistry& registry);

        ~Scene();

        Scene(const Scene&) = delete;

        Scene(Scene&&) = delete;

        Scene& operator=(const Scene&) = delete;

        Scene& operator=(Scene&&) = delete;

        Entity createEntity();

        bool destroyEntity(Entity entity);

        bool contains(Entity entity) const;

        bool isRegistered(ComponentTypeId type) const;

        void clear();

        template<typename Component>
            requires(!std::same_as<Component, Hierarchy>)
        Component& getComponent(const Entity entity) {
            validateWrite(componentTypeId<Component>());
            return *static_cast<Component*>(componentRawChecked(entity, componentTypeId<Component>()));
        }

        template<typename Component>
        const Component& getComponent(const Entity entity) const {
            validateRead(componentTypeId<Component>());
            return *static_cast<const Component*>(componentRawChecked(entity, componentTypeId<Component>()));
        }

        template<typename Component>
        bool hasComponent(const Entity entity) const {
            validateRead(componentTypeId<Component>());
            return componentRaw(entity, componentTypeId<Component>()) != nullptr;
        }

        template<ComponentValue Component, typename... Arguments>
            requires(!std::same_as<Component, Hierarchy>) && (!std::same_as<Component, Transform>) && (!std::same_as<Component, Name>) && std::constructible_from<Component, Arguments...>
        void addComponent(const Entity entity, Arguments&&... arguments) {
            if (isSystemExecuting()) {
                getCommands().addComponent<Component>(entity, std::forward<Arguments>(arguments)...);
                return;
            }
            Component value = Component(std::forward<Arguments>(arguments)...);
            (void)addComponentInternal(entity, componentTypeId<Component>(), &value);
        }

        // Pending targets preserve barrier order. Redesign spawn to reserve an Entity if this
        // becomes a user-facing problem.
        template<ComponentValue Component, typename... Arguments>
            requires(!std::same_as<Component, Hierarchy>) && (!std::same_as<Component, Transform>) && (!std::same_as<Component, Name>) && std::constructible_from<Component, Arguments...>
        void addComponent(const PendingEntity entity, Arguments&&... arguments) {
            getCommands().addComponent<Component>(entity, std::forward<Arguments>(arguments)...);
        }

        template<ComponentValue Component>
            requires(!std::same_as<Component, Hierarchy>) && (!std::same_as<Component, Transform>) && (!std::same_as<Component, Name>)
        void removeComponent(const Entity entity) {
            if (isSystemExecuting()) {
                getCommands().removeComponent<Component>(entity);
                return;
            }
            (void)removeComponentInternal(entity, componentTypeId<Component>());
        }

        template<ComponentValue Component>
            requires(!std::same_as<Component, Hierarchy>) && (!std::same_as<Component, Transform>) && (!std::same_as<Component, Name>)
        void removeComponent(const PendingEntity entity) {
            getCommands().removeComponent<Component>(entity);
        }

        // Invalidated by any structural change: creating or destroying an entity, or adding or removing a component.
        void* componentRaw(Entity entity, ComponentTypeId type);

        const void* componentRaw(Entity entity, ComponentTypeId type) const;

        // Both refuse Hierarchy, Transform and Name, as the typed calls do at compile time.
        bool addComponentRaw(Entity entity, ComponentTypeId type);

        bool removeComponentRaw(Entity entity, ComponentTypeId type);

        template<typename Component>
        std::uint64_t getChangeTick(const Entity entity) const {
            return getChangeTickRaw(entity, componentTypeId<Component>());
        }

        template<typename WritableComponents, typename ReadableComponents>
        Query<WritableComponents, ReadableComponents> query() {
            using QueryType = Query<WritableComponents, ReadableComponents>;
            QueryType::forEachWrittenType([this](const ComponentTypeId type) {
                validateWrite(type);
            });
            QueryType::forEachReadOnlyType([this](const ComponentTypeId type) {
                validateRead(type);
            });
            return QueryType(*m_querySource);
        }

        template<typename WritableComponents, typename ReadableComponents>
            requires std::same_as<WritableComponents, Write<>>
        Query<WritableComponents, ReadableComponents> query() const {
            using QueryType = Query<WritableComponents, ReadableComponents>;
            QueryType::forEachReadOnlyType([this](const ComponentTypeId type) {
                validateRead(type);
            });
            return QueryType(*m_querySource);
        }

        SceneCommandBuffer& getCommands();

        void buildEventStreams(EventRegistry& registry);

        template<EventType Event, typename... Arguments>
        void publish(Arguments&&... arguments) {
            if (!eventAccessAllowed()) {
                return;
            }
            m_events->publish(Event{std::forward<Arguments>(arguments)...});
        }

        void makeEventsVisible(std::uint64_t tick);

        void retireEvents();

        bool fromLocalToWorld(Entity entity, Mat4& world) const;

        bool fromWorldToLocal(Entity entity, const TransformValues& world, TransformValues& local) const;

        bool fromWorldToLocal(Entity entity, const Mat4& world, TransformValues& local) const;

        void propagateTransforms();

        Entity getParent(Entity entity) const;

        std::vector<Entity> getRoots() const;

        std::vector<Entity> getChildren(Entity parent) const;

        std::size_t getChildCount(Entity parent) const;

        Entity getFirstRoot() const;

        // Tree order is depth-first: a parent, then each child's subtree in sibling order, then the next root.
        Entity getNextInTreeOrder(Entity entity) const;

        // depth holds entity's depth on entry, 0 for a root, and the returned entity's depth on return.
        Entity getNextInTreeOrder(Entity entity, std::size_t& depth) const;

        bool setParent(Entity child, Entity parent, std::size_t position = 0);

        bool setParent(Entity child, Entity parent, std::size_t position, ReparentMode mode);

        bool unparent(Entity child);

        bool unparent(Entity child, ReparentMode mode);

        bool unparent(Entity child, std::size_t position, ReparentMode mode);

        bool reorderChild(Entity child, std::size_t position);

    private:
        void* componentRawChecked(Entity entity, ComponentTypeId type);

        const void* componentRawChecked(Entity entity, ComponentTypeId type) const;

        Hierarchy* getHierarchy(Entity entity);

        const Hierarchy* getHierarchy(Entity entity) const;

        Hierarchy* getChildList(Entity parent);

        const Hierarchy* getChildList(Entity parent) const;

        std::vector<Entity> collectChildren(const Hierarchy& list) const;

        Entity nextInSubtree(Entity entity, Entity root, std::size_t& depth) const;

        bool hasConsistentLinks(Entity child, const Hierarchy& childHierarchy) const;

        void unlinkChild(Hierarchy& childHierarchy);

        void linkChild(Entity child, Hierarchy& childHierarchy, Entity parent, Entity before, Entity after);

        bool moveChild(Entity child, Entity parent, std::size_t position);

        bool ownsTransform(Entity entity, const Transform* transform) const;

        void propagateTransformSubtree(Entity root);

        static bool decomposeLocalMatrix(const Mat4& matrix, TransformValues& result);

        static bool decomposeRelativeTo(const Mat4& parentWorld, const Mat4& world, TransformValues& local);

        bool isSystemExecuting() const;

        bool immediateStructuralMutationAllowed() const;

        bool eventAccessAllowed() const;

        bool eventBarrierAllowed() const;

        std::span<const std::byte> readEventBytes(EventTypeId type) const;

        void validateRead(ComponentTypeId type) const;

        void validateWrite(ComponentTypeId type);

        std::uint64_t getChangeTickRaw(Entity entity, ComponentTypeId type) const;

        void beginSystem(const ScheduleAccess& access, SceneCommandBuffer& commands, std::uint64_t tick);

        void endSystem();

        void applyCommands(SceneCommandBuffer& commands, std::vector<Entity>& spawned);

        bool addComponentInternal(Entity entity, ComponentTypeId type, const void* value) const;

        bool removeComponentInternal(Entity entity, ComponentTypeId type) const;

        bool isBuiltInComponent(ComponentTypeId type) const;
    };
}
