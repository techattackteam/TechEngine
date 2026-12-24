#pragma once

#include <TechEngine/app/Command.hpp>

#include <edit/project/OpenSceneCommand.hpp>

#include <cstdint>
#include <memory>

namespace TechEngine {
    class App;
    class AssetEditor;
    class EditSession;
    class FileAccess;

    enum class AfterSave : std::uint8_t {
        KeepOpen,
        Close,
        Open,
    };

    // Writes the scene and every unsaved asset.
    class SaveSceneCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        FileAccess* m_files = nullptr;
        AssetEditor* m_assetEditor = nullptr;
        App* m_app = nullptr;
        AfterSave m_after = AfterSave::KeepOpen;
        // Set only when m_after is Open.
        std::unique_ptr<OpenSceneCommand> m_open;

    public:
        // Close stops the app only after every write succeeded, from the simulation thread, so the
        // close never cancels the save it waits for.
        SaveSceneCommand(EditSession& session, FileAccess& files, AssetEditor& assetEditor, App& app, AfterSave after);

        // Opens only after every write succeeded, so a failed save keeps the scene and its edits.
        SaveSceneCommand(EditSession& session, FileAccess& files, AssetEditor& assetEditor, App& app, std::unique_ptr<OpenSceneCommand> open);

        void apply(Scene& scene) override;

    private:
        // False when the scene's edits are still unsaved.
        bool saveScene(const Scene& scene) const;

        // False when an asset is still unsaved. One that fails to write does not stop the others.
        bool saveAssets() const;
    };
}
