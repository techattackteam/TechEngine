#pragma once

#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <cstddef>
#include <vector>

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

        // False, changing nothing, when entity has no Component. Sets wasSet to the flag's value before the call, and
        // fills cleared with every other entity whose flag it turned off, so an editor can record each one in the same edit.
        template<typename Component>
        static bool setOnly(Scene& scene, bool Component::* flag, const Entity entity, bool& wasSet, std::vector<Entity>& cleared) {
            if (!scene.isRegistered(componentTypeId<Component>()) || !scene.contains(entity) || !scene.hasComponent<Component>(entity)) {
                return false;
            }

            auto query = scene.query<Write<Component>, Read<>>();
            query.each([&](const Entity candidateEntity, Component& candidate) {
                if (candidateEntity == entity) {
                    wasSet = candidate.*flag;
                    candidate.*flag = true;
                } else if (candidate.*flag) {
                    candidate.*flag = false;
                    cleared.push_back(candidateEntity);
                }
            });
            return true;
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
