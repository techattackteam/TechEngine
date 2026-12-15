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
        Running,
        Done,
        Failed,
    };

    struct BackgroundTask {
        std::uint64_t id = 0;
        std::string title;
        BatchId batch;
        std::string step;
        float fraction = 0.0f;
        TaskState state = TaskState::Running;
        // Set only when the task failed.
        std::error_code error;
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

        // Registers a running task, then runs job on a worker with the task's id. The job must end the task with finish(),
        // and everything it touches must outlive waitForAll().
        std::uint64_t start(std::string title, std::function<void(std::uint64_t id)> job);

        // Any thread. A fraction outside [0, 1] is clamped.
        void report(std::uint64_t id, std::string step, float fraction);

        // Any thread. An empty error ends the task as done, with a full bar.
        void finish(std::uint64_t id, std::error_code error);

        // Main thread. Replaces out with every task, oldest first, and lets the next change wake main again.
        void copy(std::vector<BackgroundTask>& out);

        // Main thread. Waits for an ended task's job to return, then removes the task and wakes nobody. A running task, or
        // an id the board does not hold, changes nothing.
        void remove(std::uint64_t id);

        bool isRunning() const;

        // Never while a thread may still call start().
        void waitForAll();

    private:
        // Called with m_mutex held. Returns null for an id the board does not hold.
        BackgroundTask* find(std::uint64_t id);
    };
}
