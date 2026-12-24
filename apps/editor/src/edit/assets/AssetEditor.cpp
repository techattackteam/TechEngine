#include <TechEngine/core/material/Material.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <project/ProjectError.hpp>

namespace TechEngine {
    AssetEditor::AssetEditor(const EditSession& session, ResourceCache& resources, const AssetIndex& index, FileAccess& files) : m_session(&session), m_resources(&resources), m_index(&index), m_files(&files) {
    }

    void AssetEditor::updateHolds() {
        // TODO(S14-T12): the index's type tag says which handle type to request, and any other type is not held. Run the
        // loading phase only when something was requested, and warn on its error, which the cache does not log. An asset
        // that fails to load stays held, or every publish would load it and log its error again.
    }

    void AssetEditor::releaseAll() {
        // TODO(S14-T12): release every held handle and empty m_held.
    }

    void AssetEditor::collectRow(const ResourceId id, const Scene&, AssetRow& out) const {
        out = {};
        out.id = id;
        // TODO(S14-T12): fill the path and isEngineOwned from the index, and the fields with a FieldCollector over the held
        // payload. visit takes a mutable value, and the collector never writes to it.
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
}
