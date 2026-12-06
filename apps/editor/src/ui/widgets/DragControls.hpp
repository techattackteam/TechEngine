#pragma once

#include <TechEngine/base/math/Math.hpp>

#include <imgui.h>

#include <array>

namespace TechEngine {
    // ImGui adds a drag's motion to the value it is handed each frame, but the snapshot keeps the
    // value from before the edit until the simulation publishes. So while a drag is active it is
    // handed the value it produced last, not the snapshot's.
    // min and max may be null for no range; both point at a value of type.
    bool dragScalar(const char* label, ImGuiDataType type, void* value, float speed, const void* min, const void* max, const char* format = nullptr);

    // An RGB edit whose drags hold their last value the way dragScalar does, shown as floats from 0 to 1.
    bool colorEdit3(const char* label, Vec3& value);

    // An X, Y and Z drag across the available width, each behind a coloured axis letter that resets
    // that axis to resetValue when clicked. A mixed axis shows a dash. changedAxes says which axes changed:
    // comparing with the snapshot misses a drag back to a value the simulation has not applied yet.
    bool drawVec3Control(const char* id, Vec3& values, float resetValue, const std::array<bool, 3>& mixedAxes, std::array<bool, 3>& changedAxes);
}
