#include "game/save/game_saves.h"

#include <chrono>
#include <memory>
#include <system_error>
#include <utility>

#include "engine/core/file.h"

namespace rpg {
namespace {

double msSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

GameSaves::~GameSaves() {
    flush();
}

std::string GameSaves::fileName(std::uint32_t seed) {
    return "world_" + std::to_string(seed) + ".sav";
}

void GameSaves::configure(const std::string& dir, std::uint32_t seed) {
    flush();
    seed_ = seed;
    path_.clear();
    if (dir.empty()) return;
    path_ = dir;
    if (path_.back() != '/' && path_.back() != '\\') path_ += dir.find('\\') != std::string::npos ? '\\' : '/';
    path_ += fileName(seed);
}

GameSaves::LoadResult GameSaves::load(SaveGame& out) {
    flush();
    LoadResult r;
    if (!enabled()) return r;
    if (!engine::fileExists(path_)) {
        r.status = Status::None;
        return r;
    }
    const auto attempt = [&](const std::string& file, std::string& error) {
        const auto start = std::chrono::steady_clock::now();
        const std::optional<std::string> text = engine::readTextFile(file);
        r.readMs = msSince(start);
        if (!text) {
            error = "can't be read";
            return false;
        }
        r.bytes = text->size();
        const auto parseStart = std::chrono::steady_clock::now();
        SaveGame game;
        const bool ok = parseSave(*text, game, error);
        r.parseMs = msSince(parseStart);
        if (!ok) return false;
        if (game.seed != seed_) {
            error = "it's the save of world " + std::to_string(game.seed) + ", not " + std::to_string(seed_);
            return false;
        }
        out = std::move(game);
        r.file = file;
        return true;
    };
    if (attempt(path_, r.error)) {
        r.status = Status::Loaded;
        return r;
    }
    // Damaged: kept out of the way (never deleted), then the backup.
    r.asidePath = engine::moveAside(path_, ".damaged");
    const std::string backup = path_ + ".bak";
    std::string backupError;
    r.status = engine::fileExists(backup) && attempt(backup, backupError) ? Status::Recovered : Status::Damaged;
    return r;
}

void GameSaves::save(SaveGame game) {
    if (!enabled()) return;
    flush();
    const auto snapshot = std::make_shared<const SaveGame>(std::move(game));
    try {
        inFlight_ = std::async(std::launch::async, [path = path_, snapshot] { return write(path, *snapshot); });
    } catch (const std::system_error&) {  // no thread to be had: write it here
        finished_ = write(path_, *snapshot);
    }
}

void GameSaves::flush() {
    if (inFlight_.valid()) finished_ = inFlight_.get();
}

std::optional<GameSaves::Written> GameSaves::poll() {
    if (inFlight_.valid() && inFlight_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        finished_ = inFlight_.get();
    }
    std::optional<Written> done = std::move(finished_);
    finished_.reset();
    return done;
}

GameSaves::Written GameSaves::write(const std::string& path, const SaveGame& game) {
    Written w;
    const auto start = std::chrono::steady_clock::now();
    const std::string text = formatSave(game);
    w.formatMs = msSince(start);
    w.bytes = text.size();
    const auto writeStart = std::chrono::steady_clock::now();
    const std::size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos && slash > 0 && !engine::makeDirectories(path.substr(0, slash))) {
        w.error = "cannot create the directory " + path.substr(0, slash);
    } else {
        w.ok = engine::writeFileAtomic(path, text, true, &w.error);
    }
    w.writeMs = msSince(writeStart);
    return w;
}

}  // namespace rpg
