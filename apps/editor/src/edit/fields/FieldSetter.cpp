#include <edit/fields/FieldRange.hpp>
#include <edit/fields/FieldSetter.hpp>

#include <glm/common.hpp>

#include <algorithm>
#include <type_traits>
#include <variant>

namespace TechEngine {
    FieldSetter::FieldSetter(const std::uint32_t field, const FieldValue& value) : m_target(field), m_value(&value) {
    }

    FieldSetter::FieldSetter(const std::uint32_t field, const FieldValue& value, const ResourceSlotId assetHandle) : m_target(field), m_value(&value), m_isAssetWrite(true), m_assetHandle(assetHandle) {
    }

    bool FieldSetter::wasApplied() const {
        return m_applied;
    }

    bool FieldSetter::changedField() const {
        return m_changed;
    }

    const FieldValue& FieldSetter::getOldValue() const {
        return m_oldValue;
    }

    template<typename T>
    void FieldSetter::assign(T& field, [[maybe_unused]] const FieldLabels& labels) {
        if (m_target == m_index) {
            const T* value = std::get_if<T>(m_value);
            if (value != nullptr) {
                T stored = *value;
                if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
                    if (labels.min < labels.max) {
                        stored = std::clamp(stored, toRangeBound<T>(labels.min), toRangeBound<T>(labels.max));
                    }
                } else if constexpr (std::is_same_v<T, Vec3>) {
                    if (labels.min < labels.max) {
                        stored = glm::clamp(stored, labels.min, labels.max);
                    }
                }
                m_oldValue = field;
                m_changed = field != stored;
                field = stored;
                m_applied = true;
            }
        }
        m_index++;
    }

    void FieldSetter::skipReadOnly() {
        m_index++;
    }

    void FieldSetter::visitBool(std::string_view, bool& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitInt8(std::string_view, std::int8_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitUInt8(std::string_view, std::uint8_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitInt16(std::string_view, std::int16_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitUInt16(std::string_view, std::uint16_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitInt32(std::string_view, std::int32_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitUInt32(std::string_view, std::uint32_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitInt64(std::string_view, std::int64_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitUInt64(std::string_view, std::uint64_t& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitFloat(std::string_view, float& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitDouble(std::string_view, double& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitVec3(std::string_view, Vec3& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitString(std::string_view, std::string& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitStringId(std::string_view, StringId, const FieldLabels&) {
        skipReadOnly();
    }

    void FieldSetter::visitEntity(std::string_view, Entity& value, const FieldLabels& labels) {
        assign(value, labels);
    }

    void FieldSetter::visitAsset(std::string_view, StringId, ResourceId& id, ResourceSlotId& handle, const FieldLabels&) {
        if (m_target == m_index && m_isAssetWrite) {
            const ResourceId* value = std::get_if<ResourceId>(m_value);
            if (value != nullptr) {
                m_oldValue = id;
                m_changed = id != *value;
                id = *value;
                handle = m_assetHandle;
                m_applied = true;
            }
        }
        m_index++;
    }

    void FieldSetter::visitBulk(std::string_view, std::size_t, const FieldLabels&) {
        skipReadOnly();
    }
}
