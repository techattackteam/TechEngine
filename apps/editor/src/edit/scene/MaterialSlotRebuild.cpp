#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>

#include <edit/scene/MaterialSlotRebuild.hpp>
#include <edit/session/EditRecord.hpp>

#include <string>
#include <system_error>
#include <vector>

namespace TechEngine {
    void rebuildMaterialSlots(Scene& scene, ResourceCache& cache, const ResourceHandle<SceneBytes> sceneHandle, const std::span<const Entity> entities, std::vector<DroppedMaterialsRecord>& dropped) {
        TE_CHECK(sceneHandle.valid(), "Material slots are rebuilt over a scene with no cache entry");
        std::vector<MaterialSlot> droppedSlots;
        for (const Entity entity: entities) {
            if (!scene.contains(entity) || !scene.hasComponent<MeshRenderer>(entity)) {
                continue;
            }
            MeshRenderer& renderer = scene.getComponent<MeshRenderer>(entity);
            const Mesh* mesh = cache.resolve(renderer.mesh.handle);
            if (mesh == nullptr) {
                continue;
            }

            droppedSlots.clear();
            renderer.rebuildSlots(*mesh, droppedSlots);
            const std::string& name = scene.getComponent<Name>(entity).value;
            for (const MaterialSlot& slot: droppedSlots) {
                TE_LOGGER_WARN("Entity {0} '{1}' dropped the material of slot '{2}', which mesh {3:#018x} no longer has", entity, name, slot.name, renderer.mesh.id.value());
            }

            if (droppedSlots.size() > 0) {
                DroppedMaterialsRecord record;
                record.entity = entity;
                for (const MaterialSlot& slot: droppedSlots) {
                    DroppedMaterial droppedMaterial;
                    droppedMaterial.slot = slot.name;
                    droppedMaterial.material = slot.material.id;
                    record.materials.push_back(droppedMaterial);
                }
                dropped.push_back(record);
            }

            for (MaterialSlot& slot: renderer.slots) {
                if (!slot.material.id.valid() || slot.material.handle.valid()) {
                    continue;
                }
                ResourceSlotId acquired;
                const std::error_code addError = cache.addDependency(sceneHandle, slot.material.id, acquired);
                if (addError) {
                    TE_LOGGER_WARN("Entity {0} '{1}' cannot hold material {2:#018x} for slot '{3}': {4}", entity, name, slot.material.id.value(), slot.name, addError.message());
                    continue;
                }
                slot.material.handle = ResourceHandle<Material>{acquired.index, acquired.generation};
            }
        }
    }

    void rebuildMaterialSlots(Scene& scene, ResourceCache& cache, const ResourceHandle<SceneBytes> sceneHandle) {
        std::vector<Entity> entities;
        if (scene.isRegistered(componentTypeId<MeshRenderer>())) {
            auto query = scene.query<Write<>, Read<MeshRenderer>>();
            query.each([&entities](const Entity entity, const MeshRenderer&) {
                entities.push_back(entity);
            });
        }
        std::vector<DroppedMaterialsRecord> dropped;
        rebuildMaterialSlots(scene, cache, sceneHandle, entities, dropped);
    }
}
