#pragma once

#include <TechEngine/app/Command.hpp>

#include <edit/project/OpenSceneCommand.hpp>

#include <cstdint>
#include <memory>

namespace TechEngine {
    class App;
    class EditSession;
    class FileAccess;

    enum class AfterSave : std::uint8_t {
        KeepOpen,
        Close,
        Open,
    };

    class SaveSceneCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        FileAccess* m_files = nullptr;
        App* m_app = nullptr;
        AfterSave m_after = AfterSave::KeepOpen;
        // Set only when m_after is Open.
        std::unique_ptr<OpenSceneCommand> m_open;

    public:
        // Close stops the app only after a successful write, from the simulation thread, so the
        // close never cancels the save it waits for.
        SaveSceneCommand(EditSession& session, FileAccess& files, App& app, AfterSave after);

        // Opens only after a successful write, so a failed save keeps the scene and its edits.
        SaveSceneCommand(EditSession& session, FileAccess& files, App& app, std::unique_ptr<OpenSceneCommand> open);

        void apply(Scene& scene) override;
    };
}
