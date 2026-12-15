#include <TechEngine/core/jobs/JobSystem.hpp>

#include <edit/tasks/BackgroundTasks.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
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

TEST_CASE("a task goes from running to done, or to failed with its error", "[editor][edit][tasks]") {
    TaskBoardFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.tasks.report(id, "Encoding wall_normal (12 of 69)", 0.6f);

    SECTION("done fills the bar and keeps the last step") {
        fixture.tasks.finish(id, {});

        const std::vector<BackgroundTask> listed = fixture.copy();
        REQUIRE(listed.size() == 1);
        CHECK(listed[0].state == TaskState::Done);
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
    CHECK(fixture.copy()[0].state == TaskState::Done);
}
