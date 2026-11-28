#pragma once

namespace engine {

// Saves the current back buffer (call after rendering, before swapping) as a PNG.
bool saveScreenshot(int width, int height, const char* path);

}  // namespace engine
