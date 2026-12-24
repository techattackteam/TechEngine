#pragma once

#include <cstddef>
#include <cstdint>

namespace TechEngine {
    // One undo step: a run of the session's records.
    struct EditTransaction {
        std::size_t firstRecord = 0;
        std::size_t recordCount = 0;
        std::uint64_t gesture = 0;
    };
}
