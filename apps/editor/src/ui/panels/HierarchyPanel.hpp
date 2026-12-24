#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <ui/panels/Panel.hpp>
#include <ui/widgets/TextEditField.hpp>

#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

struct ImGuiMultiSelectIO;

namespace TechEngine {
    class EditorCommands;
    struct HierarchyRow;

    class HierarchyPanel final : public Panel {
    private:
        EditorCommands* m_commands = nullptr;
        std::unordered_set<Entity> m_collapsed;
        std::vector<std::size_t> m_visibleRows;
        // Main's own set: the rows draw it, and it replaces the snapshot's until the snapshot carries m_sentSequence, the
        // last selection the queue accepted.
        std::vector<Entity> m_selection;
        Entity m_active;
        std::uint64_t m_sentSequence = 0;
        Entity m_dragSource;
        Entity m_menuTarget;
        Entity m_renaming;
        TextEditField m_renameField;

    public:
        explicit HierarchyPanel(EditorCommands& commands);

        const std::vector<Entity>& getSelection() const;

        // For a selection made outside the panel, so every selection main sends shares one sequence.
        void selectOnly(Entity entity);

        // As selectOnly, for the asset browser. It clears the entity selection.
        void selectAssets(std::vector<ResourceId> assets);

        // The last selection the queue accepted, entities or assets.
        std::uint64_t getSentSequence() const;

        void resetForScene();

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        void collectVisibleRows(const EditorSnapshot& snapshot);

        void adoptSnapshotSelection(const EditorSnapshot& snapshot);

        void applySelectionRequests(const EditorSnapshot& snapshot, ImGuiMultiSelectIO* io);

        void sendSelection();

        bool isSelected(Entity entity) const;

        static bool resolveDraggedDrop(const EditorSnapshot& snapshot, const std::vector<Entity>& dragged, Entity parent, std::size_t gap, std::size_t& position);

        bool findVisibleRow(const EditorSnapshot& snapshot, Entity entity, int& out) const;

        void drawRow(const EditorSnapshot& snapshot, std::size_t visibleRow);

        bool drawTreeNode(const EditorSnapshot& snapshot, std::size_t rowIndex, std::size_t visibleRow, float rowStartX);

        void drawRenameField(const HierarchyRow& row);

        void acceptRowDrop(const EditorSnapshot& snapshot, std::size_t rowIndex, float rowStartX);

        void drawEmptySpace(const EditorSnapshot& snapshot);

        // Along the top of the empty space, which must be the last item.
        void drawRootInsertionLine();

        void acceptDrop(std::vector<Entity> dragged, Entity parent, std::size_t position, bool highlightRow);

        // An invalid parent is the empty space below the rows, which places at the root.
        void acceptAssetDrop(const EditorSnapshot& snapshot, Entity parent);

        void drawMenu(const EditorSnapshot& snapshot);

        void beginRename(const EditorSnapshot& snapshot, Entity entity);

        void destroySelection(const EditorSnapshot& snapshot);

        void createChild(Entity parent);
    };
}
