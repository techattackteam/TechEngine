#include <scene/BoolFieldFinder.hpp>

namespace TechEngine {
    BoolFieldFinder::BoolFieldFinder(const bool* target) : m_target(target) {
    }

    bool BoolFieldFinder::wasFound() const {
        return m_wasFound;
    }

    std::uint32_t BoolFieldFinder::getIndex() const {
        return m_foundIndex;
    }

    void BoolFieldFinder::visitBool(std::string_view, bool& value, const FieldLabels&) {
        if (m_target && value == *m_target) {
            m_wasFound = true;
            m_foundIndex = m_index;
        }
        m_index++;
    }

    void BoolFieldFinder::visitInt8(std::string_view, std::int8_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitUInt8(std::string_view, std::uint8_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitInt16(std::string_view, std::int16_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitUInt16(std::string_view, std::uint16_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitInt32(std::string_view, std::int32_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitUInt32(std::string_view, std::uint32_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitInt64(std::string_view, std::int64_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitUInt64(std::string_view, std::uint64_t&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitFloat(std::string_view, float&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitDouble(std::string_view, double&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitVec3(std::string_view, Vec3&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitString(std::string_view, std::string&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitStringId(std::string_view, StringId, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitEntity(std::string_view, Entity, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitAsset(std::string_view, StringId, ResourceId&, ResourceSlotId&, const FieldLabels&) {
        m_index++;
    }

    void BoolFieldFinder::visitBulk(std::string_view, std::size_t, const FieldLabels&) {
        m_index++;
    }
}
