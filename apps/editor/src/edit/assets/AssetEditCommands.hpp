#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

#include <edit/fields/FieldValue.hpp>

#include <cstdint>
#include <vector>

namespace TechEngine {
    class AssetEditor;
    class EditSession;

    class SelectAssetsCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        std::vector<ResourceId> m_assets;
        std::uint64_t m_sequence = 0;

    public:
        SelectAssetsCommand(EditSession& session, std::vector<ResourceId> assets, std::uint64_t sequence);

        void apply(Scene& scene) override;
    };

    // Edits a field of the asset itself. SetAssetFieldCommand sets which asset a component's field names.
    class EditAssetFieldCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        AssetEditor* m_editor = nullptr;
        ResourceId m_asset;
        std::uint32_t m_field = 0;
        FieldValue m_value;
        std::uint64_t m_gesture = 0;

    public:
        // The frames of one drag share a gesture, which leaves them one undo step; 0 is an edit of its own.
        EditAssetFieldCommand(EditSession& session, AssetEditor& editor, ResourceId asset, std::uint32_t field, FieldValue value, std::uint64_t gesture = 0);

        void apply(Scene& scene) override;
    };
}
