#pragma once

#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <cstddef>

namespace TechEngine {
    class ComponentFlag {
    public:
        // When several entities set the flag, the first in hierarchy order wins.
        template<typename Component>
        static bool findFirst(const Scene& scene, bool Component::* flag, Entity& out) {
            std::size_t setCount = 0;
            Entity firstFound;
            if (scene.isRegistered(componentTypeId<Component>())) {
                auto query = scene.query<Write<>, Read<Component>>();
                query.each([&](const Entity entity, const Component& candidate) {
                    if (!(candidate.*flag)) {
                        return;
                    }
                    if (setCount == 0) {
                        firstFound = entity;
                    }
                    setCount++;
                });
            }

            if (setCount == 0) {
                return false;
            }

            out = firstFound;
            if (setCount > 1) {
                for (const Entity root: scene.getRoots()) {
                    if (findFirstBelow(scene, flag, root, out)) {
                        break;
                    }
                }
            }
            return true;
        }

        template<typename Component>
        static std::size_t count(const Scene& scene, bool Component::* flag) {
            if (!scene.isRegistered(componentTypeId<Component>())) {
                return 0;
            }
            std::size_t setCount = 0;
            auto query = scene.query<Write<>, Read<Component>>();
            query.each([&](const Entity, const Component& candidate) {
                if (candidate.*flag) {
                    setCount++;
                }
            });
            return setCount;
        }

    private:
        template<typename Component>
        static bool findFirstBelow(const Scene& scene, bool Component::* flag, const Entity entity, Entity& out) {
            if (scene.hasComponent<Component>(entity) && scene.getComponent<Component>(entity).*flag) {
                out = entity;
                return true;
            }
            for (const Entity child: scene.getChildren(entity)) {
                if (findFirstBelow(scene, flag, child, out)) {
                    return true;
                }
            }
            return false;
        }
    };
}
