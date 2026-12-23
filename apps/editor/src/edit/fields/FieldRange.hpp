#pragma once

#include <limits>

namespace TechEngine {
    // A float outside T's range would make the conversion undefined, so the bound saturates at T's limits first.
    template<typename T>
    T toRangeBound(const float bound) {
        const double widened = bound;
        if (widened <= static_cast<double>(std::numeric_limits<T>::lowest())) {
            return std::numeric_limits<T>::lowest();
        }
        if (widened >= static_cast<double>(std::numeric_limits<T>::max())) {
            return std::numeric_limits<T>::max();
        }
        return static_cast<T>(widened);
    }
}
