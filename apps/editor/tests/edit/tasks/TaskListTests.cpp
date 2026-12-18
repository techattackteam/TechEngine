#include <TechEngine/core/jobs/JobSystem.hpp>

#include <edit/tasks/BackgroundTasks.hpp>
#include <edit/tasks/TaskList.hpp>
#include <project/ProjectError.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using TechEngine::BackgroundTask;
using TechEngine::BackgroundTasks;
using TechEngine::TaskList;
using TechEngine::TaskState;

class TaskListFixture {
public:
    TechEngine::JobSystem jobs{1};
    BackgroundTasks board{jobs, [] {
                          }};
    TaskList list{board};

    // A task whose job ends at once and leaves the task running, so the test ends it itself.
    std::uint64_t startIdle(std::string title) {
        const std::uint64_t id = board.start(std::move(title), [](std::uint64_t) {
        });
        board.waitForAll();
        return id;
    }

    std::vector<std::uint64_t> startIdleTasks(const std::size_t count) {
        std::vector<std::uint64_t> ids;
        for (std::size_t i = 0; i < count; i++) {
            ids.push_back(startIdle("Creating Task " + std::to_string(i)));
        }
        return ids;
    }

    std::vector<std::uint64_t> listedIds() const {
        std::vector<std::uint64_t> ids;
        for (std::size_t i = 0; i < list.getCount(); i++) {
            ids.push_back(list.get(i).task.id);
        }
        return ids;
    }

    std::vector<BackgroundTask> copyBoard() {
        std::vector<BackgroundTask> out;
        board.copy(out);
        return out;
    }
};

TEST_CASE("the three oldest tasks get toasts and the rest are counted", "[editor][edit][tasks]") {
    TaskListFixture fixture;

    SECTION("an empty board shows no toast and no line") {
        fixture.list.update(0.0);

        CHECK(fixture.list.getCount() == 0);
        CHECK(fixture.list.getToastCount() == 0);
        CHECK(fixture.list.getMoreCount() == 0);
    }

    SECTION("fewer than three tasks each get a toast") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(2);

        fixture.list.update(0.0);

        CHECK(fixture.listedIds() == ids);
        CHECK(fixture.list.getToastCount() == 2);
        CHECK(fixture.list.getMoreCount() == 0);
    }

    SECTION("five tasks give the oldest three a toast and count two more, oldest first") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(5);

        fixture.list.update(0.0);

        CHECK(fixture.listedIds() == ids);
        CHECK(fixture.list.getToastCount() == TaskList::TOAST_CAPACITY);
        CHECK(fixture.list.getMoreCount() == 2);
    }

    SECTION("an ended task keeps its toast, so a newer running task stays counted") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(4);
        fixture.board.finish(ids[0], TechEngine::ProjectError::SourceUnreadable);
        fixture.board.finish(ids[1], {});

        fixture.list.update(0.0);

        CHECK(fixture.listedIds() == ids);
        CHECK(fixture.list.get(0).task.state == TaskState::Failed);
        CHECK(fixture.list.get(1).task.state == TaskState::Succeeded);
        CHECK(fixture.list.getToastCount() == TaskList::TOAST_CAPACITY);
        CHECK(fixture.list.getMoreCount() == 1);
    }

    SECTION("an update carries the board's newest step and fraction") {
        const std::uint64_t id = fixture.startIdle("Creating Sponza");
        fixture.list.update(0.0);
        fixture.board.report(id, "Encoding wall_normal (12 of 69)", 0.6f);

        fixture.list.update(0.1);

        REQUIRE(fixture.list.getCount() == 1);
        CHECK(fixture.list.get(0).task.step == "Encoding wall_normal (12 of 69)");
        CHECK(fixture.list.get(0).task.fraction == 0.6f);
    }
}

TEST_CASE("the next oldest task moves up when a toast closes", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    const std::vector<std::uint64_t> ids = fixture.startIdleTasks(4);

    SECTION("a done toast closing moves the fourth task into the third toast") {
        fixture.board.finish(ids[0], {});
        fixture.list.update(0.0);
        REQUIRE(fixture.list.getMoreCount() == 1);

        fixture.list.update(TaskList::DONE_TOAST_SECONDS);

        CHECK(fixture.listedIds() == std::vector<std::uint64_t>{ids[1], ids[2], ids[3]});
        CHECK(fixture.list.getToastCount() == TaskList::TOAST_CAPACITY);
        CHECK(fixture.list.getMoreCount() == 0);
    }

    SECTION("a dismissed failed toast moves the fourth task up at once") {
        fixture.board.finish(ids[0], TechEngine::ProjectError::SourceUnreadable);
        fixture.list.update(0.0);

        fixture.list.dismiss(ids[0]);

        CHECK(fixture.listedIds() == std::vector<std::uint64_t>{ids[1], ids[2], ids[3]});
        CHECK(fixture.list.getToastCount() == TaskList::TOAST_CAPACITY);
        CHECK(fixture.list.getMoreCount() == 0);
    }

    SECTION("a closing toast in the middle keeps the order of the others") {
        fixture.board.finish(ids[1], {});
        fixture.list.update(0.0);

        fixture.list.update(TaskList::DONE_TOAST_SECONDS);

        CHECK(fixture.listedIds() == std::vector<std::uint64_t>{ids[0], ids[2], ids[3]});
    }
}

TEST_CASE("a done entry is removed 3 seconds after main first drew it", "[editor][edit][tasks]") {
    TaskListFixture fixture;

    SECTION("the countdown starts at the first update that shows the end, not at the finish") {
        const std::uint64_t id = fixture.startIdle("Creating Sponza");
        fixture.list.update(1.0);
        fixture.board.finish(id, {});

        fixture.list.update(10.0);
        REQUIRE(fixture.list.getCount() == 1);
        CHECK(fixture.list.get(0).endShown);
        CHECK(fixture.list.get(0).endShownAt == 10.0);

        fixture.list.update(12.99);
        CHECK(fixture.list.getCount() == 1);
        CHECK(fixture.copyBoard().size() == 1);

        fixture.list.update(10.0 + TaskList::DONE_TOAST_SECONDS);
        CHECK(fixture.list.getCount() == 0);
        CHECK(fixture.copyBoard().empty());
    }

    SECTION("a running task records no end") {
        fixture.startIdle("Creating Sponza");

        fixture.list.update(5.0);

        REQUIRE(fixture.list.getCount() == 1);
        CHECK_FALSE(fixture.list.get(0).endShown);
    }

    SECTION("a done task without a toast waits for one before its countdown starts") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(4);
        fixture.board.finish(ids[3], {});
        fixture.list.update(0.0);
        CHECK_FALSE(fixture.list.get(3).endShown);

        fixture.list.update(100.0);
        CHECK(fixture.list.getCount() == 4);

        fixture.board.finish(ids[0], {});
        fixture.list.update(100.0);
        fixture.list.update(103.0);
        REQUIRE(fixture.listedIds() == std::vector<std::uint64_t>{ids[1], ids[2], ids[3]});
        CHECK(fixture.list.get(2).endShown);
        CHECK(fixture.list.get(2).endShownAt == 103.0);

        fixture.list.update(105.9);
        CHECK(fixture.list.getCount() == 3);
        fixture.list.update(106.0);
        CHECK(fixture.listedIds() == std::vector<std::uint64_t>{ids[1], ids[2]});
    }

    SECTION("a task that ended before main ever saw it still shows its end for the full time") {
        const std::uint64_t id = fixture.startIdle("Creating Sky");
        fixture.board.finish(id, {});

        fixture.list.update(50.0);
        fixture.list.update(52.0);

        CHECK(fixture.list.getCount() == 1);
    }
}

TEST_CASE("a failed entry stays until it is dismissed", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.board.finish(id, TechEngine::ProjectError::SourceUnreadable);

    fixture.list.update(0.0);
    fixture.list.update(1000.0);

    REQUIRE(fixture.list.getCount() == 1);
    CHECK(fixture.list.get(0).task.state == TaskState::Failed);
    CHECK(fixture.list.get(0).task.error == std::error_code{TechEngine::ProjectError::SourceUnreadable});

    SECTION("a dismiss removes it from the list and from the board, for good") {
        fixture.list.dismiss(id);

        CHECK(fixture.list.getCount() == 0);
        CHECK(fixture.copyBoard().empty());
        fixture.list.update(1001.0);
        CHECK(fixture.list.getCount() == 0);
    }

    SECTION("a dismiss of an id the list does not hold changes nothing") {
        fixture.list.dismiss(id + 1);

        CHECK(fixture.list.getCount() == 1);
        CHECK(fixture.copyBoard().size() == 1);
    }
}

TEST_CASE("a running task cannot be dismissed", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.list.update(0.0);

    fixture.list.dismiss(id);

    CHECK(fixture.list.getCount() == 1);
    CHECK(fixture.board.isRunning());
    fixture.list.update(1000.0);
    CHECK(fixture.list.getCount() == 1);
}

TEST_CASE("a task's elapsed time runs from the update that lists it and stops at the update that sees it end", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating BistroExterior");
    fixture.list.update(10.0);

    CHECK(fixture.list.get(0).startedAt == 10.0);
    CHECK(fixture.list.getElapsedSeconds(0, 10.0) == 0.0);
    CHECK(fixture.list.getElapsedSeconds(0, 25.5) == Catch::Approx(15.5));

    SECTION("a done task keeps its time after it ends") {
        fixture.board.finish(id, {});
        fixture.list.update(30.0);

        CHECK(fixture.list.get(0).endedAt == 30.0);
        CHECK(fixture.list.getElapsedSeconds(0, 31.0) == Catch::Approx(20.0));
        CHECK(fixture.list.getElapsedSeconds(0, 32.9) == Catch::Approx(20.0));
    }

    SECTION("a failed task keeps its time until it is dismissed") {
        fixture.board.finish(id, TechEngine::ProjectError::SourceUnreadable);
        fixture.list.update(30.0);

        CHECK(fixture.list.getElapsedSeconds(0, 1000.0) == Catch::Approx(20.0));
    }

    SECTION("a later update does not move the end") {
        fixture.board.finish(id, TechEngine::ProjectError::SourceUnreadable);
        fixture.list.update(30.0);
        fixture.list.update(40.0);

        CHECK(fixture.list.get(0).endedAt == 30.0);
    }

    SECTION("an update with an earlier time never shows a negative time") {
        CHECK(fixture.list.getElapsedSeconds(0, 9.0) == 0.0);
    }
}

TEST_CASE("a task that ended before main ever listed it shows no elapsed time", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sky");
    fixture.board.finish(id, {});

    fixture.list.update(10.0);

    CHECK(fixture.list.getElapsedSeconds(0, 12.0) == 0.0);
}

TEST_CASE("main asks for a frame at the next change: a running clock's next second, or the first done toast closing", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    double seconds = -1.0;

    SECTION("nothing changes on an empty list or one with only a failed task") {
        fixture.list.update(0.0);
        CHECK_FALSE(fixture.list.getNextChange(0.0, seconds));

        const std::uint64_t failed = fixture.startIdle("Creating Sky");
        fixture.board.finish(failed, TechEngine::ProjectError::SourceUnreadable);
        fixture.list.update(1.0);
        CHECK_FALSE(fixture.list.getNextChange(1.0, seconds));
        CHECK(seconds == -1.0);
    }

    SECTION("a running task asks for a frame when its clock reaches its next whole second") {
        fixture.startIdle("Creating BistroExterior");
        fixture.list.update(10.0);

        REQUIRE(fixture.list.getNextChange(12.25, seconds));
        CHECK(seconds == Catch::Approx(0.75));
        REQUIRE(fixture.list.getNextChange(12.0, seconds));
        CHECK(seconds == Catch::Approx(1.0));
    }

    SECTION("two running tasks ask for the sooner of their next seconds") {
        fixture.startIdle("Creating BistroExterior");
        fixture.list.update(10.0);
        fixture.startIdle("Creating Sponza");
        fixture.list.update(10.6);

        REQUIRE(fixture.list.getNextChange(11.5, seconds));
        CHECK(seconds == Catch::Approx(0.1));
    }

    SECTION("two done toasts count down to the sooner one") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(2);
        fixture.board.finish(ids[0], {});
        fixture.list.update(10.0);
        fixture.board.finish(ids[1], {});
        fixture.list.update(11.5);

        REQUIRE(fixture.list.getNextChange(12.0, seconds));
        CHECK(seconds == Catch::Approx(10.0 + TaskList::DONE_TOAST_SECONDS - 12.0));
    }

    SECTION("an older task that ends later does not hide a newer toast closing sooner") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(2);
        fixture.board.finish(ids[1], {});
        fixture.list.update(10.0);
        fixture.board.finish(ids[0], {});
        fixture.list.update(11.5);

        REQUIRE(fixture.list.getNextChange(12.0, seconds));
        CHECK(seconds == Catch::Approx(10.0 + TaskList::DONE_TOAST_SECONDS - 12.0));
    }

    SECTION("a done toast closing sooner than a running clock's next second wins") {
        const std::uint64_t done = fixture.startIdle("Creating Sky");
        fixture.board.finish(done, {});
        fixture.list.update(10.0);
        fixture.startIdle("Creating BistroExterior");
        fixture.list.update(10.5);

        REQUIRE(fixture.list.getNextChange(12.9, seconds));
        CHECK(seconds == Catch::Approx(0.1));
    }

    SECTION("a done task without a toast does not count down") {
        const std::vector<std::uint64_t> ids = fixture.startIdleTasks(4);
        for (std::size_t i = 0; i < 3; i++) {
            fixture.board.finish(ids[i], TechEngine::ProjectError::SourceUnreadable);
        }
        fixture.board.finish(ids[3], {});
        fixture.list.update(0.0);

        CHECK_FALSE(fixture.list.getNextChange(0.0, seconds));
    }

    SECTION("a countdown already over asks for a frame now") {
        const std::uint64_t id = fixture.startIdle("Creating Sponza");
        fixture.board.finish(id, {});
        fixture.list.update(10.0);

        REQUIRE(fixture.list.getNextChange(20.0, seconds));
        CHECK(seconds <= 0.0);
    }
}

TEST_CASE("a cancelling task stays like a running one, and a cancelled entry is removed 3 seconds after main first drew it", "[editor][edit][tasks]") {
    TaskListFixture fixture;
    const std::uint64_t id = fixture.startIdle("Creating Sponza");
    fixture.list.update(1.0);

    fixture.list.cancel(id);
    fixture.list.update(2.0);

    REQUIRE(fixture.list.getCount() == 1);
    CHECK(fixture.list.get(0).task.state == TaskState::Cancelling);
    CHECK_FALSE(fixture.list.get(0).endShown);
    fixture.list.dismiss(id);
    CHECK(fixture.list.getCount() == 1);
    double seconds = 0.0;
    REQUIRE(fixture.list.getNextChange(2.5, seconds));
    CHECK(seconds == Catch::Approx(0.5));

    fixture.board.finish(id, TechEngine::ProjectError::ImportCancelled);
    fixture.list.update(10.0);
    REQUIRE(fixture.list.getCount() == 1);
    CHECK(fixture.list.get(0).task.state == TaskState::Cancelled);
    CHECK(fixture.list.get(0).endShownAt == 10.0);
    CHECK(fixture.list.getElapsedSeconds(0, 11.0) == Catch::Approx(9.0));

    fixture.list.update(12.99);
    CHECK(fixture.list.getCount() == 1);
    fixture.list.update(10.0 + TaskList::DONE_TOAST_SECONDS);
    CHECK(fixture.list.getCount() == 0);
    CHECK(fixture.copyBoard().empty());
}
