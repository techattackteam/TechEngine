#pragma once

namespace TechEngine {
    struct ListedTask;

    // The task's title and elapsed time, its step line or its end, and its bar. True when the dismiss button of a failed
    // task was clicked.
    bool drawTaskProgress(const ListedTask& listed, double elapsedSeconds);
}
