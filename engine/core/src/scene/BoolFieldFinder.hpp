#pragma once

#include <TechEngine/core/serialization/FieldVisitor.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace TechEngine {
    class BoolFieldFinder final : public FieldVisitor {
    private:
        const bool* m_target = nullptr;
        std::uint32_t m_index = 0;
        std::uint32_t m_foundIndex = 0;
        bool m_wasFound = false;

    public:
        explicit BoolFieldFinder(const bool* target);

        bool wasFound() const;

        std::uint32_t getIndex() const;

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
    };
}
