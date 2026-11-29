#include "engine/core/file.h"

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

#include "engine/core/log.h"

namespace engine {
namespace {

namespace fs = std::filesystem;

// Paths are UTF-8: build them from char8_t so Windows doesn't read them in its ANSI code page.
fs::path utf8Path(std::string_view path) {
    return fs::path(std::u8string(path.begin(), path.end()));
}

}  // namespace

std::optional<std::string> readTextFile(const std::string& path) {
    std::ifstream in(utf8Path(path), std::ios::binary | std::ios::ate);
    if (!in) {
        logError("cannot open %s", path.c_str());
        return std::nullopt;
    }
    // One read of the whole size (a stream copy is several times slower on big files).
    const std::streamoff size = in.tellg();
    std::string contents;
    if (size > 0) {
        contents.resize(static_cast<std::size_t>(size));
        in.seekg(0);
        in.read(contents.data(), size);
        contents.resize(static_cast<std::size_t>(in.gcount()));
    } else {  // size unknown: read it as a stream
        in.clear();
        in.seekg(0);
        std::ostringstream stream;
        stream << in.rdbuf();
        contents = stream.str();
    }
    return contents;
}

bool fileExists(const std::string& path) {
    std::error_code ec;
    return fs::exists(utf8Path(path), ec);
}

bool makeDirectories(const std::string& path) {
    std::error_code ec;
    fs::create_directories(utf8Path(path), ec);
    return !ec && fs::is_directory(utf8Path(path), ec);
}

bool writeFileAtomic(const std::string& path, std::string_view data, bool backup, std::string* error) {
    const auto fail = [&](std::string why) {
        if (error) *error = std::move(why);
        return false;
    };
    const fs::path target = utf8Path(path);
    const fs::path temp = utf8Path(path + ".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return fail("cannot create " + path + ".tmp");
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            fs::remove(temp, ignored);
            return fail("cannot write " + path + ".tmp (disk full?)");
        }
    }
    std::error_code ec;
    if (fs::file_size(temp, ec) != data.size() || ec) {
        fs::remove(temp, ec);
        return fail("short write to " + path + ".tmp");
    }
    if (backup && fs::exists(target, ec)) {
        // A copy, not a rename: `path` keeps existing until the new file replaces it.
        fs::copy_file(target, utf8Path(path + ".bak"), fs::copy_options::overwrite_existing, ec);
        if (ec) logError("%s: could not keep a backup (%s)", path.c_str(), ec.message().c_str());
    }
    fs::rename(temp, target, ec);  // replaces `path` in one step
    if (ec) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return fail("cannot replace " + path + " (" + ec.message() + ")");
    }
    return true;
}

std::string moveAside(const std::string& path, std::string_view suffix) {
    std::error_code ec;
    for (int n = 1; n < 1000; ++n) {
        std::string aside = path + std::string(suffix);
        if (n > 1) aside += std::to_string(n);
        if (fs::exists(utf8Path(aside), ec)) continue;
        fs::rename(utf8Path(path), utf8Path(aside), ec);
        return ec ? std::string() : aside;
    }
    return {};
}

std::vector<std::string> listFiles(const std::string& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(utf8Path(dir), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::u8string name = it->path().filename().u8string();
        names.emplace_back(name.begin(), name.end());
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool renameFile(const std::string& from, const std::string& to) {
    std::error_code ec;
    fs::rename(utf8Path(from), utf8Path(to), ec);
    return !ec;
}

bool removeFile(const std::string& path) {
    std::error_code ec;
    fs::remove(utf8Path(path), ec);
    return !ec;
}

}  // namespace engine
