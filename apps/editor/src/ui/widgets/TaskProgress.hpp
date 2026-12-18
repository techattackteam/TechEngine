#pragma once

#include <cstdint>

namespace TechEngine {
    struct ListedTask;

    enum class TaskAction : std::uint8_t {
        None,
        Dismiss,
        Cancel,
    };

    // The task's title and elapsed time, its step line or its end, and its bar. Returns the button that was clicked: the
    // dismiss button of a failed task, or the cancel button of a running one.
    TaskAction drawTaskProgress(const ListedTask& listed, double elapsedSeconds);
}
