#pragma once

#include <string>

#include "engine/gfx/image.h"

namespace engine {

// Saves the current back buffer (call after rendering, before swapping) as a PNG.
bool saveScreenshot(int width, int height, const char* path);

// The current back buffer as an image (row 0 at the top), for thumbnails and backdrops.
Image readFrame(int width, int height);

// An image to and from a PNG file. Saving logs nothing on success; loading returns an
// empty image (without logging) if the file is missing or isn't a PNG.
bool savePng(const std::string& path, const Image& image);
Image loadPng(const std::string& path);

}  // namespace engine
