#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <scene/BoolFieldFinder.hpp>

namespace TechEngine {
    ComponentRegistry::ComponentRegistry(std::uint32_t typeLimit) : m_typeLimit(typeLimit) {
        TE_CHECK(typeLimit <= ComponentDenseId::VALUE_COUNT, "Component type limit exceeds the dense id capacity: {0}", typeLimit);
    }

    const ComponentTypeRecord* ComponentRegistry::find(ComponentTypeId id) const {
        const auto it = m_indexById.find(id);
        if (it != m_indexById.end()) {
            return &m_componentRecords[it->second];
        }
        return nullptr;
    }

    const ComponentTypeRecord* ComponentRegistry::find(ComponentDenseId id) const {
        if (id.value() < m_componentRecords.size()) {
            return &m_componentRecords[id.value()];
        }
        return nullptr;
    }

    ComponentDenseId ComponentRegistry::getDenseId(const ComponentTypeId id) const {
        const ComponentTypeRecord* record = find(id);
        TE_CHECK(record != nullptr, "Component type is not registered");
        return record->denseId;
    }

    std::span<const ComponentTypeRecord> ComponentRegistry::records() const {
        return m_componentRecords;
    }

    const ComponentTypeRecord* ComponentRegistry::findOrderedByParent(const Scene& scene, const Entity entity) const {
        for (const ComponentTypeRecord& record: m_componentRecords) {
            if (record.orderUnderParent != nullptr && scene.componentRaw(entity, record.id) != nullptr) {
                return &record;
            }
        }
        return nullptr;
    }

    void ComponentRegistry::freeze() {
        m_frozen = true;
    }

    bool ComponentRegistry::frozen() const {
        return m_frozen;
    }

    std::size_t ComponentRegistry::typeCount() const {
        return m_componentRecords.size();
    }

    ComponentTypeId ComponentRegistry::registerType(
        const std::string_view tag,
        const ComponentTypeId existingTypeId,
        std::unique_ptr<IComponentStorage> (*createStorage)(),
        void (*writePayload)(Writer&, const void*),
        void (*readPayload)(Reader&, void*),
        void (*visitReferences)(ReferenceVisitor&, void*),
        void (*visitFields)(FieldVisitor&, void*),
        void (*editFields)(FieldVisitor&, void*)) {
        TE_CHECK(!m_frozen, "Component registration is closed - {0} is registered after the registry was frozen", tag);
        TE_CHECK(!tag.empty(), "A component tag must not be empty");

        const StringId stringId{tag};
        TE_CHECK(stringId.value() != 0, "Component tag hashes to the invalid id: {0}", tag);

        const ComponentTypeId typeId{stringId};
        TE_CHECK(!existingTypeId.valid() || existingTypeId == typeId, "Component type is already registered under a different tag: {0}", tag);
        TE_CHECK(!m_indexById.contains(typeId), "Component tag already registered: {0}", tag);

        TE_CHECK(m_componentRecords.size() < m_typeLimit, "Component type limit exceeded: {0} is registered after {1} types", tag, m_typeLimit);

        const auto recordIndex = static_cast<std::uint16_t>(m_componentRecords.size());
        const ComponentDenseId denseId{recordIndex};

        m_componentRecords.emplace_back(typeId, denseId, std::string{tag}, createStorage, writePayload, readPayload, visitReferences, visitFields, editFields);
        m_indexById.emplace(typeId, recordIndex);
        return typeId;
    }

    void ComponentRegistry::setFlag(const ComponentTypeId id, bool (*setFlagOnly)(Scene&, Entity, bool&, std::vector<Entity>&), std::size_t (*countFlagged)(const Scene&), const std::uint32_t flagField) {
        TE_CHECK(!m_frozen, "Component registration is closed - a flag is set after the registry was frozen");
        const auto it = m_indexById.find(id);
        TE_CHECK(it != m_indexById.end(), "A flag is set on a component type that is not registered");
        ComponentTypeRecord& record = m_componentRecords[it->second];
        record.setFlagOnly = setFlagOnly;
        record.countFlagged = countFlagged;
        record.flagField = flagField;
    }

    void ComponentRegistry::setOrderUnderParent(const ComponentTypeId id, void (*orderUnderParent)(Scene&, Entity)) {
        TE_CHECK(!m_frozen, "Component registration is closed - an order function is set after the registry was frozen");
        const auto it = m_indexById.find(id);
        TE_CHECK(it != m_indexById.end(), "An order function is set on a component type that is not registered");
        m_componentRecords[it->second].orderUnderParent = orderUnderParent;
    }

    std::uint32_t ComponentRegistry::findBoolField(void (*visitFields)(FieldVisitor&, void*), void* instance, const bool* flag) {
        BoolFieldFinder finder(flag);
        visitFields(finder, instance);
        TE_CHECK(finder.wasFound(), "Flag is not a field of the component's visit");
        return finder.getIndex();
    }
}
