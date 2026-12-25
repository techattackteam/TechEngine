#pragma once

#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneCommandBuffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <concepts>

namespace TechEngineTests {
    template<typename Component>
    concept WritableSceneComponent = requires(TechEngine::Scene& scene, const TechEngine::Entity entity) {
        { scene.getComponent<Component>(entity) } -> std::same_as<Component&>;
    };

    template<typename Component>
    concept AddableSceneComponent = requires(TechEngine::Scene& scene, const TechEngine::Entity entity) { scene.addComponent<Component>(entity); };

    template<typename Component>
    concept AddableToPendingSceneComponent = requires(TechEngine::Scene& scene, const TechEngine::PendingEntity entity) { scene.addComponent<Component>(entity); };

    template<typename Component>
    concept RemovableSceneComponent = requires(TechEngine::Scene& scene, const TechEngine::Entity entity) { scene.removeComponent<Component>(entity); };

    template<typename Component>
    concept RemovableFromPendingSceneComponent = requires(TechEngine::Scene& scene, const TechEngine::PendingEntity entity) { scene.removeComponent<Component>(entity); };

    static void registerBuiltInSceneComponents(TechEngine::ComponentRegistry& registry) {
        registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
        registry.registerComponent<TechEngine::Transform>(TechEngine::Transform::tag);
        registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
    }

    inline TechEngine::Entity createChild(TechEngine::Scene& scene, const TechEngine::Entity parent) {
        const TechEngine::Entity child = scene.createEntity();
        const bool parented = scene.setParent(child, parent, scene.getChildCount(parent));
        REQUIRE(parented);
        return child;
    }
}
