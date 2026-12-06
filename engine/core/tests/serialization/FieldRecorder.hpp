#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>
#include <TechEngine/core/serialization/FieldVisitor.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TechEngineTests {
    struct RecordedField {
        std::string name;
        std::string kind;

        bool operator==(const RecordedField&) const = default;
    };

    // Records every field it is shown, and sets a numeric field named writeName to writeValue, or an asset field named
    // writeName to writeAsset and writeAssetHandle.
    class FieldRecorder final : public TechEngine::FieldVisitor {
    public:
        std::vector<RecordedField> fields;
        std::vector<TechEngine::StringId> stringIds;
        std::vector<TechEngine::Entity> entities;
        std::vector<TechEngine::ResourceId> assets;
        std::vector<TechEngine::StringId> assetTypes;
        std::vector<std::size_t> bulkCounts;
        std::vector<TechEngine::Vec3> vec3s;
        std::vector<TechEngine::FieldLabels> recordedLabels;
        std::string writeName;
        TechEngine::ResourceId writeAsset;
        TechEngine::ResourceSlotId writeAssetHandle;
        double writeValue = 0.0;

        void visitBool(const std::string_view name, bool&, const TechEngine::FieldLabels& labels) override {
            record(name, "bool", labels);
        }

        void visitInt8(const std::string_view name, std::int8_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "int8", labels);
            write(name, value);
        }

        void visitUInt8(const std::string_view name, std::uint8_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "uint8", labels);
            write(name, value);
        }

        void visitInt16(const std::string_view name, std::int16_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "int16", labels);
            write(name, value);
        }

        void visitUInt16(const std::string_view name, std::uint16_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "uint16", labels);
            write(name, value);
        }

        void visitInt32(const std::string_view name, std::int32_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "int32", labels);
            write(name, value);
        }

        void visitUInt32(const std::string_view name, std::uint32_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "uint32", labels);
            write(name, value);
        }

        void visitInt64(const std::string_view name, std::int64_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "int64", labels);
            write(name, value);
        }

        void visitUInt64(const std::string_view name, std::uint64_t& value, const TechEngine::FieldLabels& labels) override {
            record(name, "uint64", labels);
            write(name, value);
        }

        void visitFloat(const std::string_view name, float& value, const TechEngine::FieldLabels& labels) override {
            record(name, "float", labels);
            write(name, value);
        }

        void visitDouble(const std::string_view name, double& value, const TechEngine::FieldLabels& labels) override {
            record(name, "double", labels);
            write(name, value);
        }

        void visitVec3(const std::string_view name, TechEngine::Vec3& value, const TechEngine::FieldLabels& labels) override {
            record(name, "vec3", labels);
            vec3s.push_back(value);
        }

        void visitString(const std::string_view name, std::string&, const TechEngine::FieldLabels& labels) override {
            record(name, "string", labels);
        }

        void visitStringId(const std::string_view name, const TechEngine::StringId value, const TechEngine::FieldLabels& labels) override {
            record(name, "stringId", labels);
            stringIds.push_back(value);
        }

        void visitEntity(const std::string_view name, const TechEngine::Entity value, const TechEngine::FieldLabels& labels) override {
            record(name, "entity", labels);
            entities.push_back(value);
        }

        void visitAsset(const std::string_view name, const TechEngine::StringId typeTag, TechEngine::ResourceId& id, TechEngine::ResourceSlotId& handle, const TechEngine::FieldLabels& labels) override {
            record(name, "asset", labels);
            assets.push_back(id);
            assetTypes.push_back(typeTag);
            if (name == writeName) {
                id = writeAsset;
                handle = writeAssetHandle;
            }
        }

        void visitBulk(const std::string_view name, const std::size_t count, const TechEngine::FieldLabels& labels) override {
            record(name, "bulk", labels);
            bulkCounts.push_back(count);
        }

    private:
        void record(const std::string_view name, const std::string_view kind, const TechEngine::FieldLabels& fieldLabels) {
            fields.push_back(RecordedField{std::string(name), std::string(kind)});
            recordedLabels.push_back(fieldLabels);
        }

        template<typename T>
        void write(const std::string_view name, T& value) {
            if (!writeName.empty() && name == writeName) {
                value = static_cast<T>(writeValue);
            }
        }
    };
}
