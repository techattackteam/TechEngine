#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/scene/SceneEdit.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditTestScene.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

using TechEngine::Entity;
using TechEngine::RenameRecord;
using TechEngine::SceneEdit;
using TechEngineTests::EditTestScene;

TEST_CASE("a scene edit accepts a live entity, and warns with its command's name for an invalid and a dead one", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity live = edit.createNamed("Live");
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));
    const TechEngineTests::LogCaptureGuard warnings{TechEngine::Level::Warn};
    const SceneEdit sceneEdit(edit.session, edit.scene, "TestCommand");

    CHECK(sceneEdit.isLive(live));
    CHECK(warnings.getMessages().empty());
    CHECK_FALSE(sceneEdit.isLive(Entity{}));
    CHECK_FALSE(sceneEdit.isLive(dead));
    CHECK(warnings.getMessages() == std::vector<std::string>{"TestCommand applied with an invalid entity", "TestCommand applied with a dead entity"});
}

TEST_CASE("a committed scene edit keeps its records as one transaction and raises the edit revision once", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    const std::uint64_t revisionBefore = edit.snapshot().editRevision;

    {
        SceneEdit sceneEdit(edit.session, edit.scene, "TestCommand");
        CHECK_FALSE(sceneEdit.hasChanged());
        sceneEdit.record(RenameRecord{entity, "A"});
        sceneEdit.record(RenameRecord{entity, "B"});
        CHECK(sceneEdit.hasChanged());
        CHECK(edit.snapshot().editRevision == revisionBefore);
        sceneEdit.commit();
    }

    CHECK(edit.session.getRecords().size() == 2);
    REQUIRE(edit.session.getTransactions().size() == 1);
    CHECK(edit.session.getTransactions()[0].recordCount == 2);
    CHECK(edit.snapshot().editRevision == revisionBefore + 1);
}

TEST_CASE("a scene edit that ends without a commit discards its records and keeps the edit revision", "[editor][edit][transaction]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Entity");
    const std::uint64_t revisionBefore = edit.snapshot().editRevision;

    {
        SceneEdit sceneEdit(edit.session, edit.scene, "TestCommand");
        sceneEdit.record(RenameRecord{entity, "Discarded"});
    }

    CHECK(edit.session.getRecords().empty());
    CHECK(edit.session.getTransactions().empty());
    CHECK(edit.snapshot().editRevision == revisionBefore);

    SceneEdit next(edit.session, edit.scene, "TestCommand");
    next.record(RenameRecord{entity, "Kept"});
    next.commit();
    REQUIRE(edit.session.getRecords().size() == 1);
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[0]).oldName == "Kept");
}

TEST_CASE("a commit with no change keeps the edit revision, and a change with no record still raises it", "[editor][edit][transaction]") {
    EditTestScene edit;
    const std::uint64_t revisionBefore = edit.snapshot().editRevision;

    SceneEdit{edit.session, edit.scene, "TestCommand"}.commit();
    CHECK(edit.snapshot().editRevision == revisionBefore);

    SceneEdit changed(edit.session, edit.scene, "TestCommand");
    changed.markChanged();
    changed.commit();
    CHECK(edit.snapshot().editRevision == revisionBefore + 1);
    CHECK(edit.session.getTransactions().empty());
}
