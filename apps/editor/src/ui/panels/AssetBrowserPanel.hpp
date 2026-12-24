#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>

#include <ui/creators/AssetCreator.hpp>
#include <ui/panels/Panel.hpp>
#include <ui/widgets/TextEditField.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

struct ImGuiMultiSelectIO;
struct ImGuiTextBuffer;

namespace TechEngine {
    class EditorCommands;
    class HierarchyPanel;
    struct ListedEntry;

    class AssetBrowserPanel final : public Panel {
    private:
        EditorCommands* m_commands = nullptr;
        HierarchyPanel* m_hierarchy = nullptr;
        std::function<void(ResourceId scene, std::string path)> m_openScene;
        std::vector<std::unique_ptr<AssetCreator>> m_creators;
        // Read from the layout before any listing arrives, so it may name a folder that is gone.
        std::string m_openFolder;
        // Indices into the snapshot's listing, valid only while its revision is m_listedRevision.
        std::vector<std::size_t> m_contents;
        std::uint64_t m_listedRevision = 0;
        std::string m_pendingFolder;

        std::vector<std::string> m_selection;
        // The newest selection sequence m_selection agrees with, sent from here or seen in a snapshot.
        std::uint64_t m_selectionSequence = 0;
        bool m_isSelectionUnsent = false;

        bool m_createRequested = false;
        // Points into m_creators while the dialog is open.
        AssetCreator* m_activeCreator = nullptr;
        CreateContext m_createContext;
        std::string m_createName;
        TextEditField m_createNameField;
        bool m_deleteRequested = false;
        std::vector<std::string> m_deletePaths;
        std::error_code m_previewSubmitError;
        std::uint64_t m_deleteSequence = 0;

    public:
        AssetBrowserPanel(EditorCommands& commands, HierarchyPanel& hierarchy, std::function<void(ResourceId scene, std::string path)> openScene);

        // Call before the layout loads, or the remembered folder is never read. ImGui keeps this panel's address,
        // so the panel must not move afterwards.
        void registerSettings();

        const std::string& getOpenFolder() const;

        // Paths, in click order.
        const std::vector<std::string>& getSelection() const;

        void readSettingsLine(std::string_view line);

        void writeSettings(ImGuiTextBuffer& out) const;

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        void adoptListing(const EditorSnapshot& snapshot);

        void adoptSelection(const EditorSnapshot& snapshot);

        void openFolder(const EditorSnapshot& snapshot, std::string folder);

        void drawTree(const EditorSnapshot& snapshot);

        void drawTreeNode(const EditorSnapshot& snapshot, std::string_view folder);

        void drawBreadcrumbs(const EditorSnapshot& snapshot);

        void drawGrid(const EditorSnapshot& snapshot);

        void drawTile(const EditorSnapshot& snapshot, std::size_t item);

        void drawBadge(const ListedEntry& entry, ImVec2 min, ImVec2 max) const;

        void drawTileMenu(const EditorSnapshot& snapshot);

        void drawGridMenu(const EditorSnapshot& snapshot);

        void drawCreateEntries(const CreateContext& context);

        void openCreateDialog(AssetCreator& creator, CreateContext context);

        // The first free output for name, or empty when name is not valid. Only what is free now: the create takes its
        // name when it runs.
        std::string findCreateOutput(const EditorSnapshot& snapshot, std::string_view name) const;

        void drawCreateDialog(const EditorSnapshot& snapshot);

        void openDeleteDialog(std::vector<std::string> paths);

        void drawDeleteDialog(const EditorSnapshot& snapshot);

        void applySelectionRequests(const EditorSnapshot& snapshot, ImGuiMultiSelectIO* io);

        void sendSelection(const EditorSnapshot& snapshot);

        // With the grid's flags, EndMultiSelect returns a lone clear only for a click on empty space: a click on a tile
        // clears and then selects a range.
        static bool isOnlyClear(const ImGuiMultiSelectIO* io);

        bool isSelected(std::string_view path) const;

        // The selected paths when entry is selected, else entry's path alone.
        void beginTileDrag(const EditorSnapshot& snapshot, const ListedEntry& entry, bool selected);

        // The last line ends in "..." when the label does not fit.
        static void wrapLabel(std::string_view label, float maxWidth, std::vector<std::string>& out);
    };
}
