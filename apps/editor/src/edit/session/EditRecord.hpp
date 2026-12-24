#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/fields/FieldValue.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace TechEngine {
    struct FieldEditRecord {
        Entity entity;
        ComponentTypeId component;
        std::uint32_t field = 0;
        FieldValue oldValue;
    };

    struct RotationEditRecord {
        Entity entity;
        Quat oldRotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
    };

    struct LocalTransformRecord {
        Entity entity;
        TransformValues oldLocal;
    };

    struct RenameRecord {
        Entity entity;
        std::string oldName;
    };

    struct ComponentAddedRecord {
        Entity entity;
        ComponentTypeId component;
    };

    struct ComponentRemovedRecord {
        Entity entity;
        ComponentTypeId component;
        // The component's writePayload keeps an Entity field's index without its generation, and an
        // AssetRef's id without its handle.
        std::vector<std::byte> payload;
    };

    struct DroppedMaterial {
        std::string slot;
        ResourceId material;

        bool operator==(const DroppedMaterial&) const = default;
    };

    // The slots a mesh change took from a MeshRenderer, because its new mesh does not have them.
    struct DroppedMaterialsRecord {
        Entity entity;
        std::vector<DroppedMaterial> materials;
    };

    struct AssetFieldEditRecord {
        ResourceId asset;
        std::uint32_t field = 0;
        FieldValue oldValue;
    };

    using EditRecord = std::variant<FieldEditRecord, RotationEditRecord, RenameRecord, ComponentAddedRecord, ComponentRemovedRecord, LocalTransformRecord, DroppedMaterialsRecord, AssetFieldEditRecord>;
}
