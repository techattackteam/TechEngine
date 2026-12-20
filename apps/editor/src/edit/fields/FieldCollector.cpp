#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <edit/fields/FieldCollector.hpp>

#include <cctype>
#include <string>
#include <utility>

namespace TechEngine {
    FieldCollector::FieldCollector(const Scene& scene, std::vector<FieldRow>& rows) : m_scene(&scene), m_rows(&rows) {
    }

    void FieldCollector::visitBool(const std::string_view name, bool& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Bool, value, labels);
    }

    void FieldCollector::visitInt8(const std::string_view name, std::int8_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Int8, value, labels);
    }

    void FieldCollector::visitUInt8(const std::string_view name, std::uint8_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::UInt8, value, labels);
    }

    void FieldCollector::visitInt16(const std::string_view name, std::int16_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Int16, value, labels);
    }

    void FieldCollector::visitUInt16(const std::string_view name, std::uint16_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::UInt16, value, labels);
    }

    void FieldCollector::visitInt32(const std::string_view name, std::int32_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Int32, value, labels);
    }

    void FieldCollector::visitUInt32(const std::string_view name, std::uint32_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::UInt32, value, labels);
    }

    void FieldCollector::visitInt64(const std::string_view name, std::int64_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Int64, value, labels);
    }

    void FieldCollector::visitUInt64(const std::string_view name, std::uint64_t& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::UInt64, value, labels);
    }

    void FieldCollector::visitFloat(const std::string_view name, float& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Float, value, labels);
    }

    void FieldCollector::visitDouble(const std::string_view name, double& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Double, value, labels);
    }

    void FieldCollector::visitVec3(const std::string_view name, Vec3& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::Vec3, value, labels);
    }

    void FieldCollector::visitString(const std::string_view name, std::string& value, const FieldLabels& labels) {
        appendRow(name, FieldKind::String, value, labels);
    }

    void FieldCollector::visitStringId(const std::string_view name, const StringId value, const FieldLabels& labels) {
        appendRow(name, FieldKind::StringId, value.value(), labels);
    }

    void FieldCollector::visitEntity(const std::string_view name, Entity& value, const FieldLabels& labels) {
        const bool live = m_scene->contains(value);
        appendRow(name, FieldKind::Entity, live ? value : Entity{}, labels);
        m_rows->back().entityName = live ? m_scene->getComponent<Name>(value).value : std::string();
    }

    void FieldCollector::visitAsset(const std::string_view name, const StringId typeTag, ResourceId& id, ResourceSlotId&, const FieldLabels& labels) {
        appendRow(name, FieldKind::Asset, id, labels);
        m_rows->back().assetType = typeTag;
    }

    void FieldCollector::visitBulk(const std::string_view name, const std::size_t count, const FieldLabels& labels) {
        appendRow(name, FieldKind::Bulk, static_cast<std::uint64_t>(count), labels);
    }

    void FieldCollector::appendRow(const std::string_view name, const FieldKind kind, FieldValue value, const FieldLabels& labels) {
        FieldRow& row = m_rows->emplace_back();
        row.index = m_index;
        row.name = name;
        row.label = getLabel(name, labels);
        row.tooltip = labels.tooltip;
        row.kind = kind;
        row.value = std::move(value);
        row.options.assign(labels.options.begin(), labels.options.end());
        row.labels = labels;
        row.labels.displayName = {};
        row.labels.tooltip = {};
        row.labels.options = {};
        m_index++;
    }

    std::string FieldCollector::getLabel(const std::string_view name, const FieldLabels& labels) {
        if (!labels.displayName.empty()) {
            return std::string(labels.displayName);
        }
        std::string label;
        bool wordStart = true;
        for (const char character: name) {
            if (character == '.') {
                wordStart = true;
                continue;
            }
            // The <cctype> functions take an unsigned char; a negative char is undefined behaviour.
            const unsigned char byte = static_cast<unsigned char>(character);
            wordStart = wordStart || std::isupper(byte) != 0;
            if (wordStart && !label.empty()) {
                label += ' ';
            }
            label += wordStart ? static_cast<char>(std::toupper(byte)) : character;
            wordStart = false;
        }
        return label;
    }
}
