#include <TechEngine/base/diagnostics/Log.hpp>

#include <edit/assets/AssetEditCommands.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/session/EditSession.hpp>

#include <system_error>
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
        bool changed = false;
        FieldValue oldValue;
        const std::error_code error = m_editor->setField(m_asset, m_field, m_value, changed, oldValue);

        if (error) {
            TE_LOGGER_WARN("Failed to edit field {0} of asset {1:#018x}: {2}", m_field, m_asset.value(), error.message());
            return;
        }

        if (!changed) {
            return;
        }

        m_session->beginTransaction(m_gesture);
        m_session->record(AssetFieldEditRecord{m_asset, m_field, std::move(oldValue)});
        m_session->commitTransaction();
        m_session->markAssetUnsaved(m_asset);
    }
}
