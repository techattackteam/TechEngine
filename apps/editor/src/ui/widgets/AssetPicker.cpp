#include <assets/index/AssetIndex.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/widgets/AssetPicker.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <vector>

namespace TechEngine {
    std::string assetLabelOf(const EditorSnapshot& snapshot, const ResourceId id) {
        if (!id.valid()) {
            return "None";
        }
        const auto record = std::ranges::find(snapshot.assets, id, &AssetRecord::id);
        if (record == snapshot.assets.end()) {
            return std::format("{0:016x}", id.value());
        }
        return record->path;
    }

    bool drawAssetChoices(const EditorSnapshot& snapshot, const StringId type, const ResourceId current, ResourceId& picked) {
        std::vector<std::size_t> choices;
        snapshot.collectAssetsOfType(type, choices);
        if (choices.empty()) {
            ImGui::TextDisabled("No assets of this type");
        }
        bool changed = false;
        for (const std::size_t choice: choices) {
            const AssetRecord& record = snapshot.assets[choice];
            const bool selected = record.id == current;
            if (ImGui::Selectable(record.path.c_str(), selected) && !selected) {
                picked = record.id;
                changed = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        return changed;
    }
}
