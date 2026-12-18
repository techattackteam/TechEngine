#include <TechEngine/core/jobs/JobSystem.hpp>

#include <edit/tasks/BackgroundTasks.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

using TechEngine::BackgroundTask;
using TechEngine::BackgroundTasks;
using TechEngine::TaskState;

class TaskBoardFixture {
public:
    TechEngine::JobSystem jobs{1};
    std::atomic<std::size_t> wakes = 0;
    BackgroundTasks tasks{jobs, [this] {
                              wakes++;
                          }};

    // A task whose job ends at once and leaves the task running, so the test reports and finishes it itself.
    std::uint64_t startIdle(std::string title) {
        const std::uint64_t id = tasks.start(std::move(title), [](std::uint64_t) {
        });
        tasks.waitForAll();
        return id;
    }

    std::vector<BackgroundTask> copy() {
        std::vector<BackgroundTask> out;
        tasks.copy(out);
        return out;
    }
};

TEST_CASE("a task starts running with its title, an empty step and an empty bar", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;

    const std::uint64_t id = fixture.startIdle("Creating Sponza");

    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].id == id);
    CHECK(listed[0].title == "Creating Sponza");
    CHECK(listed[0].batch.valid());
    CHECK(listed[0].step.empty());
    CHECK(listed[0].fraction == 0.0f);
    CHECK(listed[0].state == TaskState::Running);
    CHECK_FALSE(listed[0].error);
    CHECK(fixture.tasks.isRunning());
}

TEST_CASE("a task is submitting while start() registers it, and running once start() returns", "[editor][edit][tasks]") {
    TechEngine::JobSystem jobs{1};
    BackgroundTasks* board = nullptr;
    std::vector<BackgroundTask> seenAtRegistration;
    bool runningAtRegistration = false;
    // The registration's wake runs on start()'s own thread, between the registration and the submit. The job is empty,
    // so nothing else wakes main and the callback runs once.
    BackgroundTasks tasks{jobs, [&board, &seenAtRegistration, &runningAtRegistration] {
                              board->copy(seenAtRegistration);
                              runningAtRegistration = board->isRunning();
                              board->remove(seenAtRegistration.at(0).id);
                          }};
    board = &tasks;

    const std::uint64_t id = tasks.start("Creating Sponza", [](std::uint64_t) {
    });

    REQUIRE(seenAtRegistration.size() == 1);
    CHECK(seenAtRegistration[0].id == id);
    CHECK(seenAtRegistration[0].state == TaskState::Submitting);
    CHECK_FALSE(seenAtRegistration[0].batch.valid());
    CHECK(runningAtRegistration);

    std::vector<BackgroundTask> listed;
    tasks.copy(listed);
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].id == id);
    CHECK(listed[0].state == TaskState::Running);
    CHECK(listed[0].batch.valid());
    tasks.waitForAll();
}

TEST_CASE("a job that finishes before start() stores its batch is still waited on", "[editor][edit][tasks][race]") {
    // Whether the job's finish() reaches the board before start() stores the batch is the scheduler's choice, so the
    // case repeats. A removal that erases the task before its job returns is the defect.
    for (int round = 0; round < 200; round++) {
        std::atomic<bool> jobReturned = false;
        std::atomic<bool> startReturned = false;
        TaskBoardFixture fixture;
        {
            std::jthread starter([&fixture, &jobReturned, &startReturned] {
                fixture.tasks.start("Creating Sponza", [&fixture, &jobReturned](const std::uint64_t taskId) {
                    fixture.tasks.finish(taskId, {});
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    jobReturned = true;
                });
                startReturned = true;
            });

            std::vector<BackgroundTask> listed;
            while (listed.empty()) {
                fixture.tasks.copy(listed);
            }
            const std::uint64_t id = listed[0].id;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!listed.empty() && std::chrono::steady_clock::now() < deadline) {
                fixture.tasks.remove(id);
                fixture.tasks.copy(listed);
            }
            REQUIRE(listed.empty());
            CHECK(jobReturned.load());
        }
        CHECK(startReturned.load());
        while (!jobReturned.load()) {
            std::this_thread::yield();
        }
    }
}

TEST_CASE("a task goes from running to succeeded, or to failed with its error", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.tasks.report(id, "Encoding wall_normal (12 of 69)", 0.6f);

    SECTION("succeeded fills the bar and keeps the last step") {
        fixture.tasks.finish(id, {});

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Succeeded);
        CHECK(listed[0].fraction == 1.0f);
        CHECK(listed[0].step == "Encoding wall_normal (12 of 69)");
        CHECK_FALSE(listed[0].error);
        CHECK_FALSE(fixture.tasks.isRunning());
    }

    SECTION("failed keeps the bar where it stopped and holds the error") {
        fixture.tasks.finish(id, TechEngine::ProjectError::SourceUnreadable);

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Failed);
        CHECK(listed[0].fraction == 0.6f);
        CHECK(listed[0].error == std::error_code{TechEngine::ProjectError::SourceUnreadable});
        CHECK_FALSE(fixture.tasks.isRunning());
    }

    SECTION("an ended task takes no later report or second end") {
        fixture.tasks.finish(id, TechEngine::ProjectError::SourceUnreadable);
        fixture.tasks.report(id, "Writing Sponza.temodel (9 of 9)", 0.9f);
        fixture.tasks.finish(id, {});

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Failed);
        CHECK(listed[0].step == "Encoding wall_normal (12 of 69)");
        CHECK(listed[0].fraction == 0.6f);
    }

    SECTION("a succeeded task refuses a later failure, and wakes nobody for it") {
        fixture.tasks.finish(id, {});
        fixture.copy();
        const std::size_t wakesBefore = fixture.wakes.load();

        fixture.tasks.finish(id, TechEngine::ProjectError::SourceUnreadable);

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Succeeded);
        CHECK_FALSE(listed[0].error);
        CHECK(listed[0].fraction == 1.0f);
        CHECK(fixture.wakes.load() == wakesBefore);
    }
}

TEST_CASE("a report sets the step and clamps the fraction to the bar", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sky");

    fixture.tasks.report(id, "Decoding Sky.hdr", -0.5f);
    CHECK(fixture.copy()[0].fraction == 0.0f);
    fixture.tasks.report(id, "Encoding Sky.hdr", 1.5f);
    CHECK(fixture.copy()[0].fraction == 1.0f);
    CHECK(fixture.copy()[0].step == "Encoding Sky.hdr");
    CHECK(fixture.copy()[0].state == TaskState::Running);
}

TEST_CASE("a report or an end for an id the board does not hold changes nothing and wakes nobody", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.copy();
    const std::size_t wakesBefore = fixture.wakes.load();

    fixture.tasks.report(id + 1, "Reading Other.gltf", 0.5f);
    fixture.tasks.finish(id + 1, {});

    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].step.empty());
    CHECK(listed[0].state == TaskState::Running);
    CHECK(fixture.wakes.load() == wakesBefore);
}

TEST_CASE("two reports before a copy wake main once, and the first change after the copy wakes it again", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    CHECK(fixture.wakes.load() == 1);

    fixture.tasks.report(id, "Reading Sponza.gltf", 0.0f);
    fixture.tasks.report(id, "Reading Sponza.gltf", 0.1f);
    CHECK(fixture.wakes.load() == 1);

    fixture.copy();
    fixture.tasks.report(id, "Baking Arch (1 of 3)", 0.25f);
    fixture.tasks.report(id, "Baking Arch (2 of 3)", 0.3f);
    CHECK(fixture.wakes.load() == 2);

    fixture.copy();
    fixture.tasks.finish(id, {});
    CHECK(fixture.wakes.load() == 3);

    SECTION("a copy with nothing new wakes nothing") {
        fixture.copy();
        fixture.copy();
        CHECK(fixture.wakes.load() == 3);
    }
}

TEST_CASE("reports from many threads before a copy wake main once", "[editor][edit][tasks][race]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.copy();

    {
        std::vector<std::jthread> reporters;
        for (int thread = 0; thread < 4; thread++) {
            reporters.emplace_back([&fixture, id] {
                for (int i = 0; i < 100; i++) {
                    fixture.tasks.report(id, "Encoding", 0.5f);
                }
            });
        }
    }

    CHECK(fixture.wakes.load() == 2);
}

TEST_CASE("the board lists tasks oldest first, and runs while any of them runs", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t first = fixture.startIdle("Creating Sponza");
    const std::uint64_t second = fixture.startIdle("Creating Sky");

    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 2);
    CHECK(listed[0].id == first);
    CHECK(listed[1].id == second);
    CHECK(first != second);

    fixture.tasks.finish(second, TechEngine::ProjectError::SourceUnreadable);
    CHECK(fixture.tasks.isRunning());
    fixture.tasks.finish(first, {});
    CHECK_FALSE(fixture.tasks.isRunning());
}

TEST_CASE("main removes an ended task and wakes nobody, and a running task stays", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t done = fixture.startIdle("Creating Sponza");
    const std::uint64_t failed = fixture.startIdle("Creating Sky");
    const std::uint64_t running = fixture.startIdle("Creating Arch");
    fixture.tasks.finish(done, {});
    fixture.tasks.finish(failed, TechEngine::ProjectError::SourceUnreadable);
    fixture.copy();
    const std::size_t wakesBefore = fixture.wakes.load();

    fixture.tasks.remove(done);
    fixture.tasks.remove(failed);
    fixture.tasks.remove(running);
    fixture.tasks.remove(running + 1);

    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].id == running);
    CHECK(listed[0].state == TaskState::Running);
    CHECK(fixture.tasks.isRunning());
    CHECK(fixture.wakes.load() == wakesBefore);

    SECTION("a removed task takes no later report or end") {
        fixture.tasks.report(done, "Writing Sponza.temodel (9 of 9)", 0.9f);
        fixture.tasks.finish(done, {});

        CHECK(fixture.copy().size() == 1);
        CHECK(fixture.wakes.load() == wakesBefore);
    }
}

TEST_CASE("a job runs on a worker with its task's id, and waitForAll returns once every job has", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    std::atomic<std::uint64_t> seenId = 0;
    std::atomic<bool> released = false;

    const std::uint64_t id = fixture.tasks.start("Creating Sponza", [&fixture, &seenId, &released](const std::uint64_t taskId) {
        while (!released.load()) {
            std::this_thread::yield();
        }
        seenId = taskId;
        fixture.tasks.finish(taskId, {});
    });
    CHECK(fixture.tasks.isRunning());

    released = true;
    fixture.tasks.waitForAll();

    CHECK(seenId.load() == id);
    CHECK_FALSE(fixture.tasks.isRunning());
    CHECK(fixture.copy()[0].state == TaskState::Succeeded);
}

TEST_CASE("a cancel moves a running task to cancelling, and its next report returns false and changes nothing", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    CHECK(fixture.tasks.report(id, "Baking Arch (1 of 3)", 0.25f));

    fixture.tasks.cancel(id);

    CHECK_FALSE(fixture.tasks.report(id, "Baking Arch (2 of 3)", 0.3f));
    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].state == TaskState::Cancelling);
    CHECK(listed[0].step == "Baking Arch (1 of 3)");
    CHECK(listed[0].fraction == 0.25f);
    CHECK(fixture.tasks.isRunning());

    SECTION("a cancelling task cannot be removed") {
        fixture.tasks.remove(id);

        CHECK(fixture.copy().size() == 1);
    }
}

TEST_CASE("a cancelling task ends as cancelled, or as succeeded or failed when its job never saw the cancel", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.tasks.cancel(id);

    SECTION("a job that stopped ends it as cancelled") {
        fixture.tasks.finish(id, TechEngine::ProjectError::ImportCancelled);

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Cancelled);
        CHECK_FALSE(fixture.tasks.isRunning());
    }

    SECTION("a cancel after the last report ends as succeeded, with a full bar") {
        fixture.tasks.finish(id, {});

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Succeeded);
        CHECK(listed[0].fraction == 1.0f);
    }

    SECTION("a job that failed for another reason ends as failed, with its error") {
        fixture.tasks.finish(id, TechEngine::ProjectError::SourceUnreadable);

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Failed);
        CHECK(listed[0].error == std::error_code{TechEngine::ProjectError::SourceUnreadable});
    }

    SECTION("a cancelled task can be removed, and refuses a second end") {
        fixture.tasks.finish(id, TechEngine::ProjectError::ImportCancelled);
        fixture.tasks.finish(id, {});
        CHECK(fixture.copy()[0].state == TaskState::Cancelled);

        fixture.tasks.remove(id);

        CHECK(fixture.copy().empty());
    }
}

TEST_CASE("a cancel changes nothing on a submitting or ended task, or on an id the board does not hold", "[editor][edit][tasks]") {
    SECTION("submitting") {
        TechEngine::JobSystem jobs{1};
        BackgroundTasks* board = nullptr;
        std::vector<BackgroundTask> seenAtRegistration;
        // The registration's wake runs on start()'s own thread, while the task is still submitting.
        BackgroundTasks tasks{jobs, [&board, &seenAtRegistration] {
                                  board->copy(seenAtRegistration);
                                  board->cancel(seenAtRegistration.at(0).id);
                              }};
        board = &tasks;

        tasks.start("Creating Sponza", [](std::uint64_t) {
        });

        std::vector<BackgroundTask> listed;
        tasks.copy(listed);
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Running);
        tasks.waitForAll();
    }

    SECTION("ended, or not on the board") {
        TaskBoardFixture fixture;
        const std::uint64_t id = fixture.startIdle("Creating Sponza");
        fixture.tasks.finish(id, {});

        fixture.tasks.cancel(id);
        fixture.tasks.cancel(id + 1);

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Succeeded);
    }
}

TEST_CASE("cancelAll cancels every running task and leaves ended ones as they are", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t first = fixture.startIdle("Creating Sponza");
    const std::uint64_t ended = fixture.startIdle("Creating Sky");
    const std::uint64_t last = fixture.startIdle("Creating Arch");
    fixture.tasks.finish(ended, TechEngine::ProjectError::SourceUnreadable);

    fixture.tasks.cancelAll();

    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 3);
    CHECK(listed[0].id == first);
    CHECK(listed[0].state == TaskState::Cancelling);
    CHECK(listed[1].state == TaskState::Failed);
    CHECK(listed[2].id == last);
    CHECK(listed[2].state == TaskState::Cancelling);
}

TEST_CASE("cancelAll stops a job that reports until it is told to stop, so the wait after it returns", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    std::atomic<bool> reporting = false;
    // A 5 second deadline turns a cancel that never arrives into a failed check rather than a hung test.
    const std::uint64_t id = fixture.tasks.start("Creating Sponza", [&fixture, &reporting](const std::uint64_t taskId) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        bool goesOn = true;
        while (goesOn && std::chrono::steady_clock::now() < deadline) {
            goesOn = fixture.tasks.report(taskId, "Encoding wall_normal (12 of 69)", 0.6f);
            reporting = true;
            std::this_thread::yield();
        }
        fixture.tasks.finish(taskId, goesOn ? std::error_code{} : std::error_code{TechEngine::ProjectError::ImportCancelled});
    });
    while (!reporting.load()) {
        std::this_thread::yield();
    }

    fixture.tasks.cancelAll();
    fixture.tasks.waitForAll();

    const std::vector<BackgroundTask> listed = fixture.copy();
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].id == id);
    CHECK(listed[0].state == TaskState::Cancelled);
}
