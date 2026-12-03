#include "ForwardCommon.glsl"
#include "ColorSpace.glsl"

in vec3 worldPosition;

out vec4 outColor;

const float CHUNK_SIZE = 10.0;
const float LINE_GREY = 0.15;
const float CHUNK_LINE_GREY = 0.4;
// In pixels.
const float LINE_WIDTH = 0.5;
const float CHUNK_LINE_WIDTH = 0.75;
// Fractions of farPlane.
const float FADE_START = 0.25;
const float FADE_END = 0.8;

float lineCoverage(vec2 coordinate, float widthInPixels) {
    vec2 perPixel = max(fwidth(coordinate), vec2(1e-6));
    vec2 pixelsToLine = abs(fract(coordinate - 0.5) - 0.5) / perPixel;
    float pixelsOutside = min(pixelsToLine.x, pixelsToLine.y) - 0.5 * (widthInPixels - 1.0);
    return 1.0 - clamp(pixelsOutside, 0.0, 1.0);
}

void main() {
    // Once a cell is a few pixels wide its lines would merge and shimmer, so they fade out first.
    float metresPerPixel = max(fwidth(worldPosition.x) / 2, fwidth(worldPosition.z) / 2);
    float line = lineCoverage(worldPosition.xz, LINE_WIDTH) * (1.0 - smoothstep(0.1, 0.3, metresPerPixel));
    float chunkLine = lineCoverage(worldPosition.xz / CHUNK_SIZE, CHUNK_LINE_WIDTH) * (1.0 - smoothstep(1.0, 3.0, metresPerPixel));

    float distanceToCamera = length(worldPosition - cameraPosition);
    float fade = 1.0 - smoothstep(FADE_START * farPlane, FADE_END * farPlane, distanceToCamera);
    float alpha = max(line, chunkLine) * fade;

    // A floor mesh on y = 0 interpolates a slightly different depth than this plane does, so the grid moves toward the camera
    // by one pixel's depth slope, or it would flicker through the floor.
    gl_FragDepth = max(gl_FragCoord.z - fwidth(gl_FragCoord.z) - 1e-6, 0.0);
    if (alpha < 0.004) {
        discard;
    }

    vec3 color = vec3(chunkLine >= line ? CHUNK_LINE_GREY : LINE_GREY);
    outColor = vec4(linearToSrgb(color), alpha);
}
