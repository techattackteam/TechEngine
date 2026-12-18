#pragma once

#include <edit/tasks/BackgroundTasks.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace TechEngine {
    struct ListedTask {
        BackgroundTask task;
        // Main's frame time of the first update that listed the task, and of the first that saw it end. The job may
        // have started or ended up to one frame earlier.
        double startedAt = 0.0;
        double endedAt = 0.0;
        bool endShown = false;
        // Main's frame time of the first update that gave the ended task a toast.
        double endShownAt = 0.0;
    };

    class TaskList {
    private:
        BackgroundTasks* m_board = nullptr;
        std::vector<ListedTask> m_tasks;
        // Only update() uses it. A member rather than a local, so the board's copy keeps its capacity between frames.
        std::vector<BackgroundTask> m_copied;

    public:
        static constexpr std::size_t TOAST_CAPACITY = 3;
        static constexpr double DONE_TOAST_SECONDS = 3.0;

        explicit TaskList(BackgroundTasks& board);

        // Main thread, once per frame, with that frame's time. Removes from the board every succeeded or cancelled task
        // whose toast has shown its end for DONE_TOAST_SECONDS, copies the board, and records the end of each ended task
        // that now holds a toast for the first time.
        void update(double now);

        // Main thread. Removes an ended task from the list and the board. A running one stays.
        void dismiss(std::uint64_t id);

        // Main thread. Asks the board to cancel a running task; the list shows it as cancelling from the next update.
        void cancel(std::uint64_t id);

        std::size_t getCount() const;

        // Oldest first. The first getToastCount() tasks have a toast.
        const ListedTask& get(std::size_t index) const;

        std::size_t getToastCount() const;

        // The tasks without a toast, which the "+N more" line counts.
        std::size_t getMoreCount() const;

        // Stops at the task's end.
        double getElapsedSeconds(std::size_t index, double now) const;

        // False when no toast or row changes on its own. Otherwise seconds is how long until the next change: the first
        // done toast closing, or a running task's elapsed time reaching its next whole second.
        bool getNextChange(double now, double& seconds) const;

    private:
        // A succeeded or cancelled task's toast closes DONE_TOAST_SECONDS after it shows the end; a failed one waits to be
        // dismissed.
        bool closesItself(const BackgroundTask& task) const;
    };
}
