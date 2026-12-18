#include <assets/import/ImportProgress.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace TechEngine {
    ImportProgress::ImportProgress(const std::size_t stepCount, std::function<bool(std::string line, float fraction)> report) : m_report(std::move(report)), m_itemCounts(stepCount, 0) {
    }

    void ImportProgress::setItemCount(const std::size_t step, const std::size_t count) {
        if (step < m_itemCounts.size()) {
            m_itemCounts[step] = count;
        }
    }

    bool ImportProgress::reportItem(const std::size_t step, const std::string_view verb, const std::string_view name, const std::size_t index) const {
        if (!m_report || step >= m_itemCounts.size()) {
            return true;
        }
        const std::size_t count = std::max(m_itemCounts[step], index + 1);
        const float stepFraction = static_cast<float>(index) / static_cast<float>(count);
        const float fraction = (static_cast<float>(step) + stepFraction) / static_cast<float>(m_itemCounts.size());
        return m_report(std::format("{} {} ({} of {})", verb, name, index + 1, count), fraction);
    }

    bool ImportProgress::reportStep(const std::size_t step, const std::string_view verb, const std::string_view name, const float stepFraction) const {
        if (!m_report || step >= m_itemCounts.size()) {
            return true;
        }
        const float fraction = (static_cast<float>(step) + std::clamp(stepFraction, 0.0f, 1.0f)) / static_cast<float>(m_itemCounts.size());
        return m_report(std::format("{} {}", verb, name), fraction);
    }
}
