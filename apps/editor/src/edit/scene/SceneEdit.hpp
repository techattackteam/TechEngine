#pragma once

#include <TechEngine/core/scene/Entity.hpp>

#include <edit/session/EditRecord.hpp>

#include <cstdint>
#include <string_view>

namespace TechEngine {
    class EditSession;
    class Scene;

    // One command's edit of the scene, as one transaction. Without a commit its records are discarded, but the scene is
    // not restored: a command that stops half-way undoes its own changes first.
    class SceneEdit {
    private:
        EditSession* m_session = nullptr;
        const Scene* m_scene = nullptr;
        // Not copied, so it must outlive the edit; every command passes a literal.
        std::string_view m_command;

        bool m_isChanged = false;
        bool m_isCommitted = false;

    public:
        SceneEdit(EditSession& session, const Scene& scene, std::string_view command, std::uint64_t gesture = 0);

        ~SceneEdit();

        SceneEdit(const SceneEdit&) = delete;

        SceneEdit& operator=(const SceneEdit&) = delete;

        // False with a warning. The command decides whether that skips the entity or refuses the whole edit.
        bool isLive(Entity entity) const;

        void record(EditRecord record);

        // TODO(S14-T24): goes once destroy and reparent leave a record.
        void markChanged();

        bool hasChanged() const;

        void commit();
    };
}
