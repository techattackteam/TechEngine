#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/session/EditTestScene.hpp>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

using TechEngine::AddComponentCommand;
using TechEngine::Camera;
using TechEngine::ComponentRegistry;
using TechEngine::ComponentTypeId;
using TechEngine::DirectionalLight;
using TechEngine::EditRecord;
using TechEngine::Entity;
using TechEngine::FieldEditRecord;
using TechEngine::FieldValue;
using TechEngine::Scene;
using TechEngine::SetFieldCommand;
using TechEngine::SkyLight;
using TechEngineTests::findRecord;

struct CameraMain {
    using Component = Camera;
    static constexpr bool Camera::* flag = &Camera::main;
};

struct DirectionalLightSun {
    using Component = DirectionalLight;
    static constexpr bool DirectionalLight::* flag = &DirectionalLight::sun;
};

struct SkyLightActive {
    using Component = SkyLight;
    static constexpr bool SkyLight::* flag = &SkyLight::active;
};

template<typename Flag>
struct FlaggedEditScene {
    using Component = typename Flag::Component;

    ComponentRegistry registry;
    Scene scene;
    TechEngine::EditSession session;

    FlaggedEditScene() : scene(registerFlaggedComponents(registry)) {
    }

    static ComponentRegistry& registerFlaggedComponents(ComponentRegistry& registry) {
        TechEngineTests::registerEditComponents(registry);
        registry.registerComponent<Component, Flag::flag>(Component::tag);
        return registry;
    }

    static ComponentTypeId type() {
        return TechEngine::componentTypeId<Component>();
    }

    std::uint32_t flagField() const {
        const TechEngine::ComponentTypeRecord* record = registry.find(type());
        REQUIRE(record != nullptr);
        return record->flagField;
    }

    Entity create(const bool set) {
        const Entity entity = scene.createEntity();
        Component component;
        component.*Flag::flag = set;
        scene.addComponent<Component>(entity, component);
        return entity;
    }

    void setFlag(std::vector<Entity> entities, const bool set) {
        SetFieldCommand command{session, registry, std::move(entities), type(), flagField(), FieldValue{set}};
        command.apply(scene);
    }

    void add(std::vector<Entity> entities) {
        AddComponentCommand command{session, registry, std::move(entities), type()};
        command.apply(scene);
    }

    bool isSet(const Entity entity) const {
        return scene.getComponent<Component>(entity).*Flag::flag;
    }

    std::size_t countSet() const {
        return TechEngine::ComponentFlag::count(scene, Flag::flag);
    }
};

TEMPLATE_TEST_CASE("ticking the flag on one entity turns it off on the one that had it and records both in the same edit", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity previous = edit.create(true);
    const Entity next = edit.create(false);
    const Entity other = edit.create(false);

    edit.setFlag({next}, true);

    CHECK(edit.isSet(next));
    CHECK_FALSE(edit.isSet(previous));
    CHECK_FALSE(edit.isSet(other));
    const std::span<const EditRecord> records = edit.session.getRecords();
    REQUIRE(records.size() == 2);
    const FieldEditRecord* turnedOn = findRecord<FieldEditRecord>(records, next);
    REQUIRE(turnedOn != nullptr);
    CHECK(turnedOn->component == edit.type());
    CHECK(turnedOn->field == edit.flagField());
    CHECK(turnedOn->oldValue == FieldValue{false});
    const FieldEditRecord* turnedOff = findRecord<FieldEditRecord>(records, previous);
    REQUIRE(turnedOff != nullptr);
    CHECK(turnedOff->component == edit.type());
    CHECK(turnedOff->field == edit.flagField());
    CHECK(turnedOff->oldValue == FieldValue{true});
    CHECK(findRecord<FieldEditRecord>(records, other) == nullptr);
    REQUIRE(edit.session.getTransactions().size() == 1);
    CHECK(edit.session.getTransactions()[0].recordCount == 2);
}

TEMPLATE_TEST_CASE("ticking the flag on an entity in a loaded scene where several have it leaves only that one, recording each one turned off", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity first = edit.create(true);
    const Entity second = edit.create(true);
    const Entity target = edit.create(true);

    edit.setFlag({target}, true);

    CHECK(edit.isSet(target));
    CHECK(edit.countSet() == 1);
    const std::span<const EditRecord> records = edit.session.getRecords();
    REQUIRE(records.size() == 2);
    CHECK(findRecord<FieldEditRecord>(records, target) == nullptr);
    CHECK(findRecord<FieldEditRecord>(records, first) != nullptr);
    CHECK(findRecord<FieldEditRecord>(records, second) != nullptr);
}

TEMPLATE_TEST_CASE("ticking the flag on the entity that already has it records nothing", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity holder = edit.create(true);
    edit.create(false);

    edit.setFlag({holder}, true);

    CHECK(edit.isSet(holder));
    CHECK(edit.session.getRecords().empty());
}

TEMPLATE_TEST_CASE("ticking the flag on several selected entities is refused with a warning and changes nothing", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity holder = edit.create(true);
    const Entity first = edit.create(false);
    const Entity second = edit.create(false);
    const TechEngineTests::LogCaptureGuard warnings{TechEngine::Level::Warn};

    edit.setFlag({first, second}, true);

    CHECK(edit.isSet(holder));
    CHECK_FALSE(edit.isSet(first));
    CHECK_FALSE(edit.isSet(second));
    CHECK(edit.session.getRecords().empty());
    CHECK(warnings.getMessages().size() == 1);
}

TEMPLATE_TEST_CASE("ticking the flag on an entity without the component, or on a destroyed one, is refused with a warning and changes nothing", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity holder = edit.create(true);
    Entity target;

    SECTION("an entity without the component") {
        target = edit.scene.createEntity();
    }

    SECTION("a destroyed entity") {
        target = edit.create(false);
        REQUIRE(edit.scene.destroyEntity(target));
    }

    const TechEngineTests::LogCaptureGuard warnings{TechEngine::Level::Warn};
    edit.setFlag({target}, true);

    CHECK(edit.isSet(holder));
    CHECK(edit.countSet() == 1);
    CHECK(edit.session.getRecords().empty());
    CHECK(warnings.getMessages().size() == 1);
}

TEMPLATE_TEST_CASE("unticking the flag on the entity that has it leaves the scene with none", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity holder = edit.create(true);

    edit.setFlag({holder}, false);

    CHECK_FALSE(edit.isSet(holder));
    CHECK(edit.countSet() == 0);
    REQUIRE(edit.session.getRecords().size() == 1);
    const FieldEditRecord* record = findRecord<FieldEditRecord>(edit.session.getRecords(), holder);
    REQUIRE(record != nullptr);
    CHECK(record->oldValue == FieldValue{true});
}

TEMPLATE_TEST_CASE("the first component of its type added to a scene has the flag", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity entity = edit.scene.createEntity();

    edit.add({entity});

    REQUIRE(edit.scene.template hasComponent<typename TestType::Component>(entity));
    CHECK(edit.isSet(entity));
}

TEMPLATE_TEST_CASE("a component added to a scene where another has the flag starts with it cleared", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity holder = edit.create(true);
    const Entity entity = edit.scene.createEntity();

    edit.add({entity});

    REQUIRE(edit.scene.template hasComponent<typename TestType::Component>(entity));
    CHECK_FALSE(edit.isSet(entity));
    CHECK(edit.isSet(holder));
}

TEMPLATE_TEST_CASE("a component added beside one whose flag is clear keeps its own flag", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const Entity cleared = edit.create(false);
    const Entity entity = edit.scene.createEntity();

    edit.add({entity});

    CHECK(edit.isSet(entity));
    CHECK_FALSE(edit.isSet(cleared));
}

TEMPLATE_TEST_CASE("adding the component to several entities at once leaves exactly one with the flag, the first added", "[editor][edit][commands][flag]", CameraMain, DirectionalLightSun, SkyLightActive) {
    FlaggedEditScene<TestType> edit;
    const std::vector<Entity> entities{edit.scene.createEntity(), edit.scene.createEntity(), edit.scene.createEntity()};

    edit.add(entities);

    CHECK(edit.countSet() == 1);
    CHECK(edit.isSet(entities[0]));
    CHECK_FALSE(edit.isSet(entities[1]));
    CHECK_FALSE(edit.isSet(entities[2]));
}
