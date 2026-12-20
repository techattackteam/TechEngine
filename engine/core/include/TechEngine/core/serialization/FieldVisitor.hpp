#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceTypeTag.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>
#include <TechEngine/core/serialization/Visit.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TechEngine {
    // Unlike the other archives it has no nameless field(value), so a visit that forgets a name does not compile.
    class FieldVisitor {
    public:
        virtual ~FieldVisitor() = default;

        virtual void visitBool(std::string_view name, bool& value, const FieldLabels& labels) = 0;

        virtual void visitInt8(std::string_view name, std::int8_t& value, const FieldLabels& labels) = 0;

        virtual void visitUInt8(std::string_view name, std::uint8_t& value, const FieldLabels& labels) = 0;

        virtual void visitInt16(std::string_view name, std::int16_t& value, const FieldLabels& labels) = 0;

        virtual void visitUInt16(std::string_view name, std::uint16_t& value, const FieldLabels& labels) = 0;

        virtual void visitInt32(std::string_view name, std::int32_t& value, const FieldLabels& labels) = 0;

        virtual void visitUInt32(std::string_view name, std::uint32_t& value, const FieldLabels& labels) = 0;

        virtual void visitInt64(std::string_view name, std::int64_t& value, const FieldLabels& labels) = 0;

        virtual void visitUInt64(std::string_view name, std::uint64_t& value, const FieldLabels& labels) = 0;

        virtual void visitFloat(std::string_view name, float& value, const FieldLabels& labels) = 0;

        virtual void visitDouble(std::string_view name, double& value, const FieldLabels& labels) = 0;

        virtual void visitVec3(std::string_view name, Vec3& value, const FieldLabels& labels) = 0;

        virtual void visitString(std::string_view name, std::string& value, const FieldLabels& labels) = 0;

        virtual void visitStringId(std::string_view name, StringId value, const FieldLabels& labels) = 0;

        virtual void visitEntity(std::string_view name, Entity& value, const FieldLabels& labels) = 0;

        // typeTag is empty for an asset type that no cache has registered a loader for.
        virtual void visitAsset(std::string_view name, StringId typeTag, ResourceId& id, ResourceSlotId& handle, const FieldLabels& labels) = 0;

        virtual void visitBulk(std::string_view name, std::size_t count, const FieldLabels& labels) = 0;

        void field(const std::string_view name, bool& value, const FieldLabels& labels = {}) {
            visitBool(name, value, labels);
        }

        void field(const std::string_view name, std::int8_t& value, const FieldLabels& labels = {}) {
            visitInt8(name, value, labels);
        }

        void field(const std::string_view name, std::uint8_t& value, const FieldLabels& labels = {}) {
            visitUInt8(name, value, labels);
        }

        void field(const std::string_view name, std::int16_t& value, const FieldLabels& labels = {}) {
            visitInt16(name, value, labels);
        }

        void field(const std::string_view name, std::uint16_t& value, const FieldLabels& labels = {}) {
            visitUInt16(name, value, labels);
        }

        void field(const std::string_view name, std::int32_t& value, const FieldLabels& labels = {}) {
            visitInt32(name, value, labels);
        }

        void field(const std::string_view name, std::uint32_t& value, const FieldLabels& labels = {}) {
            visitUInt32(name, value, labels);
        }

        void field(const std::string_view name, std::int64_t& value, const FieldLabels& labels = {}) {
            visitInt64(name, value, labels);
        }

        void field(const std::string_view name, std::uint64_t& value, const FieldLabels& labels = {}) {
            visitUInt64(name, value, labels);
        }

        void field(const std::string_view name, float& value, const FieldLabels& labels = {}) {
            visitFloat(name, value, labels);
        }

        void field(const std::string_view name, double& value, const FieldLabels& labels = {}) {
            visitDouble(name, value, labels);
        }

        void field(const std::string_view name, Vec3& value, const FieldLabels& labels = {}) {
            visitVec3(name, value, labels);
        }

        void field(const std::string_view name, std::string& value, const FieldLabels& labels = {}) {
            visitString(name, value, labels);
        }

        void field(const std::string_view name, StringId& value, const FieldLabels& labels = {}) {
            visitStringId(name, value, labels);
        }

        void field(const std::string_view name, Entity& value, const FieldLabels& labels = {}) {
            visitEntity(name, value, labels);
        }

        template<typename T>
        void field(const std::string_view name, AssetRef<T>& value, const FieldLabels& labels = {}) {
            ResourceSlotId slot = value.handle.slot();
            visitAsset(name, resourceTypeTag<T>(), value.id, slot, labels);
            value.handle = ResourceHandle<T>{slot.index, slot.generation};
        }

        template<typename T>
        void field(const std::string_view name, std::vector<T>& values, const FieldLabels& labels = {}) {
            if constexpr (Visitable<T, FieldVisitor>) {
                for (T& value: values) {
                    field(name, value, labels);
                }
            } else {
                visitBulk(name, values.size(), labels);
            }
        }

        template<typename T>
        void field(std::string_view, T& value, const FieldLabels& = {}) {
            static_assert(Visitable<T, FieldVisitor>, "No field overload and no visit(archive, value) for this type; give it a visit function in its own namespace.");
            visit(*this, value);
        }
    };
}
