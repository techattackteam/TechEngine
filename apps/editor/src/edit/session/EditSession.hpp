#pragma once

#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/assets/DeletePreview.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditTransaction.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_set>
#include <variant>
#include <vector>

namespace TechEngine {
    class ComponentRegistry;
    class ResourceCache;
    class Scene;
    struct ComponentRow;
    struct ComponentTypeRecord;
    struct EditorSnapshot;

    enum class PlayState : std::uint8_t {
        Stopped,
        Playing,
        Paused,
    };

    struct SceneFile {
        ResourceId id;
        std::string path;
    };

    class EditSession {
    private:
        std::vector<Entity> m_selection;
        Entity m_active;
        // One selection with the entities above, so at most one of the two lists holds anything.
        std::vector<ResourceId> m_selectedAssets;
        std::uint64_t m_selectionSequence = 0;
        // Set only while the live scene is the one in this file, so a save never overwrites a file the editor did not load.
        SceneFile m_sceneFile;

        std::vector<EditRecord> m_records;
        std::vector<EditTransaction> m_transactions;
        EditTransaction m_openTransaction;
        bool m_isTransactionOpen = false;
        // What a record edits: an entity or an asset.
        using RecordTarget = std::variant<Entity, ResourceId>;

        // The last gesture begun, and the targets it holds a record for.
        std::uint64_t m_gesture = 0;
        std::unordered_set<RecordTarget> m_gestureTargets;

        std::uint64_t m_editRevision = 0;
        std::uint64_t m_savedRevision = 0;
        std::uint64_t m_sceneRevision = 0;
        // Not the scene's, so a scene switch keeps them.
        std::unordered_set<ResourceId> m_unsavedAssets;

        DeletePreview m_deletePreview;
        // TODO(E11): Play and Stop set this. Until then nothing but a test leaves Stopped.
        PlayState m_playState = PlayState::Stopped;
        // Not an edit: it never raises the edit revision, and the Scene never sees it.
        CameraPathPreview m_cameraPathPreview;

    public:
        // Clears the asset selection. A sequence older than the last one applied changes nothing.
        void setSelection(std::vector<Entity> selection, Entity active, std::uint64_t sequence);

        // Clears the entity selection, and shares its sequence.
        void setAssetSelection(std::vector<ResourceId> assets, std::uint64_t sequence);

        std::span<const Entity> getSelection() const;

        Entity getActive() const;

        std::span<const ResourceId> getSelectedAssets() const;

        std::uint64_t getSelectionSequence() const;

        void removeDeadFromSelection(const Scene& scene);

        void recordSceneChange();

        void recordSave();

        // The scene's edits only, never an asset's.
        bool hasUnsavedEdits() const;

        void markAssetUnsaved(ResourceId id);

        void recordAssetSave(ResourceId id);

        // For an asset whose file was deleted: it is neither selected nor unsaved any more.
        void removeAsset(ResourceId id);

        const std::unordered_set<ResourceId>& getUnsavedAssets() const;

        void setPlayState(PlayState state);

        PlayState getPlayState() const;

        void setCameraPathPreview(CameraPathPreview preview);

        const CameraPathPreview& getCameraPathPreview() const;

        void setSceneFile(SceneFile file);

        // A failed open passes an empty file.
        void switchScene(SceneFile file);

        bool getSceneFile(SceneFile& out) const;

        // A gesture of 0 keeps every record. Otherwise only the first record of each entity or asset in the gesture is
        // kept, so a drag of many frames leaves each one record, its value from before the drag, and one transaction.
        void beginTransaction(std::uint64_t gesture = 0);

        // Only inside a transaction.
        void record(EditRecord record);

        // A transaction with no records leaves nothing.
        void commitTransaction();

        void rollbackTransaction();

        std::span<const EditRecord> getRecords() const;

        std::span<const EditTransaction> getTransactions() const;

        void setDeletePreview(DeletePreview preview);

        void buildSnapshot(const Scene& scene, const ComponentRegistry& registry, EditorSnapshot& out) const;

        // Reads out.hierarchy and out.active, so it runs after buildSnapshot.
        void collectSubtreeBounds(const Scene& scene, const ResourceCache& resources, EditorSnapshot& out) const;

    private:
        static RecordTarget getTarget(const EditRecord& record);

        void collectComponents(const Scene& scene, const ComponentRegistry& registry, EditorSnapshot& out) const;

        void markMixedFields(const Scene& scene, const ComponentTypeRecord& record, ComponentRow& row) const;

        void collectWorldTransform(const Scene& scene, EditorSnapshot& out) const;

        // Reads out.hierarchy, so it runs after the hierarchy rows are built.
        void collectCameraPaths(const Scene& scene, EditorSnapshot& out) const;

        void markMixedRotationAxes(const Scene& scene, bool world, std::array<bool, 3>& out) const;
    };
}
