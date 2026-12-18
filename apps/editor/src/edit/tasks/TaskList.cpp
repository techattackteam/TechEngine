#include <edit/tasks/TaskList.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace TechEngine {
    TaskList::TaskList(BackgroundTasks& board) : m_board(&board) {
    }

    void TaskList::update(const double now) {
        for (const ListedTask& listed: m_tasks) {
            const bool expired = closesItself(listed.task) && listed.endShown && now >= listed.endShownAt + DONE_TOAST_SECONDS;
            if (expired) {
                m_board->remove(listed.task.id);
            }
        }

        m_board->copy(m_copied);

        // One pass is enough because the board lists oldest first and only ever appends: every listed task is either
        // the next copied one or gone from the board.
        std::size_t kept = 0;
        std::size_t copiedIndex = 0;
        for (std::size_t i = 0; i < m_tasks.size(); i++) {
            const bool onBoard = copiedIndex < m_copied.size() && m_copied[copiedIndex].id == m_tasks[i].task.id;
            if (!onBoard) {
                continue;
            }
            if (kept != i) {
                m_tasks[kept] = std::move(m_tasks[i]);
            }
            ListedTask& listed = m_tasks[kept];
            const bool endsNow = !listed.task.hasEnded() && m_copied[copiedIndex].hasEnded();
            listed.task = m_copied[copiedIndex];
            if (endsNow) {
                listed.endedAt = now;
            }
            kept++;
            copiedIndex++;
        }

        m_tasks.erase(m_tasks.begin() + static_cast<std::ptrdiff_t>(kept), m_tasks.end());
        for (; copiedIndex < m_copied.size(); copiedIndex++) {
            ListedTask added;
            added.task = m_copied[copiedIndex];
            added.startedAt = now;
            added.endedAt = now;
            m_tasks.push_back(std::move(added));
        }

        for (std::size_t i = 0; i < getToastCount(); i++) {
            ListedTask& listed = m_tasks[i];
            if (listed.task.hasEnded() && !listed.endShown) {
                listed.endShown = true;
                listed.endShownAt = now;
            }
        }
    }

    void TaskList::dismiss(const std::uint64_t id) {
        std::erase_if(m_tasks, [id](const ListedTask& listed) {
            return listed.task.id == id && listed.task.hasEnded();
        });
        m_board->remove(id);
    }

    void TaskList::cancel(const std::uint64_t id) {
        m_board->cancel(id);
    }

    std::size_t TaskList::getCount() const {
        return m_tasks.size();
    }

    const ListedTask& TaskList::get(const std::size_t index) const {
        return m_tasks[index];
    }

    std::size_t TaskList::getToastCount() const {
        return std::min(m_tasks.size(), TOAST_CAPACITY);
    }

    std::size_t TaskList::getMoreCount() const {
        return m_tasks.size() > TOAST_CAPACITY ? m_tasks.size() - TOAST_CAPACITY : 0;
    }

    double TaskList::getElapsedSeconds(const std::size_t index, const double now) const {
        const ListedTask& listed = m_tasks[index];
        const double end = listed.task.hasEnded() ? listed.endedAt : now;
        return std::max(end - listed.startedAt, 0.0);
    }

    bool TaskList::getNextChange(const double now, double& seconds) const {
        bool changes = false;
        double soonest = 0.0;
        for (const ListedTask& listed: m_tasks) {
            double untilChange = 0.0;
            if (!listed.task.hasEnded()) {
                untilChange = 1.0 - std::fmod(std::max(now - listed.startedAt, 0.0), 1.0);
            } else if (closesItself(listed.task) && listed.endShown) {
                untilChange = std::max(listed.endShownAt + DONE_TOAST_SECONDS - now, 0.0);
            } else {
                continue;
            }
            if (!changes || untilChange < soonest) {
                soonest = untilChange;
            }
            changes = true;
        }
        if (changes) {
            seconds = soonest;
        }
        return changes;
    }

    bool TaskList::closesItself(const BackgroundTask& task) const {
        return task.state == TaskState::Succeeded || task.state == TaskState::Cancelled;
    }
}
