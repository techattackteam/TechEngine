#pragma once

#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/ComponentStorage.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldVisitor.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/ReferenceVisitor.hpp>
#include <TechEngine/core/serialization/Visit.hpp>
#include <TechEngine/core/serialization/Writer.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TechEngine {
    struct ComponentTypeRecord {
        ComponentTypeId id;
        ComponentDenseId denseId;
        std::string tag;
        std::unique_ptr<IComponentStorage> (*createStorage)();
        void (*writePayload)(Writer& writer, const void* component) = nullptr;
        void (*readPayload)(Reader& reader, void* component) = nullptr;
        void (*visitReferences)(ReferenceVisitor& visitor, void* component) = nullptr;
        void (*visitFields)(FieldVisitor& visitor, void* component) = nullptr;
        void (*editFields)(FieldVisitor& visitor, void* component) = nullptr;
        // Null for a component with no flag that a scene allows on one entity only, such as Camera::main.
        bool (*setFlagOnly)(Scene& scene, Entity entity, bool& wasSet, std::vector<Entity>& cleared) = nullptr;
        std::size_t (*countFlagged)(const Scene& scene) = nullptr;
        // The flag's index in a visitFields or editFields walk, read only when setFlagOnly is set.
        std::uint32_t flagField = 0;
        // Set for a component whose entities their parent orders and names, such as a camera path's keys. The editor
        // then refuses to rename or move such an entity, and calls this after any edit that may change the order.
        void (*orderUnderParent)(Scene& scene, Entity parent) = nullptr;
    };

    class ComponentRegistry {
    private:
        std::vector<ComponentTypeRecord> m_componentRecords;
        std::unordered_map<ComponentTypeId, std::uint16_t> m_indexById;
        std::uint32_t m_typeLimit = ComponentDenseId::VALUE_COUNT;
        bool m_frozen = false;

    public:
        explicit ComponentRegistry(std::uint32_t typeLimit = ComponentDenseId::VALUE_COUNT);

        ComponentRegistry(const ComponentRegistry&) = delete;

        ComponentRegistry& operator=(const ComponentRegistry&) = delete;

        // A visit that is not visible here registers T as not serializable, silently. Define it
        // in T's own header, or as a hidden friend, so every registering TU sees the same answer.
        template<ComponentValue T>
        ComponentTypeId registerComponent(const std::string_view tag) {
            void (*visitFields)(FieldVisitor&, void*) = nullptr;
            void (*editFields)(FieldVisitor&, void*) = nullptr;
            if constexpr (Visitable<T, FieldVisitor>) {
                visitFields = &visitComponentFields<T>;
                editFields = &editComponentFields<T>;
            }

            ComponentTypeId id;
            if constexpr (Visitable<T, Writer> && Visitable<T, Reader> && Visitable<T, ReferenceVisitor>) {
                id = registerType(tag, internal::g_componentTypeSlot<T>, &createComponentStorage<T>, &writeComponentPayload<T>, &readComponentPayload<T>, &visitComponentReferences<T>, visitFields, editFields);
            } else if constexpr (Visitable<T, Writer> && Visitable<T, Reader>) {
                id = registerType(tag, internal::g_componentTypeSlot<T>, &createComponentStorage<T>, &writeComponentPayload<T>, &readComponentPayload<T>, nullptr, visitFields, editFields);
            } else {
                id = registerType(tag, internal::g_componentTypeSlot<T>, &createComponentStorage<T>, nullptr, nullptr, nullptr, visitFields, editFields);
            }
            internal::g_componentTypeSlot<T> = id;
            return id;
        }

        // For a component that a scene allows Flag on one entity only. Flag must be a field of T's visit.
        template<ComponentValue T, bool T::* Flag>
        ComponentTypeId registerComponent(const std::string_view tag) {
            static_assert(Visitable<T, FieldVisitor>, "A flagged component needs a visit that reaches its flag");
            const ComponentTypeId id = registerComponent<T>(tag);
            T instance{};
            const std::uint32_t flagField = findBoolField(&visitComponentFields<T>, &instance, &(instance.*Flag));
            setFlag(id, &setComponentFlagOnly<T, Flag>, &countComponentFlagged<T, Flag>, flagField);
            return id;
        }

        template<ComponentValue T>
        ComponentTypeId registerComponent(const std::string_view tag, void (*orderUnderParent)(Scene& scene, Entity parent)) {
            const ComponentTypeId id = registerComponent<T>(tag);
            setOrderUnderParent(id, orderUnderParent);
            return id;
        }

        // A record pointer, and the span from records(), dangle after the next registration, which can
        // reallocate the records. Once the registry is frozen they never move.
        const ComponentTypeRecord* find(ComponentTypeId id) const;

        const ComponentTypeRecord* find(ComponentDenseId id) const;

        ComponentDenseId getDenseId(ComponentTypeId id) const;

        std::span<const ComponentTypeRecord> records() const;

        // The record of the component that has entity ordered and named by its parent, or null when it carries none.
        const ComponentTypeRecord* findOrderedByParent(const Scene& scene, Entity entity) const;

        void freeze();

        bool frozen() const;

        std::size_t typeCount() const;

    private:
        ComponentTypeId registerType(
            std::string_view tag,
            ComponentTypeId existingTypeId,
            std::unique_ptr<IComponentStorage> (*createStorage)(),
            void (*writePayload)(Writer&, const void*),
            void (*readPayload)(Reader&, void*),
            void (*visitReferences)(ReferenceVisitor&, void*),
            void (*visitFields)(FieldVisitor&, void*),
            void (*editFields)(FieldVisitor&, void*));

        void setFlag(ComponentTypeId id, bool (*setFlagOnly)(Scene&, Entity, bool&, std::vector<Entity>&), std::size_t (*countFlagged)(const Scene&), std::uint32_t flagField);

        void setOrderUnderParent(ComponentTypeId id, void (*orderUnderParent)(Scene&, Entity));

        // The index of the bool at flag in a visitFields walk of instance, one per visit call, which is the index an
        // editor's field edit names. Checks that the walk reaches flag.
        static std::uint32_t findBoolField(void (*visitFields)(FieldVisitor&, void*), void* instance, const bool* flag);

        template<ComponentValue T, bool T::* Flag>
        static bool setComponentFlagOnly(Scene& scene, const Entity entity, bool& wasSet, std::vector<Entity>& cleared) {
            return ComponentFlag::setOnly(scene, Flag, entity, wasSet, cleared);
        }

        template<ComponentValue T, bool T::* Flag>
        static std::size_t countComponentFlagged(const Scene& scene) {
            return ComponentFlag::count(scene, Flag);
        }

        template<ComponentValue T>
        static void writeComponentPayload(Writer& writer, const void* component) {
            writer.field(*const_cast<T*>(static_cast<const T*>(component)));
        }

        template<ComponentValue T>
        static void readComponentPayload(Reader& reader, void* component) {
            reader.field(*static_cast<T*>(component));
        }

        template<ComponentValue T>
        static void visitComponentReferences(ReferenceVisitor& visitor, void* component) {
            visitor.field(*static_cast<T*>(component));
        }

        template<ComponentValue T>
        static void visitComponentFields(FieldVisitor& visitor, void* component) {
            visit(visitor, *static_cast<T*>(component));
        }

        template<ComponentValue T>
        static void editComponentFields(FieldVisitor& visitor, void* component) {
            T copy = *static_cast<T*>(component);
            visit(visitor, copy);
            *static_cast<T*>(component) = std::move(copy);
        }
    };
}
