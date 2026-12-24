#pragma once

#include <TechEngine/core/serialization/FieldVisitor.hpp>

#include <edit/fields/FieldValue.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace TechEngine {
    class FieldSetter final : public FieldVisitor {
    private:
        std::uint32_t m_target = 0;
        const FieldValue* m_value = nullptr;
        std::uint32_t m_index = 0;
        bool m_isAssetWrite = false;
        ResourceSlotId m_assetHandle;
        FieldValue m_oldValue;
        bool m_applied = false;
        bool m_changed = false;

    public:
        // value must outlive the walk.
        FieldSetter(std::uint32_t field, const FieldValue& value);

        // Only this form writes an asset field: it sets the field's id to value and its handle to assetHandle, which is null
        // for None and for a field inside an asset, whose payload names its references by id alone.
        FieldSetter(std::uint32_t field, const FieldValue& value, ResourceSlotId assetHandle);

        // False when the index names no field, a read-only field, an asset field in the form without a handle, or
        // a field whose type differs from the value's.
        bool wasApplied() const;

        // A number, or each axis of a Vec3, is held inside its field's range before it is stored, so this compares the
        // field with what it held before, not with the value asked for.
        bool changedField() const;

        const FieldValue& getOldValue() const;

        void visitBool(std::string_view name, bool& value, const FieldLabels& labels) override;

        void visitInt8(std::string_view name, std::int8_t& value, const FieldLabels& labels) override;

        void visitUInt8(std::string_view name, std::uint8_t& value, const FieldLabels& labels) override;

        void visitInt16(std::string_view name, std::int16_t& value, const FieldLabels& labels) override;

        void visitUInt16(std::string_view name, std::uint16_t& value, const FieldLabels& labels) override;

        void visitInt32(std::string_view name, std::int32_t& value, const FieldLabels& labels) override;

        void visitUInt32(std::string_view name, std::uint32_t& value, const FieldLabels& labels) override;

        void visitInt64(std::string_view name, std::int64_t& value, const FieldLabels& labels) override;

        void visitUInt64(std::string_view name, std::uint64_t& value, const FieldLabels& labels) override;

        void visitFloat(std::string_view name, float& value, const FieldLabels& labels) override;

        void visitDouble(std::string_view name, double& value, const FieldLabels& labels) override;

        void visitVec3(std::string_view name, Vec3& value, const FieldLabels& labels) override;

        void visitString(std::string_view name, std::string& value, const FieldLabels& labels) override;

        void visitStringId(std::string_view name, StringId value, const FieldLabels& labels) override;

        void visitEntity(std::string_view name, Entity& value, const FieldLabels& labels) override;

        void visitAsset(std::string_view name, StringId typeTag, ResourceId& id, ResourceSlotId& handle, const FieldLabels& labels) override;

        void visitBulk(std::string_view name, std::size_t count, const FieldLabels& labels) override;

    private:
        template<typename T>
        void assign(T& field, const FieldLabels& labels);

        void skipReadOnly();
    };
}
