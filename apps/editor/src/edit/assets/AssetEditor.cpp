#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include "TechEngine/base/diagnostics/Log.hpp"
#include "edit/fields/FieldCollector.hpp"
#include <assets/index/AssetIndex.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <project/ProjectError.hpp>

#include <algorithm>
#include <variant>

namespace TechEngine {
    AssetEditor::AssetEditor(const EditSession& session, ResourceCache& resources, const AssetIndex& index, FileAccess& files) : m_session(&session), m_resources(&resources), m_index(&index), m_files(&files) {
    }

    void AssetEditor::updateHolds() {
        const std::span<const ResourceId> selected = m_session->getSelectedAssets();
        const std::unordered_set<ResourceId>& unsaved = m_session->getUnsavedAssets();

        for (auto held = m_held.begin(); held != m_held.end();) {
            const bool isSelected = std::ranges::find(selected, held->first) != selected.end();
            if (isSelected || unsaved.contains(held->first)) {
                ++held;
                continue;
            }
            release(held->second);
            held = m_held.erase(held);
        }

        bool isLoadNeeded = false;
        for (const ResourceId id: selected) {
            if (!m_held.contains(id) && hold(id)) {
                isLoadNeeded = true;
            }
        }
        if (!isLoadNeeded) {
            return;
        }

        const std::error_code loadError = m_resources->runLoadingPhase();
        if (loadError) {
            TE_LOGGER_WARN("Failed to load the selected assets: {0}", loadError.message());
        }
    }

    void AssetEditor::releaseAll() {
        for (const auto& [id, handle]: m_held) {
            release(handle);
        }
        m_held.clear();
    }

    void AssetEditor::collectRow(const ResourceId id, const Scene& scene, AssetRow& out) const {
        out = {};
        out.id = id;
        AssetRecord record;
        if (m_index->find(id, record)) {
            out.path = record.path;
            out.isEngineOwned = m_index->isEngineOwned(record.path);
        }

        const auto held = m_held.find(id);
        if (held == m_held.end()) {
            return;
        }
        std::visit(
            [this, &scene, &out](const auto handle) {
                const auto* payload = m_resources->resolve(handle);
                if (payload == nullptr) {
                    return;
                }
                auto copy = *payload;
                FieldCollector collector(scene, out.fields);
                visit(collector, copy);
            },
            held->second);
    }

    std::error_code AssetEditor::setField(const ResourceId, const std::uint32_t, const FieldValue&, bool& changed, FieldValue&) {
        changed = false;
        // TODO(S14-T12): refuse an asset that is not held with ReadError::UnknownResource, and an engine asset with
        // ProjectError::EditsEngineAsset. Copy the payload, and write the field with FieldSetter, whose asset form takes a
        // null handle here. A field the setter did not apply is ProjectError::FieldRefused.
        //
        // A texture must be indexed (ReadError::UnknownResource), of the field's type and not a server asset
        // (ProjectError::FieldRefused), and Ready before the replace, which would otherwise leave the material on a texture
        // that does not load. Its own handle is released after the replace, which holds the texture as a dependency.
        //
        // ResourceCache::replace checks that the entry is Ready, so a failed one must be refused before the call.
        return ProjectError::FieldRefused;
    }

    std::error_code AssetEditor::save(const ResourceId) {
        // TODO(S14-T12): write the held payload to its indexed path.
        return ReadError::UnknownResource;
    }
    bool AssetEditor::hold(ResourceId id) {
        AssetRecord record;
        if (!m_index->find(id, record)) {
            return false;
        }

        EditedHandle held;
        std::error_code requestError;
        if (record.typeTag == MATERIAL_TYPE_TAG) {
            ResourceHandle<Material> handle;
            requestError = m_resources->request(id, handle);
            held = handle;
        } else if (record.typeTag == RENDERER_SETTINGS_TYPE_TAG) {
            ResourceHandle<RendererSettings> handle;
            requestError = m_resources->request(id, handle);
            held = handle;
        } else {
            return false;
        }

        if (requestError) {
            TE_LOGGER_WARN("Failed to request the asset {0}: {1}", record.path, requestError.message());
            return false;
        }
        m_held.emplace(id, held);
        return true;
    }
    void AssetEditor::release(const EditedHandle& handle) {
        std::visit(
            [this](const auto& h) {
                m_resources->release(h);
            },
            handle);
    }
}
