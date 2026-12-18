#pragma once

#include <TechEngine/core/jobs/JobSystem.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace TechEngine {
    enum class TaskState : std::uint8_t {
        Submitting,
        Running,
        Cancelling,
        Succeeded,
        Failed,
        Cancelled,
    };

    struct BackgroundTask {
        std::uint64_t id = 0;
        std::string title;
        BatchId batch;
        std::string step;
        float fraction = 0.0f;
        TaskState state = TaskState::Submitting;
        // Set only when the task failed, or while a held finish() waits for start() to store the batch.
        std::error_code error;
        // A finish() that arrived while the task was Submitting, applied by start() once it stores the batch.
        bool finishHeld = false;

        bool hasEnded() const;
    };

    class BackgroundTasks {
    private:
        JobSystem* m_jobs = nullptr;
        std::function<void()> m_wakeMain;
        mutable std::mutex m_mutex;
        std::vector<BackgroundTask> m_tasks;
        std::uint64_t m_nextId = 1;
        std::atomic<bool> m_wakePending = false;

    public:
        BackgroundTasks(JobSystem& jobs, std::function<void()> wakeMain);

        BackgroundTasks(const BackgroundTasks&) = delete;

        BackgroundTasks& operator=(const BackgroundTasks&) = delete;

        // Registers a submitting task, runs job on a worker with the task's id, and returns once the task holds its batch
        // and runs. The job must end the task with finish(), and everything it touches must outlive waitForAll().
        std::uint64_t start(std::string title, std::function<void(std::uint64_t id)> job);

        // Any thread. A fraction outside [0, 1] is clamped. True while the task goes on; false, with nothing changed, once
        // it is cancelling, has ended or holds an end, so the job stops at its next report.
        bool report(std::uint64_t id, std::string step, float fraction);

        // Any thread. An empty error ends the task as succeeded, with a full bar. A cancelling task that ends with
        // ProjectError::ImportCancelled ends as cancelled.
        void finish(std::uint64_t id, std::error_code error);

        // Main thread. Asks a running task's job to stop at its next report. Any other task, or an id the board does not
        // hold, changes nothing.
        void cancel(std::uint64_t id);

        // Main thread. Cancels every running task.
        void cancelAll();

        // Main thread. Replaces out with every task, oldest first, and lets the next change wake main again.
        void copy(std::vector<BackgroundTask>& out);

        // Main thread. Waits for an ended task's job to return, then removes the task and wakes nobody. A task that has not
        // ended, or an id the board does not hold, changes nothing.
        void remove(std::uint64_t id);

        // True while any task has not ended.
        bool isRunning() const;

        // Never while a thread may still call start().
        void waitForAll();

    private:
        // Called with m_mutex held. Returns null for an id the board does not hold.
        BackgroundTask* find(std::uint64_t id);

        // Called with m_mutex held. Holds the end on a submitting task, or ends the task; a second end changes nothing.
        // True when the caller must wake main after releasing the lock.
        bool endTask(BackgroundTask& task, std::error_code error);

        // Called with m_mutex held. Moves the task to next and returns true, or returns false and changes nothing when
        // the move is not legal from the task's state.
        bool moveTo(BackgroundTask& task, TaskState next) const;
    };
}
