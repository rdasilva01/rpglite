#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Paths are UTF-8 strings (what SDL hands out), also on Windows.

namespace engine {

// Whole file as a string, or nullopt (after logging) if it can't be read.
std::optional<std::string> readTextFile(const std::string& path);

// True if something (a file or a directory) exists at `path`.
bool fileExists(const std::string& path);

// Creates a directory and any missing parents (fine if it already exists).
bool makeDirectories(const std::string& path);

// Writes `data` to `path` without ever leaving it half written: the data goes to
// "<path>.tmp" first and replaces `path` (a rename) only once all of it was written. With
// `backup`, the file it replaces is copied to "<path>.bak" first. Returns false, with the
// reason in `error`, if anything failed before the replace; `path` is then as it was.
bool writeFileAtomic(const std::string& path, std::string_view data, bool backup, std::string* error = nullptr);

// Renames `path` to "<path><suffix>" (or "<path><suffix>2", "3"... if that's taken), to keep
// a file out of the way without deleting it. Returns the new path, or "" if it couldn't.
std::string moveAside(const std::string& path, std::string_view suffix);

// The names of the regular files in a directory (not its subdirectories), sorted; empty if
// it doesn't exist.
std::vector<std::string> listFiles(const std::string& dir);

// Renames a file, replacing `to` if it exists. False if it couldn't.
bool renameFile(const std::string& from, const std::string& to);

// Deletes a file if it's there (a stale cache: never a save). False if it was there and stayed.
bool removeFile(const std::string& path);

}  // namespace engine
