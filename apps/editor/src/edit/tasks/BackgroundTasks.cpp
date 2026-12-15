#include <edit/tasks/BackgroundTasks.hpp>

#include <algorithm>
#include <span>
#include <utility>

namespace TechEngine {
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
        const std::lock_guard lock(m_mutex);
        BackgroundTask* started = find(id);
        if (started != nullptr) {
            started->batch = batch;
        }
        return id;
    }

    void BackgroundTasks::report(const std::uint64_t id, std::string step, const float fraction) {
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            BackgroundTask* task = find(id);
            if (task == nullptr || task->state != TaskState::Running) {
                return;
            }
            task->step = std::move(step);
            task->fraction = std::clamp(fraction, 0.0f, 1.0f);
            wake = !m_wakePending.exchange(true);
        }
        if (wake) {
            m_wakeMain();
        }
    }

    void BackgroundTasks::finish(const std::uint64_t id, const std::error_code error) {
        bool wake = false;
        {
            const std::lock_guard lock(m_mutex);
            BackgroundTask* task = find(id);
            if (task == nullptr || task->state != TaskState::Running) {
                return;
            }
            if (error) {
                task->state = TaskState::Failed;
                task->error = error;
            } else {
                task->state = TaskState::Done;
                task->fraction = 1.0f;
            }
            wake = !m_wakePending.exchange(true);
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
            if (task == nullptr || task->state == TaskState::Running) {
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
            return task.state == TaskState::Running;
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
}
