#include <edit/tasks/BackgroundTasks.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
#include <span>
#include <utility>

namespace TechEngine {
    bool BackgroundTask::hasEnded() const {
        return state == TaskState::Succeeded || state == TaskState::Failed || state == TaskState::Cancelled;
    }

    BackgroundTasks::BackgroundTasks(JobSystem& jobs, std::function<void()> wakeMain) : m_jobs(&jobs), m_wakeMain(std::move(wakeMain)) {
    }

    std::uint64_t BackgroundTasks::start(std::string title, std::function<void(std::uint64_t id)> job) {
        std::uint64_t id = 0;
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            id = m_nextId++;
            BackgroundTask task;
            task.id = id;
            task.title = std::move(title);
            m_tasks.push_back(std::move(task));
            wake = !m_wakePending.exchange(true);
        }
        if (wake) {
            m_wakeMain();
        }

        Task task = [id, job = std::move(job)] {
            job(id);
        };
        const BatchId batch = m_jobs->submit(std::span<Task>{&task, 1});
        bool wakeForEnd = false;
        {
            const std::lock_guard lock(m_mutex);
            BackgroundTask* started = find(id);
            if (started != nullptr) {
                started->batch = batch;
                moveTo(*started, TaskState::Running);
                if (started->finishHeld) {
                    started->finishHeld = false;
                    wakeForEnd = endTask(*started, started->error);
                }
            }
        }
        if (wakeForEnd) {
            m_wakeMain();
        }
        return id;
    }

    bool BackgroundTasks::report(const std::uint64_t id, std::string step, const float fraction) {
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            BackgroundTask* task = find(id);
            if (task == nullptr || task->hasEnded() || task->finishHeld || task->state == TaskState::Cancelling) {
                return false;
            }
            task->step = std::move(step);
            task->fraction = std::clamp(fraction, 0.0f, 1.0f);
            wake = !m_wakePending.exchange(true);
        }
        if (wake) {
            m_wakeMain();
        }
        return true;
    }

    void BackgroundTasks::finish(const std::uint64_t id, const std::error_code error) {
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            BackgroundTask* task = find(id);
            if (task == nullptr) {
                return;
            }
            wake = endTask(*task, error);
        }
        if (wake) {
            m_wakeMain();
        }
    }

    void BackgroundTasks::cancel(const std::uint64_t id) {
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            BackgroundTask* task = find(id);
            if (task == nullptr) {
                return;
            }
            const bool moved = moveTo(*task, TaskState::Cancelling);
            wake = moved && !m_wakePending.exchange(true);
        }
        if (wake) {
            m_wakeMain();
        }
    }

    void BackgroundTasks::cancelAll() {
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            bool moved = false;
            for (BackgroundTask& task: m_tasks) {
                moved |= moveTo(task, TaskState::Cancelling);
            }
            wake = moved && !m_wakePending.exchange(true);
        }
        if (wake) {
            m_wakeMain();
        }
    }

    void BackgroundTasks::copy(std::vector<BackgroundTask>& out) {
        const std::lock_guard lock(m_mutex);
        out = m_tasks;
        m_wakePending = false;
    }

    void BackgroundTasks::remove(const std::uint64_t id) {
        BatchId batch;
        {
            const std::lock_guard lock(m_mutex);
            const BackgroundTask* task = find(id);
            if (task == nullptr || !task->hasEnded()) {
                return;
            }
            batch = task->batch;
        }
        // finish() is not the job's last instruction, and waitForAll() never sees a batch whose entry is gone. The wait
        // runs outside the lock, because the job's tail may still call report(), which takes it.
        m_jobs->wait(batch);
        const std::lock_guard lock(m_mutex);
        std::erase_if(m_tasks, [id](const BackgroundTask& task) {
            return task.id == id;
        });
    }

    bool BackgroundTasks::isRunning() const {
        const std::lock_guard lock(m_mutex);
        return std::ranges::any_of(m_tasks, [](const BackgroundTask& task) {
            return !task.hasEnded();
        });
    }

    void BackgroundTasks::waitForAll() {
        std::vector<BatchId> batches;
        {
            const std::lock_guard lock(m_mutex);
            for (const BackgroundTask& task: m_tasks) {
                batches.push_back(task.batch);
            }
        }
        for (const BatchId batch: batches) {
            m_jobs->wait(batch);
        }
    }

    BackgroundTask* BackgroundTasks::find(const std::uint64_t id) {
        const auto found = std::ranges::find(m_tasks, id, &BackgroundTask::id);
        return found == m_tasks.end() ? nullptr : &*found;
    }

    bool BackgroundTasks::endTask(BackgroundTask& task, const std::error_code error) {
        if (task.state == TaskState::Submitting) {
            if (!task.finishHeld) {
                task.finishHeld = true;
                task.error = error;
            }
            return false;
        }

        const bool cancelled = task.state == TaskState::Cancelling && error == ProjectError::ImportCancelled;
        const TaskState failedOrSucceeded = error ? TaskState::Failed : TaskState::Succeeded;
        const TaskState next = cancelled ? TaskState::Cancelled : failedOrSucceeded;
        const bool moved = moveTo(task, next);
        if (!moved) {
            return false;
        }
        if (error) {
            task.error = error;
        } else {
            task.fraction = 1.0f;
        }
        return !m_wakePending.exchange(true);
    }

    bool BackgroundTasks::moveTo(BackgroundTask& task, const TaskState next) const {
        if (task.state == TaskState::Submitting && next == TaskState::Running) {
            task.state = next;
            return true;
        }
        if (task.state == TaskState::Running && (next == TaskState::Succeeded || next == TaskState::Failed)) {
            task.state = next;
            return true;
        }
        if (task.state == TaskState::Cancelling && (next == TaskState::Cancelled || next == TaskState::Succeeded || next == TaskState::Failed)) {
            task.state = next;
            return true;
        }
        if (task.state == TaskState::Running && next == TaskState::Cancelling) {
            task.state = next;
            return true;
        }
        return false;
    }
}
