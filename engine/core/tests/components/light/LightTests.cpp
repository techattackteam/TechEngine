#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <scene/SceneTestRegistry.hpp>
#include <serialization/FieldRecorder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <system_error>
#include <vector>

using TechEngine::ComponentFlag;
using TechEngine::ComponentRegistry;
using TechEngine::DirectionalLight;
using TechEngine::Entity;
using TechEngine::FieldLabels;
using TechEngine::PointLight;
using TechEngine::ResourceId;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngine::SkyLight;
using TechEngine::SpotCone;
using TechEngine::SpotLight;
using TechEngine::Vec3;
using TechEngine::Writer;
using TechEngineTests::FieldRecorder;
using TechEngineTests::RecordedField;

static constexpr ResourceId LIGHT_SCENE_ID{0x5EC0FFEE0000110A};

template<typename Light>
static ComponentRegistry& registerLightComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<Light>(Light::tag);
    return registry;
}

template<typename Light>
static Light saveAndLoad(const Light& saved) {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerLightComponents<Light>(registry));
        source.addComponent<Light>(source.createEntity(), saved);
        SceneAsset{LIGHT_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    Scene loaded(registerLightComponents<Light>(registry));
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    REQUIRE(loaded.hasComponent<Light>(roots[0]));
    return loaded.getComponent<Light>(roots[0]);
}

TEST_CASE("a scene saves and loads every DirectionalLight field", "[core][light][scene]") {
    DirectionalLight saved;
    saved.color = Vec3(1.0f, 0.9f, 0.75f);
    saved.illuminance = 100000.0f;
    saved.angularDiameter = 1.5f;
    saved.sun = false;

    const DirectionalLight light = saveAndLoad(saved);

    CHECK(light.color == saved.color);
    CHECK(light.illuminance == saved.illuminance);
    CHECK(light.angularDiameter == saved.angularDiameter);
    CHECK(light.sun == saved.sun);
}

TEST_CASE("a new DirectionalLight is a sun with the real sun's angular diameter", "[core][light]") {
    const DirectionalLight light;

    CHECK(light.sun);
    CHECK(light.angularDiameter == 0.53f);
}

static Entity createChild(Scene& scene, const Entity parent) {
    const Entity child = scene.createEntity();
    const bool parented = scene.setParent(child, parent, scene.getChildren(parent).size());
    REQUIRE(parented);
    return child;
}

static void addDirectionalLight(Scene& scene, const Entity entity, const bool sun) {
    DirectionalLight light;
    light.sun = sun;
    scene.addComponent<DirectionalLight>(entity, light);
}

TEST_CASE("the sun is the first entity in hierarchy order whose DirectionalLight has sun set", "[core][light]") {
    ComponentRegistry registry;
    Scene scene(registerLightComponents<DirectionalLight>(registry));
    const Entity first = scene.createEntity();
    const Entity second = scene.createEntity();
    const Entity notSun = createChild(scene, first);
    const Entity deep = createChild(scene, createChild(scene, first));
    const Entity laterSibling = createChild(scene, first);
    addDirectionalLight(scene, notSun, false);
    addDirectionalLight(scene, laterSibling, true);
    addDirectionalLight(scene, second, true);

    SECTION("a later child of the first root wins over the second root") {
        Entity sun;
        CHECK(ComponentFlag::findFirst(scene, &DirectionalLight::sun, sun));
        CHECK(sun == laterSibling);
        CHECK(ComponentFlag::count(scene, &DirectionalLight::sun) == 2);
    }

    SECTION("a light deeper in an earlier subtree wins over a later sibling of its ancestor") {
        addDirectionalLight(scene, deep, true);

        Entity sun;
        CHECK(ComponentFlag::findFirst(scene, &DirectionalLight::sun, sun));
        CHECK(sun == deep);
        CHECK(ComponentFlag::count(scene, &DirectionalLight::sun) == 3);
    }

    SECTION("the only light with sun set wins wherever it sits") {
        scene.getComponent<DirectionalLight>(laterSibling).sun = false;

        Entity sun;
        CHECK(ComponentFlag::findFirst(scene, &DirectionalLight::sun, sun));
        CHECK(sun == second);
        CHECK(ComponentFlag::count(scene, &DirectionalLight::sun) == 1);
    }
}

TEST_CASE("a scene whose directional lights all have sun cleared has no sun, and the out entity is left as it was", "[core][light]") {
    ComponentRegistry registry;
    Scene scene(registerLightComponents<DirectionalLight>(registry));
    const Entity lit = scene.createEntity();
    addDirectionalLight(scene, lit, false);
    addDirectionalLight(scene, scene.createEntity(), false);

    Entity sun = lit;
    CHECK_FALSE(ComponentFlag::findFirst(scene, &DirectionalLight::sun, sun));
    CHECK(sun == lit);
    CHECK(ComponentFlag::count(scene, &DirectionalLight::sun) == 0);
}

TEST_CASE("a scene whose registry has no DirectionalLight type has no sun", "[core][light]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    scene.createEntity();

    Entity sun;
    CHECK_FALSE(ComponentFlag::findFirst(scene, &DirectionalLight::sun, sun));
    CHECK(ComponentFlag::count(scene, &DirectionalLight::sun) == 0);
}

TEST_CASE("a scene saves and loads every PointLight field", "[core][light][scene]") {
    PointLight saved;
    saved.color = Vec3(0.25f, 0.5f, 1.0f);
    saved.luminousPower = 1700.0f;
    saved.range = 4.5f;

    const PointLight light = saveAndLoad(saved);

    CHECK(light.color == saved.color);
    CHECK(light.luminousPower == saved.luminousPower);
    CHECK(light.range == saved.range);
}

TEST_CASE("a scene saves and loads every SpotLight field", "[core][light][scene]") {
    SpotLight saved;
    saved.color = Vec3(1.0f, 0.5f, 0.125f);
    saved.luminousPower = 2400.0f;
    saved.range = 12.0f;
    saved.innerConeAngle = 20.0f;
    saved.outerConeAngle = 35.0f;

    const SpotLight light = saveAndLoad(saved);

    CHECK(light.color == saved.color);
    CHECK(light.luminousPower == saved.luminousPower);
    CHECK(light.range == saved.range);
    CHECK(light.innerConeAngle == saved.innerConeAngle);
    CHECK(light.outerConeAngle == saved.outerConeAngle);
}

TEST_CASE("a scene saves and loads every SkyLight field", "[core][light][scene]") {
    SkyLight saved;
    saved.image = TechEngine::AssetRef<TechEngine::Texture>{ResourceId{0x5C7000000000000A}, {}};
    saved.intensity = 30000.0f;
    saved.drawAsBackground = false;
    saved.active = false;

    const SkyLight light = saveAndLoad(saved);

    CHECK(light.image.id == saved.image.id);
    CHECK(light.intensity == saved.intensity);
    CHECK(light.drawAsBackground == saved.drawAsBackground);
    CHECK(light.active == saved.active);
}

template<typename Light, bool Light::* Flag>
static void checkTwoFlaggedLoadWarnsOnce() {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        TechEngineTests::registerBuiltInSceneComponents(registry);
        registry.registerComponent<Light, Flag>(Light::tag);
        Scene source(registry);
        source.addComponent<Light>(source.createEntity(), Light{});
        source.addComponent<Light>(source.createEntity(), Light{});
        SceneAsset{LIGHT_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<Light, Flag>(Light::tag);
    Scene loaded(registry);
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SceneAsset asset;
    REQUIRE(!asset.read(bytes, loaded));
    CHECK(logs.getMessages().size() == 1);
    CHECK(ComponentFlag::count(loaded, Flag) == 2);
}

template<typename Light, bool Light::* Flag>
static void checkOneFlaggedLoadDoesNotWarn() {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        TechEngineTests::registerBuiltInSceneComponents(registry);
        registry.registerComponent<Light, Flag>(Light::tag);
        Scene source(registry);
        Light cleared;
        cleared.*Flag = false;
        source.addComponent<Light>(source.createEntity(), Light{});
        source.addComponent<Light>(source.createEntity(), cleared);
        SceneAsset{LIGHT_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<Light, Flag>(Light::tag);
    Scene loaded(registry);
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SceneAsset asset;
    REQUIRE(!asset.read(bytes, loaded));
    CHECK(logs.getMessages().empty());
}

TEST_CASE("a loaded scene with two suns or two active sky lights warns once and keeps both", "[core][light][scene][flag]") {
    checkTwoFlaggedLoadWarnsOnce<DirectionalLight, &DirectionalLight::sun>();
    checkTwoFlaggedLoadWarnsOnce<SkyLight, &SkyLight::active>();
}

TEST_CASE("a loaded scene with one sun or one active sky light does not warn", "[core][light][scene][flag]") {
    checkOneFlaggedLoadDoesNotWarn<DirectionalLight, &DirectionalLight::sun>();
    checkOneFlaggedLoadDoesNotWarn<SkyLight, &SkyLight::active>();
}

TEST_CASE("a new SkyLight is active, draws as the background, names no image and leaves the image unscaled", "[core][light]") {
    const SkyLight light;

    CHECK(light.active);
    CHECK(light.drawAsBackground);
    CHECK(light.image.id == ResourceId{});
    CHECK(light.intensity == 1.0f);
}

template<typename Light>
static FieldRecorder recordFields() {
    Light light;
    FieldRecorder recorder;
    visit(recorder, light);
    return recorder;
}

template<typename Light>
static void checkColorFieldFirst() {
    const FieldRecorder recorder = recordFields<Light>();

    REQUIRE(!recorder.fields.empty());
    CHECK(recorder.fields[0] == RecordedField{"color", "vec3"});
    CHECK(recorder.recordedLabels[0].color);
    CHECK(recorder.recordedLabels[0].min == 0.0f);
    CHECK(recorder.recordedLabels[0].max == 1.0f);
    for (std::size_t i = 1; i < recorder.fields.size(); i++) {
        CHECK(recorder.fields[i].name.find("color") == std::string::npos);
        CHECK_FALSE(recorder.recordedLabels[i].color);
    }
}

template<typename Light>
static void checkFloatFieldsHaveRanges() {
    const FieldRecorder recorder = recordFields<Light>();

    REQUIRE(recorder.recordedLabels.size() == recorder.fields.size());
    for (std::size_t i = 0; i < recorder.fields.size(); i++) {
        if (recorder.fields[i].kind != "float") {
            continue;
        }
        INFO(recorder.fields[i].name);
        const FieldLabels& labels = recorder.recordedLabels[i];
        CHECK(labels.min < labels.max);
        CHECK(labels.min >= 0.0f);
    }
}

template<typename Light>
static void checkEveryFieldHasTooltip() {
    const FieldRecorder recorder = recordFields<Light>();

    REQUIRE(recorder.recordedLabels.size() == recorder.fields.size());
    for (std::size_t i = 0; i < recorder.fields.size(); i++) {
        INFO(recorder.fields[i].name);
        CHECK_FALSE(recorder.recordedLabels[i].tooltip.empty());
    }
}

static SpotCone coneOf(const float innerConeAngle, const float outerConeAngle) {
    SpotLight light;
    light.innerConeAngle = innerConeAngle;
    light.outerConeAngle = outerConeAngle;
    return light.getCone();
}

TEST_CASE("a spot light's cone is its own angles when they already make one", "[core][light][cone]") {
    const std::vector<SpotCone> valid{{0.0f, 45.0f}, {20.0f, 45.0f}, {0.0f, 1.0f}, {0.0f, SpotLight::MIN_OUTER_CONE_ANGLE}, {80.0f, SpotLight::MAX_OUTER_CONE_ANGLE}};
    for (const SpotCone& angles: valid) {
        INFO("inner " << angles.innerAngle << ", outer " << angles.outerAngle);
        const SpotCone cone = coneOf(angles.innerAngle, angles.outerAngle);
        CHECK(cone.innerAngle == angles.innerAngle);
        CHECK(cone.outerAngle == angles.outerAngle);
    }
}

TEST_CASE("a zero, tiny or negative outer angle is the narrowest cone, and one past 90 degrees is the widest", "[core][light][cone]") {
    for (const float outer: {0.0f, 0.25f, -5.0f, -1000.0f}) {
        INFO("outer " << outer);
        const SpotCone cone = coneOf(0.0f, outer);
        CHECK(cone.outerAngle == SpotLight::MIN_OUTER_CONE_ANGLE);
        CHECK(cone.innerAngle == 0.0f);
    }

    const SpotCone widest = coneOf(10.0f, 170.0f);
    CHECK(widest.outerAngle == SpotLight::MAX_OUTER_CONE_ANGLE);
    CHECK(widest.innerAngle == 10.0f);
}

TEST_CASE("an inner angle that meets or passes the outer one stops just inside it, and the outer angle does not move", "[core][light][cone]") {
    const std::vector<SpotCone> reversed{{45.0f, 45.0f}, {60.0f, 45.0f}, {44.95f, 45.0f}, {90.0f, 90.0f}, {1.0f, 1.0f}, {90.0f, 0.5f}};
    for (const SpotCone& angles: reversed) {
        INFO("inner " << angles.innerAngle << ", outer " << angles.outerAngle);
        const SpotCone cone = coneOf(angles.innerAngle, angles.outerAngle);
        CHECK(cone.outerAngle == angles.outerAngle);
        CHECK(cone.innerAngle == Catch::Approx(angles.outerAngle - SpotLight::MIN_CONE_FADE_ANGLE));
    }
}

TEST_CASE("whatever a spot light's two angles hold, its cone fades from an inner angle to a wider outer one", "[core][light][cone]") {
    const std::vector<float> angles{-1000.0f, -5.0f, 0.0f, 0.05f, 0.45f, 0.5f, 0.55f, 1.0f, 45.0f, 89.95f, 90.0f, 170.0f, 1e6f};
    for (const float inner: angles) {
        for (const float outer: angles) {
            INFO("inner " << inner << ", outer " << outer);
            const SpotCone cone = coneOf(inner, outer);
            CHECK(cone.innerAngle >= 0.0f);
            CHECK(cone.outerAngle >= SpotLight::MIN_OUTER_CONE_ANGLE);
            CHECK(cone.outerAngle <= SpotLight::MAX_OUTER_CONE_ANGLE);
            CHECK(cone.outerAngle - cone.innerAngle > SpotLight::MIN_CONE_FADE_ANGLE * 0.99f);
        }
    }
}

TEST_CASE("a spot light's two angle ranges stop at each other, and never close whatever the angles hold", "[core][light][cone][labels]") {
    SpotLight light;
    light.innerConeAngle = 20.0f;
    light.outerConeAngle = 45.0f;
    FieldRecorder recorder;
    visit(recorder, light);
    REQUIRE(recorder.recordedLabels.size() == 5);
    CHECK(recorder.recordedLabels[3].max == Catch::Approx(45.0f - SpotLight::MIN_CONE_FADE_ANGLE));
    CHECK(recorder.recordedLabels[4].min == Catch::Approx(20.0f + SpotLight::MIN_CONE_FADE_ANGLE));

    const std::vector<float> angles{-5.0f, 0.0f, 0.5f, 89.9f, 90.0f, 170.0f};
    for (const float inner: angles) {
        for (const float outer: angles) {
            INFO("inner " << inner << ", outer " << outer);
            SpotLight extreme;
            extreme.innerConeAngle = inner;
            extreme.outerConeAngle = outer;
            FieldRecorder extremeRecorder;
            visit(extremeRecorder, extreme);
            CHECK(extremeRecorder.recordedLabels[3].min < extremeRecorder.recordedLabels[3].max);
            CHECK(extremeRecorder.recordedLabels[4].min < extremeRecorder.recordedLabels[4].max);
        }
    }
}

TEST_CASE("a scene keeps a spot light's reversed angles as written, and the loaded light still has a cone", "[core][light][cone][scene]") {
    SpotLight saved;
    saved.innerConeAngle = 60.0f;
    saved.outerConeAngle = 45.0f;

    const SpotLight light = saveAndLoad(saved);

    CHECK(light.innerConeAngle == 60.0f);
    CHECK(light.outerConeAngle == 45.0f);
    const SpotCone cone = light.getCone();
    CHECK(cone.outerAngle == 45.0f);
    CHECK(cone.innerAngle < cone.outerAngle);
}

TEST_CASE("every field of a light explains itself in a tooltip", "[core][light][labels]") {
    checkEveryFieldHasTooltip<DirectionalLight>();
    checkEveryFieldHasTooltip<PointLight>();
    checkEveryFieldHasTooltip<SpotLight>();
    checkEveryFieldHasTooltip<SkyLight>();
}

TEST_CASE("a light's colour is one colour field, drawn as one picker", "[core][light][labels]") {
    checkColorFieldFirst<DirectionalLight>();
    checkColorFieldFirst<PointLight>();
    checkColorFieldFirst<SpotLight>();
}

TEST_CASE("every float field of a light carries a range that starts at zero or above", "[core][light][labels]") {
    checkFloatFieldsHaveRanges<DirectionalLight>();
    checkFloatFieldsHaveRanges<PointLight>();
    checkFloatFieldsHaveRanges<SpotLight>();
    checkFloatFieldsHaveRanges<SkyLight>();
}

TEST_CASE("a light still writes the bytes it wrote with three colour fields, so a saved scene loads", "[core][light][labels]") {
    SpotLight light;
    light.color = Vec3(1.0f, 0.5f, 0.125f);
    light.luminousPower = 2400.0f;
    light.range = 12.0f;
    light.innerConeAngle = 20.0f;
    light.outerConeAngle = 35.0f;
    std::vector<std::byte> visited;
    Writer visitWriter{visited};
    visitWriter.field(light);

    std::vector<std::byte> handWritten;
    Writer handWriter{handWritten};
    handWriter.write(light.color.r);
    handWriter.write(light.color.g);
    handWriter.write(light.color.b);
    handWriter.write(light.luminousPower);
    handWriter.write(light.range);
    handWriter.write(light.innerConeAngle);
    handWriter.write(light.outerConeAngle);

    CHECK(visited == handWritten);
}
