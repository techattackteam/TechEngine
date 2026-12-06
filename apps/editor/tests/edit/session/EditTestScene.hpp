#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/components/Hierarchy.hpp>
#include <TechEngine/core/scene/components/Name.hpp>
#include <TechEngine/core/scene/components/Transform.hpp>

#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace TechEngineTests {
    struct InspectedAsset {};

    struct InspectedSample {
        static constexpr std::string_view tag = "TechEngineTests::InspectedSample";

        bool enabled = true;
        std::int32_t count = 3;
        std::uint8_t layer = 1;
        double weight = 0.5;
        std::string label = "Sample";
        TechEngine::StringId group = TechEngine::StringId("Group");
        TechEngine::Entity target;
        TechEngine::AssetRef<InspectedAsset> asset;
        std::vector<std::uint32_t> indices = {1, 2, 3};
        // Editable fields after the read-only ones, so a test proves that every read-only field still takes its index.
        float floatField = 1.5f;
        std::int8_t int8Field = -8;
        std::int16_t int16Field = -16;
        std::uint16_t uint16Field = 16;
        std::uint32_t uint32Field = 32;
        std::int64_t int64Field = -64;
        std::uint64_t uint64Field = 64;
        TechEngine::Vec3 tint = TechEngine::Vec3(1.0f, 0.5f, 0.25f);

        template<typename Archive>
        friend void visit(Archive& archive, InspectedSample& value) {
            archive.field("enabled", value.enabled);
            archive.field("count", value.count, {.min = 0.0f, .max = 10.0f, .speed = 0.5f});
            archive.field("layer", value.layer);
            archive.field("weight", value.weight, {.displayName = "Mass (kg)", .tooltip = "Kilograms."});
            archive.field("label", value.label);
            archive.field("group", value.group);
            archive.field("target", value.target);
            archive.field("asset", value.asset);
            archive.field("indices", value.indices);
            archive.field("floatField", value.floatField);
            archive.field("int8Field", value.int8Field);
            archive.field("int16Field", value.int16Field);
            archive.field("uint16Field", value.uint16Field);
            archive.field("uint32Field", value.uint32Field);
            archive.field("int64Field", value.int64Field);
            archive.field("uint64Field", value.uint64Field);
            archive.field("tint", value.tint, {.color = true});
        }
    };

    inline constexpr std::uint32_t SAMPLE_ENABLED_FIELD = 0;
    inline constexpr std::uint32_t SAMPLE_COUNT_FIELD = 1;
    inline constexpr std::uint32_t SAMPLE_LAYER_FIELD = 2;
    inline constexpr std::uint32_t SAMPLE_WEIGHT_FIELD = 3;
    inline constexpr std::uint32_t SAMPLE_LABEL_FIELD = 4;
    inline constexpr std::uint32_t SAMPLE_GROUP_FIELD = 5;
    inline constexpr std::uint32_t SAMPLE_TARGET_FIELD = 6;
    inline constexpr std::uint32_t SAMPLE_ASSET_FIELD = 7;
    inline constexpr std::uint32_t SAMPLE_INDICES_FIELD = 8;
    inline constexpr std::uint32_t SAMPLE_FLOAT_FIELD = 9;
    inline constexpr std::uint32_t SAMPLE_INT8_FIELD = 10;
    inline constexpr std::uint32_t SAMPLE_INT16_FIELD = 11;
    inline constexpr std::uint32_t SAMPLE_UINT16_FIELD = 12;
    inline constexpr std::uint32_t SAMPLE_UINT32_FIELD = 13;
    inline constexpr std::uint32_t SAMPLE_INT64_FIELD = 14;
    inline constexpr std::uint32_t SAMPLE_UINT64_FIELD = 15;
    inline constexpr std::uint32_t SAMPLE_TINT_FIELD = 16;
    inline constexpr std::uint32_t SAMPLE_FIELD_COUNT = 17;

    inline constexpr std::uint32_t TRANSFORM_POSITION_X_FIELD = 0;
    inline constexpr std::uint32_t TRANSFORM_POSITION_Y_FIELD = 1;
    inline constexpr std::uint32_t TRANSFORM_SCALE_X_FIELD = 7;
    inline constexpr std::uint32_t TRANSFORM_FIELD_COUNT = 10;

    inline TechEngine::ComponentRegistry& registerEditComponents(TechEngine::ComponentRegistry& registry) {
        registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
        registry.registerComponent<TechEngine::Transform>(TechEngine::Transform::tag);
        registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
        registry.registerComponent<InspectedSample>(InspectedSample::tag);
        return registry;
    }

    class EditTestScene {
    private:
        TechEngine::ComponentRegistry m_registry;
        std::uint64_t m_selectionSequence = 0;

    public:
        TechEngine::Scene scene{registerEditComponents(m_registry)};
        TechEngine::EditSession session;

        const TechEngine::ComponentRegistry& getRegistry() const {
            return m_registry;
        }

        TechEngine::Entity createNamed(const std::string_view name, const TechEngine::Entity parent = {}) {
            const TechEngine::Entity entity = scene.createEntity();
            REQUIRE(entity.valid());
            scene.getComponent<TechEngine::Name>(entity).value = std::string(name);
            if (parent.valid()) {
                const bool parented = scene.setParent(entity, parent, scene.getChildren(parent).size());
                REQUIRE(parented);
            }
            return entity;
        }

        void selectOnly(const TechEngine::Entity entity) {
            m_selectionSequence++;
            session.setSelection({entity}, entity, m_selectionSequence);
        }

        void select(std::vector<TechEngine::Entity> selection, const TechEngine::Entity active) {
            m_selectionSequence++;
            session.setSelection(std::move(selection), active, m_selectionSequence);
        }

        TechEngine::EditorSnapshot snapshot() const {
            TechEngine::EditorSnapshot out;
            session.buildSnapshot(scene, m_registry, out);
            return out;
        }
    };

    inline std::size_t rowIndex(const TechEngine::EditorSnapshot& snapshot, const TechEngine::Entity entity) {
        const auto row = std::ranges::find(snapshot.hierarchy, entity, &TechEngine::HierarchyRow::entity);
        REQUIRE(row != snapshot.hierarchy.end());
        return static_cast<std::size_t>(row - snapshot.hierarchy.begin());
    }

    // The row helpers point into the snapshot they are given, so a temporary one, such as
    // edit.snapshot() passed straight in, would leave the result dangling. Those overloads are deleted.
    inline const TechEngine::HierarchyRow& rowFor(const TechEngine::EditorSnapshot& snapshot, const TechEngine::Entity entity) {
        return snapshot.hierarchy[rowIndex(snapshot, entity)];
    }

    const TechEngine::HierarchyRow& rowFor(TechEngine::EditorSnapshot&& snapshot, TechEngine::Entity entity) = delete;

    inline const TechEngine::ComponentRow* findComponentRow(const TechEngine::EditorSnapshot& snapshot, const TechEngine::ComponentTypeId type) {
        const auto row = std::ranges::find(snapshot.components, type, &TechEngine::ComponentRow::type);
        if (row == snapshot.components.end()) {
            return nullptr;
        }
        return &*row;
    }

    const TechEngine::ComponentRow* findComponentRow(TechEngine::EditorSnapshot&& snapshot, TechEngine::ComponentTypeId type) = delete;

    inline const TechEngine::ComponentRow& componentRowFor(const TechEngine::EditorSnapshot& snapshot, const TechEngine::ComponentTypeId type) {
        const TechEngine::ComponentRow* row = findComponentRow(snapshot, type);
        REQUIRE(row != nullptr);
        return *row;
    }

    const TechEngine::ComponentRow& componentRowFor(TechEngine::EditorSnapshot&& snapshot, TechEngine::ComponentTypeId type) = delete;

    inline void setEuler(EditTestScene& edit, const TechEngine::Entity entity, const TechEngine::Vec3& degrees) {
        REQUIRE(edit.scene.getComponent<TechEngine::Transform>(entity).setLocal({TechEngine::Vec3(0.0f), TechEngine::Transform::fromEulerDegrees(degrees), TechEngine::Vec3(1.0f)}));
    }

    template<typename Record>
    const Record* findRecord(const std::span<const TechEngine::EditRecord> records, const TechEngine::Entity entity) {
        for (const TechEngine::EditRecord& record: records) {
            const Record* typed = std::get_if<Record>(&record);
            if (typed != nullptr && typed->entity == entity) {
                return typed;
            }
        }
        return nullptr;
    }
}
