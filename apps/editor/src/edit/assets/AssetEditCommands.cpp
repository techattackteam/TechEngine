#include <edit/assets/AssetEditCommands.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/session/EditSession.hpp>

#include <utility>

namespace TechEngine {
    SelectAssetsCommand::SelectAssetsCommand(EditSession& session, std::vector<ResourceId> assets, const std::uint64_t sequence) : m_session(&session), m_assets(std::move(assets)), m_sequence(sequence) {
    }

    void SelectAssetsCommand::apply(Scene&) {
        m_session->setAssetSelection(std::move(m_assets), m_sequence);
    }

    EditAssetFieldCommand::EditAssetFieldCommand(EditSession& session, AssetEditor& editor, const ResourceId asset, const std::uint32_t field, FieldValue value, const std::uint64_t gesture)
        : m_session(&session), m_editor(&editor), m_asset(asset), m_field(field), m_value(std::move(value)), m_gesture(gesture) {
    }

    void EditAssetFieldCommand::apply(Scene&) {
        // TODO(S14-T12): set the field through m_editor, and warn on its error. When it changed, record an
        // AssetFieldEditRecord in a transaction of m_gesture and mark the asset unsaved. The scene's edit revision stays,
        // because the scene did not change, so SceneEdit does not fit here.
    }
}
