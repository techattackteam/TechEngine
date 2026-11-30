#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/light/DirectionalLight.hpp>
#include <TechEngine/core/light/PointLight.hpp>
#include <TechEngine/core/light/SpotLight.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>

#include <scene/SceneTestRegistry.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <system_error>
#include <vector>

using TechEngine::ComponentRegistry;
using TechEngine::DirectionalLight;
using TechEngine::Entity;
using TechEngine::PointLight;
using TechEngine::ResourceId;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngine::SpotLight;
using TechEngine::Vec3;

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

    const DirectionalLight light = saveAndLoad(saved);

    CHECK(light.color == saved.color);
    CHECK(light.illuminance == saved.illuminance);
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
