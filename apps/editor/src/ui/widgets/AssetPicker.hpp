#pragma once

#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>

#include <string>

namespace TechEngine {
    struct EditorSnapshot;

    // The asset's path, its id when the index does not hold it, or None for a null id.
    std::string assetLabelOf(const EditorSnapshot& snapshot, ResourceId id);

    // Call between BeginCombo and EndCombo. True in the frame an asset other than current is picked, which fills picked.
    bool drawAssetChoices(const EditorSnapshot& snapshot, StringId type, ResourceId current, ResourceId& picked);
}
