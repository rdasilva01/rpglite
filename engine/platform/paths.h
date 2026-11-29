#pragma once

#include <string>

namespace engine {

// The user's own writable directory for an app's data (saves, settings): on Windows
// %APPDATA%\<org>\<app>\ (org may be empty: %APPDATA%\<app>\), on Linux
// ~/.local/share/<org>/<app>/. Created if missing. UTF-8, ending with a path separator;
// empty (after logging why) if the platform has none.
std::string userDataDir(const char* org, const char* app);

}  // namespace engine
