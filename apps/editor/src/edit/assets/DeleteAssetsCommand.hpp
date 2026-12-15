#pragma once

#include <TechEngine/app/Command.hpp>

#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    class AssetIndex;
    class BackgroundTasks;
    class EditSession;
    class FileAccess;
    class Project;
    struct AssetRecord;

    class DeleteAssetsCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        FileAccess* m_files = nullptr;
        AssetIndex* m_index = nullptr;
        const Project* m_project = nullptr;
        const BackgroundTasks* m_tasks = nullptr;
        std::vector<std::string> m_paths;

    public:
        DeleteAssetsCommand(EditSession& session, FileAccess& files, AssetIndex& index, const Project& project, const BackgroundTasks& tasks, std::vector<std::string> paths);

        static std::error_code findRefusal(const EditSession& session, const AssetIndex& index, const Project& project, const BackgroundTasks& tasks, std::span<const std::string> paths);

        static void collectDeletedRecords(const AssetIndex& index, std::span<const std::string> paths, std::vector<AssetRecord>& out);

        static bool isAtOrUnderAny(std::string_view path, std::span<const std::string> roots);

        void apply(Scene& scene) override;
    };
}
