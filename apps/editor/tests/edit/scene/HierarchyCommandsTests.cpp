#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/scene/HierarchyCommands.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

using TechEngine::ComponentTypeId;
using TechEngine::ComponentTypeRecord;
using TechEngine::CreateEntityCommand;
using TechEngine::DestroyEntityCommand;
using TechEngine::EditorSnapshot;
using TechEngine::EditRecord;
using TechEngine::Entity;
using TechEngine::EntityCreatedRecord;
using TechEngine::EntityDestroyedRecord;
using TechEngine::RemovedComponent;
using TechEngine::RenameEntityCommand;
using TechEngine::RenameRecord;
using TechEngine::ReparentEntityCommand;
using TechEngine::ReparentRecord;
using TechEngine::SelectEntityCommand;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;
using TechEngineTests::EditTestScene;
using TechEngineTests::findRecord;
using TechEngineTests::InspectedSample;
using TechEngineTests::rowFor;

TEST_CASE("create with no parent adds one root named Entity and raises the edit revision", "[editor][edit][commands]") {
    EditTestScene edit;
    const EditorSnapshot before = edit.snapshot();

    CreateEntityCommand create{edit.session, Entity{}};
    create.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    REQUIRE(after.hierarchy.size() == 1);
    CHECK(after.hierarchy[0].depth == 0);
    CHECK(after.hierarchy[0].name == "Entity");
    CHECK(after.hierarchy[0].childCount == 0);
    CHECK(edit.scene.getRoots().size() == 1);
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("create under a parent adds one child of that parent", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity sibling = edit.createNamed("Sibling", parent);
    const EditorSnapshot before = edit.snapshot();

    CreateEntityCommand create{edit.session, parent};
    create.apply(edit.scene);

    const std::vector<Entity> children = edit.scene.getChildren(parent);
    REQUIRE(children.size() == 2);
    const Entity created = children[0] == sibling ? children[1] : children[0];
    CHECK(created != sibling);
    CHECK(edit.scene.getRoots().size() == 1);
    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, parent).childCount == 2);
    CHECK(rowFor(after, created).depth == 1);
    CHECK(rowFor(after, created).name == "Entity");
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("create under a dead parent leaves no entity behind and keeps the edit revision", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    REQUIRE(edit.scene.destroyEntity(parent));
    const EditorSnapshot before = edit.snapshot();

    CreateEntityCommand create{edit.session, parent};
    create.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.hierarchy.empty());
    CHECK(edit.scene.getRoots().empty());
    CHECK(after.editRevision == before.editRevision);
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.session.getTransactions().empty());
}

TEST_CASE("destroy removes the entity with its subtree and raises the edit revision", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B", a);
    const Entity c = edit.createNamed("C", b);
    const Entity d = edit.createNamed("D");
    const EditorSnapshot before = edit.snapshot();

    DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {b}};
    destroy.apply(edit.scene);

    CHECK_FALSE(edit.scene.contains(b));
    CHECK_FALSE(edit.scene.contains(c));
    CHECK(edit.scene.contains(a));
    CHECK(edit.scene.contains(d));
    const EditorSnapshot after = edit.snapshot();
    REQUIRE(after.hierarchy.size() == 2);
    CHECK(rowFor(after, a).childCount == 0);
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("destroy drops the destroyed entities from the selection and keeps the others", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B", a);
    const Entity other = edit.createNamed("Other");

    SECTION("the only selected entity") {
        edit.selectOnly(b);
        DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {b}};
        destroy.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(after.selection.empty());
        CHECK_FALSE(after.active.valid());
    }

    SECTION("an ancestor of a selected entity") {
        edit.session.setSelection({b, other}, other, 1);
        DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {a}};
        destroy.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(after.selection == std::vector<Entity>{other});
        CHECK(after.active == other);
    }

    SECTION("an entity outside the selection and its ancestry") {
        edit.selectOnly(b);
        DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {other}};
        destroy.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(after.selection == std::vector<Entity>{b});
        CHECK(after.active == b);
    }
}

TEST_CASE("deleting a selected parent and its selected child is one command with no warning", "[editor][edit][commands]") {
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    const Entity grandchild = edit.createNamed("Grandchild", child);
    const Entity other = edit.createNamed("Other");
    const Entity kept = edit.createNamed("Kept");
    edit.session.setSelection({grandchild, other, child, parent}, child, 1);
    const EditorSnapshot before = edit.snapshot();

    std::vector<Entity> topmost;
    before.collectTopmost(before.selection, topmost);
    REQUIRE(std::ranges::is_permutation(topmost, std::vector<Entity>{parent, other}));
    DestroyEntityCommand destroy{edit.session, edit.getRegistry(), topmost};
    destroy.apply(edit.scene);

    CHECK_FALSE(edit.scene.contains(parent));
    CHECK_FALSE(edit.scene.contains(child));
    CHECK_FALSE(edit.scene.contains(grandchild));
    CHECK_FALSE(edit.scene.contains(other));
    CHECK(edit.scene.contains(kept));
    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selection.empty());
    CHECK(after.editRevision > before.editRevision);
    CHECK(logs.getMessages().empty());
}

TEST_CASE("destroy of an entity that is not alive changes nothing", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity dead = edit.createNamed("Dead");
    const Entity alive = edit.createNamed("Alive");
    REQUIRE(edit.scene.destroyEntity(dead));
    edit.selectOnly(alive);
    const EditorSnapshot before = edit.snapshot();

    SECTION("a destroyed entity") {
        DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {dead}};
        destroy.apply(edit.scene);
    }

    SECTION("the empty entity") {
        DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {Entity{}}};
        destroy.apply(edit.scene);
    }

    const EditorSnapshot after = edit.snapshot();
    REQUIRE(after.hierarchy.size() == 1);
    CHECK(rowFor(after, alive).name == "Alive");
    CHECK(after.selection == std::vector<Entity>{alive});
    CHECK(after.editRevision == before.editRevision);
    CHECK(edit.session.getRecords().empty());
}

TEST_CASE("destroy of several skips an entity that is not alive and still destroys the rest", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity dead = edit.createNamed("Dead");
    const Entity last = edit.createNamed("Last");
    const Entity kept = edit.createNamed("Kept");
    REQUIRE(edit.scene.destroyEntity(dead));
    edit.session.setSelection({first, last, kept}, last, 1);
    const EditorSnapshot before = edit.snapshot();

    DestroyEntityCommand destroy{edit.session, edit.getRegistry(), {first, dead, Entity{}, last}};
    destroy.apply(edit.scene);

    CHECK_FALSE(edit.scene.contains(first));
    CHECK_FALSE(edit.scene.contains(last));
    CHECK(edit.scene.contains(kept));
    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selection == std::vector<Entity>{kept});
    CHECK_FALSE(after.active.valid());
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("reparent moves an entity under a new parent at the given position", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity first = edit.createNamed("First", parent);
    const Entity last = edit.createNamed("Last", parent);
    const Entity moved = edit.createNamed("Moved");
    const EditorSnapshot before = edit.snapshot();

    ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {moved}, parent, 1};
    reparent.apply(edit.scene);

    CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{first, moved, last});
    CHECK(edit.scene.getRoots() == std::vector<Entity>{parent});
    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, parent).childCount == 3);
    CHECK(rowFor(after, moved).depth == 1);
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("reparent with no parent makes the entity a root and keeps its own subtree", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    const Entity grandchild = edit.createNamed("Grandchild", child);
    const EditorSnapshot before = edit.snapshot();

    ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {child}, Entity{}, 0};
    reparent.apply(edit.scene);

    CHECK_FALSE(edit.scene.getParent(child).valid());
    CHECK(edit.scene.getParent(grandchild) == child);
    CHECK(edit.scene.getRoots().size() == 2);
    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, parent).childCount == 0);
    CHECK(rowFor(after, child).depth == 0);
    CHECK(rowFor(after, grandchild).depth == 1);
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("reparent to the current parent reorders, counting the position among the other children", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity first = edit.createNamed("First", parent);
    const Entity second = edit.createNamed("Second", parent);
    const Entity third = edit.createNamed("Third", parent);
    const EditorSnapshot before = edit.snapshot();

    SECTION("moving down one place") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first}, parent, 1};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{second, first, third});
    }

    SECTION("moving to the end") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first}, parent, 2};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{second, third, first});
    }

    SECTION("moving up to the top") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {third}, parent, 0};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{third, first, second});
    }

    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, parent).childCount == 3);
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("reparent with no parent keeps the entity where it is in the world", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    TransformValues parentLocal;
    parentLocal.position = Vec3(5.0f, 0.0f, 0.0f);
    REQUIRE(edit.scene.getComponent<Transform>(parent).setLocal(parentLocal));
    TransformValues childLocal;
    childLocal.position = Vec3(1.0f, 2.0f, 0.0f);
    REQUIRE(edit.scene.getComponent<Transform>(child).setLocal(childLocal));

    ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {child}, Entity{}, 0};
    reparent.apply(edit.scene);

    REQUIRE_FALSE(edit.scene.getParent(child).valid());
    const Vec3 position = edit.scene.getComponent<Transform>(child).getLocal().position;
    CHECK(position.x == Catch::Approx(6.0f).margin(1e-5));
    CHECK(position.y == Catch::Approx(2.0f).margin(1e-5));
    CHECK(position.z == Catch::Approx(0.0f).margin(1e-5));
}

TEST_CASE("reparent that the scene refuses changes nothing", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B", a);
    const Entity c = edit.createNamed("C", b);
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));
    const EditorSnapshot before = edit.snapshot();

    SECTION("onto itself") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {a}, a, 0};
        reparent.apply(edit.scene);
    }

    SECTION("onto its own descendant") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {a}, c, 0};
        reparent.apply(edit.scene);
    }

    SECTION("onto a dead parent") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {c}, dead, 0};
        reparent.apply(edit.scene);
    }

    SECTION("a dead child") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {dead}, a, 0};
        reparent.apply(edit.scene);
    }

    SECTION("the empty entity as the child") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {Entity{}}, a, 0};
        reparent.apply(edit.scene);
    }

    SECTION("a root moved to the root") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {a}, Entity{}, 0};
        reparent.apply(edit.scene);
    }

    CHECK(edit.scene.getRoots() == std::vector<Entity>{a});
    CHECK(edit.scene.getParent(b) == a);
    CHECK(edit.scene.getParent(c) == b);
    const EditorSnapshot after = edit.snapshot();
    CHECK(after.hierarchy.size() == 3);
    CHECK(after.editRevision == before.editRevision);
    CHECK(edit.session.getRecords().empty());
    CHECK(edit.session.getTransactions().empty());
}

TEST_CASE("a move of several under a new parent keeps their order", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity target = edit.createNamed("Target");
    const Entity existing = edit.createNamed("Existing", target);
    const Entity source = edit.createNamed("Source");
    const Entity first = edit.createNamed("First", source);
    const Entity stays = edit.createNamed("Stays", source);
    const Entity second = edit.createNamed("Second", source);
    const Entity root = edit.createNamed("Root");
    const EditorSnapshot before = edit.snapshot();

    SECTION("at the top") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first, second, root}, target, 0};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(target) == std::vector<Entity>{first, second, root, existing});
    }

    SECTION("at the end") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first, second, root}, target, 1};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(target) == std::vector<Entity>{existing, first, second, root});
    }

    CHECK(edit.scene.getChildren(source) == std::vector<Entity>{stays});
    CHECK(edit.snapshot().editRevision > before.editRevision);
}

TEST_CASE("a move of several inside their own parent counts the position among the children not moved", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity a = edit.createNamed("A", parent);
    const Entity b = edit.createNamed("B", parent);
    const Entity c = edit.createNamed("C", parent);
    const Entity d = edit.createNamed("D", parent);

    SECTION("to the end") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {a, c}, parent, 2};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{b, d, a, c});
    }

    SECTION("between the two left behind") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {a, c}, parent, 1};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{b, a, c, d});
    }

    SECTION("up to the top") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {b, d}, parent, 0};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{b, d, a, c});
    }
}

static void flattenScaleX(EditTestScene& edit, const Entity entity) {
    TechEngine::SetFieldCommand flatten{edit.session, edit.getRegistry(), {entity}, TechEngine::componentTypeId<Transform>(), TechEngineTests::TRANSFORM_SCALE_X_FIELD, TechEngine::FieldValue{0.0f}};
    flatten.apply(edit.scene);
    REQUIRE(edit.scene.getComponent<Transform>(entity).getLocal().scale.x == 0.0f);
}

TEST_CASE("a move of several skips a child the scene refuses, moves the rest and raises the edit revision", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity target = edit.createNamed("Target");
    const Entity holder = edit.createNamed("Holder");
    const Entity first = edit.createNamed("First", holder);
    const Entity flat = edit.createNamed("Flat", holder);
    const Entity last = edit.createNamed("Last", holder);
    flattenScaleX(edit, flat);
    const EditorSnapshot before = edit.snapshot();

    SECTION("under a parent") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first, flat, last}, target, 0};
        reparent.apply(edit.scene);

        CHECK(edit.scene.getChildren(target) == std::vector<Entity>{first, last});
    }

    SECTION("to the root") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first, flat, last}, Entity{}, 0};
        reparent.apply(edit.scene);

        CHECK_FALSE(edit.scene.getParent(first).valid());
        CHECK_FALSE(edit.scene.getParent(last).valid());
    }

    CHECK(edit.scene.getParent(flat) == holder);
    CHECK(edit.snapshot().editRevision > before.editRevision);
    CHECK(findRecord<ReparentRecord>(edit.session.getRecords(), first) != nullptr);
    CHECK(findRecord<ReparentRecord>(edit.session.getRecords(), flat) == nullptr);
    CHECK(findRecord<ReparentRecord>(edit.session.getRecords(), last) != nullptr);
}

TEST_CASE("a move of one entity to the root counts the position among the other roots", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity child = edit.createNamed("Child", first);
    const Entity second = edit.createNamed("Second");
    const Entity third = edit.createNamed("Third");
    const std::uint64_t before = edit.snapshot().editRevision;

    SECTION("a root moving down") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {first}, Entity{}, 1}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{second, first, third});
        CHECK(edit.scene.getParent(child) == first);
    }

    SECTION("a root moving to the end") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {first}, Entity{}, 2}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{second, third, first});
    }

    SECTION("a root moving to the top") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {third}, Entity{}, 0}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{third, first, second});
    }

    SECTION("a child landing between two roots") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {child}, Entity{}, 1}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{first, child, second, third});
    }

    SECTION("a child landing last") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {child}, Entity{}, 3}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{first, second, third, child});
    }

    CHECK(edit.session.getRecords().size() == 1);
    CHECK(edit.session.getTransactions().size() == 1);
    CHECK(edit.snapshot().editRevision == before + 1);
}

TEST_CASE("a move of several to the root puts roots and children together, in their order", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    const Entity last = edit.createNamed("Last");

    SECTION("a root and a child to the end") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {first, child}, Entity{}, 2}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{parent, last, first, child});
        CHECK(edit.session.getRecords().size() == 2);
    }

    SECTION("a child and a root to the top") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {child, last}, Entity{}, 0}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{child, last, first, parent});
        CHECK(edit.session.getRecords().size() == 2);
    }

    CHECK(edit.scene.getChildren(parent).empty());
    CHECK(edit.session.getTransactions().size() == 1);
}

TEST_CASE("an entity that a move leaves in place has no record", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity root = edit.createNamed("Root");
    const Entity parent = edit.createNamed("Parent");
    const Entity child = edit.createNamed("Child", parent);
    const Entity sibling = edit.createNamed("Sibling", parent);
    const std::uint64_t before = edit.snapshot().editRevision;

    SECTION("a root beside a child that becomes the next root") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {root, child}, Entity{}, 0}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{root, child, parent});
        CHECK(edit.session.getRecords().size() == 1);
        CHECK(findRecord<ReparentRecord>(edit.session.getRecords(), child) != nullptr);
        CHECK(edit.snapshot().editRevision == before + 1);
    }

    SECTION("only roots, all in place") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {root, parent}, Entity{}, 0}.apply(edit.scene);

        CHECK(edit.scene.getRoots() == std::vector<Entity>{root, parent});
        CHECK(edit.session.getRecords().empty());
        CHECK(edit.snapshot().editRevision == before);
    }

    SECTION("only children, all in place") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {child, sibling}, parent, 0}.apply(edit.scene);

        CHECK(edit.scene.getChildren(parent) == std::vector<Entity>{child, sibling});
        CHECK(edit.session.getRecords().empty());
        CHECK(edit.snapshot().editRevision == before);
    }
}

TEST_CASE("a move into any moved subtree is refused and moves none of them", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity second = edit.createNamed("Second");
    const Entity inside = edit.createNamed("Inside", second);
    const Entity target = edit.createNamed("Target");
    const EditorSnapshot before = edit.snapshot();

    SECTION("under a child of the second moved entity") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first, second}, inside, 0};
        reparent.apply(edit.scene);
    }

    SECTION("under one of the moved entities") {
        ReparentEntityCommand reparent{edit.session, edit.getRegistry(), {first, second}, second, 0};
        reparent.apply(edit.scene);
    }

    CHECK_FALSE(edit.scene.getParent(first).valid());
    CHECK_FALSE(edit.scene.getParent(second).valid());
    CHECK(edit.scene.getParent(inside) == second);
    CHECK(edit.scene.getChildren(target).empty());
    CHECK(edit.snapshot().editRevision == before.editRevision);
}

TEST_CASE("rename changes only that entity's name and raises the edit revision", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity renamed = edit.createNamed("Old");
    const Entity other = edit.createNamed("Old");
    const EditorSnapshot before = edit.snapshot();

    RenameEntityCommand rename{edit.session, edit.getRegistry(), {renamed}, "New"};
    rename.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, renamed).name == "New");
    CHECK(rowFor(after, other).name == "Old");
    CHECK(after.editRevision > before.editRevision);
}

TEST_CASE("rename records the name it replaces", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Old");

    RenameEntityCommand rename{edit.session, edit.getRegistry(), {entity}, "New"};
    rename.apply(edit.scene);

    REQUIRE(edit.session.getRecords().size() == 1);
    REQUIRE(std::holds_alternative<RenameRecord>(edit.session.getRecords()[0]));
    const RenameRecord& record = std::get<RenameRecord>(edit.session.getRecords()[0]);
    CHECK(record.entity == entity);
    CHECK(record.oldName == "Old");
}

TEST_CASE("rename of an entity that is not alive records nothing", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));

    RenameEntityCommand rename{edit.session, edit.getRegistry(), {dead}, "New"};
    rename.apply(edit.scene);

    CHECK(edit.session.getRecords().empty());
}

TEST_CASE("rename accepts an empty name and a name another entity already has", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("Taken");
    const Entity second = edit.createNamed("Second");

    SECTION("an empty name") {
        RenameEntityCommand rename{edit.session, edit.getRegistry(), {second}, ""};
        rename.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(rowFor(after, second).name.empty());
    }

    SECTION("a repeated name") {
        RenameEntityCommand rename{edit.session, edit.getRegistry(), {second}, "Taken"};
        rename.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(rowFor(after, second).name == "Taken");
        CHECK(rowFor(after, first).name == "Taken");
    }
}

TEST_CASE("rename to the current name keeps the edit revision and records nothing", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity entity = edit.createNamed("Same");
    const EditorSnapshot before = edit.snapshot();

    RenameEntityCommand rename{edit.session, edit.getRegistry(), {entity}, "Same"};
    rename.apply(edit.scene);

    CHECK(edit.snapshot().editRevision == before.editRevision);
    CHECK(edit.session.getRecords().empty());
}

TEST_CASE("rename of an entity that is not alive changes nothing", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity dead = edit.createNamed("Dead");
    const Entity alive = edit.createNamed("Alive");
    REQUIRE(edit.scene.destroyEntity(dead));
    const EditorSnapshot before = edit.snapshot();

    SECTION("a destroyed entity") {
        RenameEntityCommand rename{edit.session, edit.getRegistry(), {dead}, "New"};
        rename.apply(edit.scene);
    }

    SECTION("the empty entity") {
        RenameEntityCommand rename{edit.session, edit.getRegistry(), {Entity{}}, "New"};
        rename.apply(edit.scene);
    }

    const EditorSnapshot after = edit.snapshot();
    REQUIRE(after.hierarchy.size() == 1);
    CHECK(rowFor(after, alive).name == "Alive");
    CHECK(after.editRevision == before.editRevision);
}

TEST_CASE("a rename of several gives each the name and records every name it replaced", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity first = edit.createNamed("First");
    const Entity kept = edit.createNamed("Kept");
    const Entity third = edit.createNamed("Third");
    const Entity untouched = edit.createNamed("Untouched");
    const EditorSnapshot before = edit.snapshot();

    RenameEntityCommand rename{edit.session, edit.getRegistry(), {first, kept, third}, "Kept"};
    rename.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, first).name == "Kept");
    CHECK(rowFor(after, kept).name == "Kept");
    CHECK(rowFor(after, third).name == "Kept");
    CHECK(rowFor(after, untouched).name == "Untouched");
    CHECK(after.editRevision > before.editRevision);

    const std::span<const EditRecord> records = edit.session.getRecords();
    REQUIRE(records.size() == 2);
    std::vector<std::pair<Entity, std::string>> replaced;
    for (const EditRecord& record: records) {
        REQUIRE(std::holds_alternative<RenameRecord>(record));
        const RenameRecord& renamed = std::get<RenameRecord>(record);
        replaced.emplace_back(renamed.entity, renamed.oldName);
    }
    std::ranges::sort(replaced, {}, &std::pair<Entity, std::string>::second);
    CHECK(replaced == std::vector<std::pair<Entity, std::string>>{{first, "First"}, {third, "Third"}});
}

TEST_CASE("a rename of several skips a dead entity and renames the rest", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity alive = edit.createNamed("Alive");
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));

    RenameEntityCommand rename{edit.session, edit.getRegistry(), {dead, alive}, "New"};
    rename.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(rowFor(after, alive).name == "New");
    REQUIRE(edit.session.getRecords().size() == 1);
    REQUIRE(std::holds_alternative<RenameRecord>(edit.session.getRecords()[0]));
    CHECK(std::get<RenameRecord>(edit.session.getRecords()[0]).entity == alive);
}

TEST_CASE("a select replaces the whole set and keeps the edit revision", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B");
    const Entity c = edit.createNamed("C");
    const EditorSnapshot before = edit.snapshot();

    SelectEntityCommand selectTwo{edit.session, {a, b}, b, 1};
    selectTwo.apply(edit.scene);
    const EditorSnapshot two = edit.snapshot();
    CHECK(std::ranges::is_permutation(two.selection, std::vector<Entity>{a, b}));
    CHECK(two.active == b);
    CHECK(two.selectionSequence == 1);

    SelectEntityCommand selectOne{edit.session, {c}, c, 2};
    selectOne.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selection == std::vector<Entity>{c});
    CHECK(after.active == c);
    CHECK(after.selectionSequence == 2);
    CHECK(after.editRevision == before.editRevision);
    CHECK(after.hierarchy.size() == before.hierarchy.size());
}

TEST_CASE("a select with an older sequence never overwrites a newer one", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    const Entity b = edit.createNamed("B");

    SelectEntityCommand newer{edit.session, {a}, a, 5};
    SelectEntityCommand older{edit.session, {a, b}, b, 4};
    newer.apply(edit.scene);
    older.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selection == std::vector<Entity>{a});
    CHECK(after.active == a);
    CHECK(after.selectionSequence == 5);
}

TEST_CASE("a select of the empty set clears the selection", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity a = edit.createNamed("A");
    edit.selectOnly(a);

    SelectEntityCommand clear{edit.session, {}, Entity{}, 9};
    clear.apply(edit.scene);

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selection.empty());
    CHECK_FALSE(after.active.valid());
    CHECK(after.selectionSequence == 9);
}

TEST_CASE("a select leaves out a dead entity and still stores its sequence", "[editor][edit][commands]") {
    EditTestScene edit;
    const Entity alive = edit.createNamed("Alive");
    const Entity dead = edit.createNamed("Dead");
    REQUIRE(edit.scene.destroyEntity(dead));
    const EditorSnapshot before = edit.snapshot();

    SECTION("beside a live one") {
        SelectEntityCommand select{edit.session, {alive, dead}, alive, 3};
        select.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(after.selection == std::vector<Entity>{alive});
        CHECK(after.active == alive);
    }

    SECTION("alone") {
        SelectEntityCommand select{edit.session, {dead}, dead, 3};
        select.apply(edit.scene);

        const EditorSnapshot after = edit.snapshot();
        CHECK(after.selection.empty());
        CHECK_FALSE(after.active.valid());
    }

    const EditorSnapshot after = edit.snapshot();
    CHECK(after.selectionSequence == 3);
    CHECK(after.editRevision == before.editRevision);
}

static std::vector<Entity> destroyedEntities(const EditTestScene& edit) {
    std::vector<Entity> entities;
    for (const EditRecord& record: edit.session.getRecords()) {
        REQUIRE(std::holds_alternative<EntityDestroyedRecord>(record));
        entities.push_back(std::get<EntityDestroyedRecord>(record).entity);
    }
    return entities;
}

static const RemovedComponent* findComponent(const EntityDestroyedRecord& record, const ComponentTypeId type) {
    const auto found = std::ranges::find(record.components, type, &RemovedComponent::type);
    return found != record.components.end() ? &*found : nullptr;
}

// The hierarchy as the panel shows it, so a scene is compared across entities that got new handles.
static std::vector<std::pair<std::string, std::uint32_t>> outline(const EditTestScene& edit) {
    std::vector<std::pair<std::string, std::uint32_t>> rows;
    const EditorSnapshot snapshot = edit.snapshot();
    for (const TechEngine::HierarchyRow& row: snapshot.hierarchy) {
        rows.emplace_back(row.name, row.depth);
    }
    return rows;
}

// Restores what the records hold, newest first. References keep their old handles.
static void restoreDestroyed(EditTestScene& edit, std::unordered_map<Entity, Entity>& restored) {
    const std::span<const EditRecord> records = edit.session.getRecords();
    for (std::size_t i = records.size(); i > 0; i--) {
        const EntityDestroyedRecord& record = std::get<EntityDestroyedRecord>(records[i - 1]);
        const Entity entity = edit.scene.createEntity();
        REQUIRE(entity.valid());
        restored[record.entity] = entity;
        if (record.parent.valid()) {
            const auto known = restored.find(record.parent);
            const Entity parent = known != restored.end() ? known->second : record.parent;
            REQUIRE(edit.scene.setParent(entity, parent, record.position));
        } else {
            REQUIRE(edit.scene.reorderChild(entity, record.position));
        }

        for (const RemovedComponent& component: record.components) {
            const ComponentTypeRecord* type = edit.getRegistry().find(component.type);
            REQUIRE(type != nullptr);
            if (edit.scene.componentRaw(entity, component.type) == nullptr) {
                REQUIRE(edit.scene.addComponentRaw(entity, component.type));
            }
            TechEngine::Reader reader{component.payload};
            type->readPayload(reader, edit.scene.componentRaw(entity, component.type));
            REQUIRE(reader.ok());
            REQUIRE(reader.remaining() == 0);
        }
    }
    edit.scene.propagateTransforms();
}

TEST_CASE("create records the entity it made as one transaction", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const std::uint64_t before = edit.snapshot().editRevision;
    Entity created;

    SECTION("as a root") {
        CreateEntityCommand{edit.session, Entity{}}.apply(edit.scene);
        REQUIRE(edit.scene.getRoots().size() == 2);
        created = edit.scene.getRoots()[1];
    }

    SECTION("under a parent") {
        CreateEntityCommand{edit.session, parent}.apply(edit.scene);
        REQUIRE(edit.scene.getChildCount(parent) == 1);
        created = edit.scene.getChildren(parent)[0];
    }

    REQUIRE(edit.session.getRecords().size() == 1);
    REQUIRE(std::holds_alternative<EntityCreatedRecord>(edit.session.getRecords()[0]));
    CHECK(std::get<EntityCreatedRecord>(edit.session.getRecords()[0]).entity == created);
    CHECK(edit.session.getTransactions().size() == 1);
    CHECK(edit.snapshot().editRevision == before + 1);
}

TEST_CASE("destroy records the entity's parent, its position and every component but Hierarchy", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    edit.createNamed("Before", parent);
    const Entity entity = edit.createNamed("Destroyed", parent);
    edit.createNamed("After", parent);
    edit.scene.addComponent<InspectedSample>(entity);
    edit.scene.getComponent<InspectedSample>(entity).label = "Kept in the record";
    REQUIRE(edit.scene.getComponent<Transform>(entity).setLocal({Vec3(1.0f, 2.0f, 3.0f), TechEngine::Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(2.0f)}));
    std::unordered_map<ComponentTypeId, std::vector<std::byte>> expected;
    for (const ComponentTypeRecord& type: edit.getRegistry().records()) {
        if (type.id != TechEngine::componentTypeId<TechEngine::Hierarchy>()) {
            TechEngine::Writer writer{expected[type.id]};
            type.writePayload(writer, edit.scene.componentRaw(entity, type.id));
        }
    }

    DestroyEntityCommand{edit.session, edit.getRegistry(), {entity}}.apply(edit.scene);

    REQUIRE(edit.session.getRecords().size() == 1);
    const EntityDestroyedRecord* record = findRecord<EntityDestroyedRecord>(edit.session.getRecords(), entity);
    REQUIRE(record != nullptr);
    CHECK(record->parent == parent);
    CHECK(record->position == 1);
    REQUIRE(record->components.size() == expected.size());
    for (const auto& [type, payload]: expected) {
        const RemovedComponent* component = findComponent(*record, type);
        REQUIRE(component != nullptr);
        CHECK(component->payload == payload);
        CHECK(component->references.empty());
    }
}

TEST_CASE("destroying a subtree records every entity in it, children before parents and later siblings first, as one transaction", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity other = edit.createNamed("Other");
    const Entity root = edit.createNamed("Root");
    const Entity first = edit.createNamed("First", root);
    const Entity inner = edit.createNamed("Inner", first);
    const Entity last = edit.createNamed("Last", root);
    edit.createNamed("Next root");
    const std::uint64_t before = edit.snapshot().editRevision;

    DestroyEntityCommand{edit.session, edit.getRegistry(), {root}}.apply(edit.scene);

    REQUIRE(destroyedEntities(edit) == std::vector<Entity>{last, inner, first, root});
    const std::span<const EditRecord> records = edit.session.getRecords();
    CHECK(findRecord<EntityDestroyedRecord>(records, last)->parent == root);
    CHECK(findRecord<EntityDestroyedRecord>(records, last)->position == 1);
    CHECK(findRecord<EntityDestroyedRecord>(records, inner)->parent == first);
    CHECK(findRecord<EntityDestroyedRecord>(records, inner)->position == 0);
    CHECK(findRecord<EntityDestroyedRecord>(records, first)->parent == root);
    CHECK(findRecord<EntityDestroyedRecord>(records, first)->position == 0);
    CHECK_FALSE(findRecord<EntityDestroyedRecord>(records, root)->parent.valid());
    CHECK(findRecord<EntityDestroyedRecord>(records, root)->position == 1);
    REQUIRE(edit.session.getTransactions().size() == 1);
    CHECK(edit.session.getTransactions()[0].recordCount == 4);
    CHECK(edit.snapshot().editRevision == before + 1);
    CHECK(edit.scene.contains(other));
}

TEST_CASE("a destroyed entity's record holds the entities it referenced with their generations", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity replaced = edit.createNamed("Replaced");
    REQUIRE(edit.scene.destroyEntity(replaced));
    const Entity outside = edit.createNamed("Outside");
    REQUIRE(outside.index == replaced.index);
    REQUIRE(outside.generation != replaced.generation);
    const Entity root = edit.createNamed("Root");
    const Entity child = edit.createNamed("Child", root);
    edit.scene.addComponent<InspectedSample>(root);
    edit.scene.addComponent<InspectedSample>(child);
    const ComponentTypeId sample = TechEngine::componentTypeId<InspectedSample>();
    Entity rootTarget;
    Entity childTarget;

    SECTION("one outside the subtree and one inside it") {
        rootTarget = child;
        childTarget = outside;
    }

    SECTION("itself, and a dead one that shares its index with a live entity") {
        rootTarget = root;
        childTarget = replaced;
    }

    edit.scene.getComponent<InspectedSample>(root).target = rootTarget;
    edit.scene.getComponent<InspectedSample>(child).target = childTarget;
    DestroyEntityCommand{edit.session, edit.getRegistry(), {root}}.apply(edit.scene);

    const EntityDestroyedRecord* rootRecord = findRecord<EntityDestroyedRecord>(edit.session.getRecords(), root);
    const EntityDestroyedRecord* childRecord = findRecord<EntityDestroyedRecord>(edit.session.getRecords(), child);
    REQUIRE(rootRecord != nullptr);
    REQUIRE(childRecord != nullptr);
    const RemovedComponent* rootSample = findComponent(*rootRecord, sample);
    const RemovedComponent* childSample = findComponent(*childRecord, sample);
    REQUIRE(rootSample != nullptr);
    REQUIRE(childSample != nullptr);
    CHECK(rootSample->references == std::vector<Entity>{rootTarget});
    CHECK(childSample->references == std::vector<Entity>{childTarget});
}

TEST_CASE("destroying several records each entity once, at its position when its own turn came", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity a = edit.createNamed("A", parent);
    const Entity b = edit.createNamed("B", parent);
    const Entity c = edit.createNamed("C", parent);

    SECTION("in sibling order") {
        DestroyEntityCommand{edit.session, edit.getRegistry(), {a, b}}.apply(edit.scene);

        REQUIRE(destroyedEntities(edit) == std::vector<Entity>{a, b});
        CHECK(findRecord<EntityDestroyedRecord>(edit.session.getRecords(), a)->position == 0);
        CHECK(findRecord<EntityDestroyedRecord>(edit.session.getRecords(), b)->position == 0);
    }

    SECTION("against sibling order") {
        DestroyEntityCommand{edit.session, edit.getRegistry(), {c, b}}.apply(edit.scene);

        REQUIRE(destroyedEntities(edit) == std::vector<Entity>{c, b});
        CHECK(findRecord<EntityDestroyedRecord>(edit.session.getRecords(), c)->position == 2);
        CHECK(findRecord<EntityDestroyedRecord>(edit.session.getRecords(), b)->position == 1);
    }

    SECTION("a child before its parent") {
        DestroyEntityCommand{edit.session, edit.getRegistry(), {b, parent}}.apply(edit.scene);

        CHECK(destroyedEntities(edit) == std::vector<Entity>{b, c, a, parent});
    }

    SECTION("a parent before its child") {
        DestroyEntityCommand{edit.session, edit.getRegistry(), {parent, b}}.apply(edit.scene);

        CHECK(destroyedEntities(edit) == std::vector<Entity>{c, b, a, parent});
    }

    CHECK(edit.session.getTransactions().size() == 1);
}

TEST_CASE("walking a destroy's records newest first rebuilds the hierarchy it removed", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity firstRoot = edit.createNamed("First root");
    const Entity root = edit.createNamed("Root");
    const Entity a = edit.createNamed("A", root);
    edit.createNamed("A1", a);
    edit.createNamed("A2", a);
    const Entity b = edit.createNamed("B", root);
    edit.createNamed("B1", b);
    edit.createNamed("C", root);
    edit.createNamed("Last root");
    REQUIRE(edit.scene.getComponent<Transform>(b).setLocal({Vec3(4.0f, 5.0f, 6.0f), TechEngine::Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(3.0f)}));
    const std::vector<std::pair<std::string, std::uint32_t>> before = outline(edit);
    std::unordered_map<Entity, Entity> restored;

    SECTION("one subtree") {
        DestroyEntityCommand{edit.session, edit.getRegistry(), {root}}.apply(edit.scene);
    }

    SECTION("two siblings and a root before them") {
        DestroyEntityCommand{edit.session, edit.getRegistry(), {a, firstRoot, b}}.apply(edit.scene);
    }

    REQUIRE(outline(edit) != before);
    restoreDestroyed(edit, restored);

    CHECK(outline(edit) == before);
    REQUIRE(restored.contains(b));
    const TransformValues& local = edit.scene.getComponent<Transform>(restored.at(b)).getLocal();
    CHECK(local.position == Vec3(4.0f, 5.0f, 6.0f));
    CHECK(local.scale == Vec3(3.0f));
}

TEST_CASE("reparent records the parent, the position and the local transform it replaced", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity target = edit.createNamed("Target");
    const Entity holder = edit.createNamed("Holder");
    edit.createNamed("Before", holder);
    const Entity moved = edit.createNamed("Moved", holder);
    const Entity looseRoot = edit.createNamed("Loose root");
    const TransformValues local = {Vec3(1.0f, 2.0f, 3.0f), Transform::fromEulerDegrees(Vec3(10.0f, 20.0f, 30.0f)), Vec3(2.0f)};
    REQUIRE(edit.scene.getComponent<Transform>(holder).setLocal({Vec3(5.0f, 0.0f, 0.0f), Transform::fromEulerDegrees(Vec3(0.0f, 45.0f, 0.0f)), Vec3(1.0f)}));
    REQUIRE(edit.scene.getComponent<Transform>(moved).setLocal(local));
    REQUIRE(edit.scene.getComponent<Transform>(looseRoot).setLocal(local));
    REQUIRE(edit.scene.getComponent<Transform>(target).setLocal({Vec3(0.0f, 9.0f, 0.0f), Transform::fromEulerDegrees(Vec3(0.0f)), Vec3(1.0f)}));
    const std::uint64_t before = edit.snapshot().editRevision;
    const TransformValues oldLocal = edit.scene.getComponent<Transform>(moved).getLocal();
    Entity recorded = moved;
    Entity oldParent = holder;
    std::size_t oldPosition = 1;

    SECTION("under another parent") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {moved}, target, 0}.apply(edit.scene);
        REQUIRE(edit.scene.getParent(moved) == target);
    }

    SECTION("to the root") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {moved}, Entity{}, 0}.apply(edit.scene);
        REQUIRE_FALSE(edit.scene.getParent(moved).valid());
    }

    SECTION("inside its own parent") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {moved}, holder, 0}.apply(edit.scene);
        REQUIRE(edit.scene.getChildren(holder)[0] == moved);
    }

    SECTION("among the roots") {
        recorded = looseRoot;
        oldParent = Entity{};
        oldPosition = 2;
        ReparentEntityCommand{edit.session, edit.getRegistry(), {looseRoot}, Entity{}, 0}.apply(edit.scene);
        REQUIRE(edit.scene.getRoots()[0] == looseRoot);
    }

    SECTION("from the root") {
        recorded = looseRoot;
        oldParent = Entity{};
        oldPosition = 2;
        ReparentEntityCommand{edit.session, edit.getRegistry(), {looseRoot}, target, 0}.apply(edit.scene);
        REQUIRE(edit.scene.getParent(looseRoot) == target);
    }

    REQUIRE(edit.session.getRecords().size() == 1);
    const ReparentRecord* record = findRecord<ReparentRecord>(edit.session.getRecords(), recorded);
    REQUIRE(record != nullptr);
    CHECK(record->oldParent == oldParent);
    CHECK(record->oldPosition == oldPosition);
    CHECK(record->oldLocal.position == oldLocal.position);
    CHECK(record->oldLocal.rotation == oldLocal.rotation);
    CHECK(record->oldLocal.scale == oldLocal.scale);
    CHECK(edit.session.getTransactions().size() == 1);
    CHECK(edit.snapshot().editRevision == before + 1);
}

TEST_CASE("walking a move's records newest first puts every entity back", "[editor][edit][commands][records]") {
    EditTestScene edit;
    const Entity parent = edit.createNamed("Parent");
    const Entity a = edit.createNamed("A", parent);
    const Entity b = edit.createNamed("B", parent);
    const Entity c = edit.createNamed("C", parent);
    const Entity target = edit.createNamed("Target");
    edit.createNamed("Existing", target);
    const Entity root = edit.createNamed("Root");
    edit.createNamed("Last root");
    const std::vector<std::pair<std::string, std::uint32_t>> before = outline(edit);

    SECTION("several under another parent") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {a, c, root}, target, 1}.apply(edit.scene);
    }

    SECTION("several inside their own parent") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {a, b}, parent, 1}.apply(edit.scene);
    }

    SECTION("several to the root") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {a, b}, Entity{}, 0}.apply(edit.scene);
    }

    SECTION("several roots to the end") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {parent, root}, Entity{}, 2}.apply(edit.scene);
    }

    SECTION("a root and children between two roots") {
        ReparentEntityCommand{edit.session, edit.getRegistry(), {a, c, root}, Entity{}, 1}.apply(edit.scene);
    }

    REQUIRE(outline(edit) != before);
    CHECK(edit.session.getTransactions().size() == 1);
    const std::span<const EditRecord> records = edit.session.getRecords();
    for (std::size_t i = records.size(); i > 0; i--) {
        REQUIRE(std::holds_alternative<ReparentRecord>(records[i - 1]));
        const ReparentRecord& record = std::get<ReparentRecord>(records[i - 1]);
        if (edit.scene.getParent(record.entity) == record.oldParent) {
            REQUIRE(edit.scene.reorderChild(record.entity, record.oldPosition));
        } else if (record.oldParent.valid()) {
            REQUIRE(edit.scene.setParent(record.entity, record.oldParent, record.oldPosition));
        } else {
            REQUIRE(edit.scene.unparent(record.entity, record.oldPosition, TechEngine::ReparentMode::PreserveLocal));
        }
    }

    CHECK(outline(edit) == before);
}
