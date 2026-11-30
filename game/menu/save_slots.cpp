#include "game/menu/save_slots.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <memory>
#include <system_error>
#include <utility>

#include "engine/core/file.h"
#include "engine/platform/screenshot.h"
#include "game/env/time_of_day.h"
#include "game/save/game_saves.h"

namespace rpg {
namespace {

double msSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::tm localTime(std::int64_t seconds) {
    const std::time_t t = static_cast<std::time_t>(seconds);
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

}  // namespace

std::string slotStem(SlotRef ref) {
    switch (ref.kind) {
        case SlotKind::Manual: return "slot_" + std::to_string(ref.index);
        case SlotKind::Auto: return "autosave";
        case SlotKind::Quick: return "quicksave";
        case SlotKind::Legacy: return GameSaves::fileName(ref.seed).substr(0, GameSaves::fileName(ref.seed).size() - 4);
    }
    return {};
}

std::optional<SlotRef> slotOfFile(std::string_view name) {
    if (!name.ends_with(".sav")) return std::nullopt;
    const std::string_view stem = name.substr(0, name.size() - 4);
    if (stem == "autosave") return SlotRef::autosave();
    if (stem == "quicksave") return SlotRef::quicksave();
    const auto digits = [](std::string_view s) {
        return !s.empty() && s.size() <= 10 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    if (stem.starts_with("slot_") && digits(stem.substr(5))) {
        const int n = std::stoi(std::string(stem.substr(5)));
        if (n >= 1 && n <= kManualSlots) return SlotRef::manual(n);
    }
    if (stem.starts_with("world_") && digits(stem.substr(6))) {
        const unsigned long long seed = std::stoull(std::string(stem.substr(6)));
        if (seed <= 0xffffffffull) return SlotRef::legacy(static_cast<std::uint32_t>(seed));
    }
    return std::nullopt;
}

std::string slotTag(SlotRef ref) {
    switch (ref.kind) {
        case SlotKind::Manual: return "Slot " + std::to_string(ref.index);
        case SlotKind::Auto: return "Autosave";
        case SlotKind::Quick: return "Quicksave";
        case SlotKind::Legacy: return "Old save";
    }
    return {};
}

SlotSummary summarize(SlotRef ref, const SaveGame& header) {
    SlotSummary s;
    s.ref = ref;
    s.exists = true;
    s.seed = header.seed;
    s.name = header.info.name.empty() ? "World " + std::to_string(header.seed) : header.info.name;
    s.hours = header.clock.value_or(kStartHour);
    s.playSeconds = header.info.playSeconds;
    s.savedAt = header.info.savedAt;
    if (header.player) {
        s.race = header.player->look.race;
        s.outfit = header.player->look.outfit;
    }
    return s;
}

engine::Image thumbnailOf(const engine::Image& frame) {
    if (frame.empty()) return {};
    engine::Image crop = engine::cropToAspect(frame, static_cast<float>(kThumbWidth) / kThumbHeight);
    // Every n-th pixel first, down to about four times the size (averaging a whole frame
    // pixel by pixel is slow in Debug builds), then the box filter.
    const int step = std::max(1, std::min(crop.width / (kThumbWidth * 4), crop.height / (kThumbHeight * 4)));
    if (step > 1) {
        engine::Image picked;
        picked.width = crop.width / step;
        picked.height = crop.height / step;
        picked.pixels.resize(static_cast<std::size_t>(picked.width * picked.height));
        for (int y = 0; y < picked.height; ++y) {
            for (int x = 0; x < picked.width; ++x) {
                picked.pixels[static_cast<std::size_t>(y * picked.width + x)] = crop.at(x * step + step / 2, y * step + step / 2);
            }
        }
        crop = std::move(picked);
    }
    return engine::downscale(crop, kThumbWidth, kThumbHeight);
}

std::string dayTimeText(double hours) {
    const auto day = static_cast<long long>(std::floor(hours / kHoursPerDay));
    // Minutes into the day, 0..1439 (clamped, so the formatted text has a known size).
    const auto minutes = static_cast<unsigned>(std::clamp(
        std::floor((hours - static_cast<double>(day) * kHoursPerDay) * 60.0), 0.0, kHoursPerDay * 60.0 - 1.0));
    char text[64];
    std::snprintf(text, sizeof(text), "Day %lld, %02u:%02u", day + 1, minutes / 60u, minutes % 60u);
    return text;
}

std::string playTimeText(double seconds) {
    const auto minutes = static_cast<long long>(std::floor(std::max(0.0, seconds) / 60.0));
    if (minutes < 1) return "<1m";
    if (minutes < 60) return std::to_string(minutes) + "m";
    return std::to_string(minutes / 60) + "h " + std::to_string(minutes % 60) + "m";
}

std::string savedAtText(std::int64_t savedAt, std::int64_t now) {
    if (savedAt <= 0) return {};
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const std::tm t = localTime(savedAt);
    const std::tm n = localTime(now);
    const std::tm y = localTime(now - 86400);
    char text[48];
    if (t.tm_year == n.tm_year && t.tm_yday == n.tm_yday) {
        std::snprintf(text, sizeof(text), "Today %02d:%02d", t.tm_hour, t.tm_min);
    } else if (t.tm_year == y.tm_year && t.tm_yday == y.tm_yday) {
        std::snprintf(text, sizeof(text), "Yesterday %02d:%02d", t.tm_hour, t.tm_min);
    } else if (t.tm_year == n.tm_year) {
        std::snprintf(text, sizeof(text), "%s %d %02d:%02d", kMonths[t.tm_mon % 12], t.tm_mday, t.tm_hour, t.tm_min);
    } else {
        std::snprintf(text, sizeof(text), "%s %d %d", kMonths[t.tm_mon % 12], t.tm_mday, t.tm_year + 1900);
    }
    return text;
}

const SlotSummary* newestSave(const std::vector<SlotSummary>& slots, std::optional<std::uint32_t> seed,
                              std::uint32_t fallbackSeed) {
    const SlotSummary* best = nullptr;
    for (const SlotSummary& s : slots) {
        if (!s.exists || s.damaged || s.ref.kind == SlotKind::Legacy) continue;
        if (seed && s.seed != *seed) continue;
        if (!best || s.savedAt > best->savedAt) best = &s;
    }
    if (best) return best;
    for (const SlotSummary& s : slots) {
        if (s.exists && !s.damaged && s.ref.kind == SlotKind::Legacy && s.ref.seed == seed.value_or(fallbackSeed)) return &s;
    }
    return nullptr;
}

// --- the files ----------------------------------------------------------------------------------

SlotStore::~SlotStore() {
    flush();
}

void SlotStore::configure(const std::string& dir) {
    flush();
    dir_ = dir;
    if (!dir_.empty() && dir_.back() != '/' && dir_.back() != '\\') dir_ += dir.find('\\') != std::string::npos ? '\\' : '/';
}

std::string SlotStore::path(SlotRef ref) const {
    return dir_ + slotStem(ref) + ".sav";
}

std::string SlotStore::thumbnailPath(SlotRef ref) const {
    return dir_ + slotStem(ref) + ".png";
}

bool SlotStore::exists(SlotRef ref) const {
    return enabled() && engine::fileExists(path(ref));
}

std::vector<SlotSummary> SlotStore::list() {
    flush();
    std::vector<SlotSummary> out;
    std::vector<SlotRef> refs;
    for (int i = 1; i <= kManualSlots; ++i) refs.push_back(SlotRef::manual(i));
    refs.push_back(SlotRef::autosave());
    refs.push_back(SlotRef::quicksave());
    if (enabled()) {
        for (const std::string& name : engine::listFiles(dir_)) {
            const std::optional<SlotRef> ref = slotOfFile(name);
            if (ref && ref->kind == SlotKind::Legacy) refs.push_back(*ref);
        }
    }
    for (const SlotRef& ref : refs) {
        SlotSummary s;
        s.ref = ref;
        if (enabled() && engine::fileExists(path(ref))) {
            s.exists = true;
            SaveGame header;
            std::string error;
            const std::optional<std::string> text = engine::readTextFile(path(ref));
            if (text && parseSaveHeader(*text, header, error)) {
                s = summarize(ref, header);
            } else {
                s.damaged = true;
                s.name = "Damaged save";
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

SlotStore::LoadResult SlotStore::load(SlotRef ref, SaveGame& out) {
    flush();
    LoadResult r;
    if (!enabled()) return r;
    const std::string file = path(ref);
    if (!engine::fileExists(file)) {
        r.status = Status::None;
        return r;
    }
    const auto attempt = [&](const std::string& from, std::string& error) {
        const auto start = std::chrono::steady_clock::now();
        const std::optional<std::string> text = engine::readTextFile(from);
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
        out = std::move(game);
        r.file = from;
        return true;
    };
    if (attempt(file, r.error)) {
        r.status = Status::Loaded;
        return r;
    }
    r.asidePath = engine::moveAside(file, ".damaged");
    std::string backupError;
    r.status = engine::fileExists(file + ".bak") && attempt(file + ".bak", backupError) ? Status::Recovered : Status::Damaged;
    return r;
}

void SlotStore::save(SlotRef ref, SaveGame game, engine::Image thumbnail) {
    if (!enabled() || ref.kind == SlotKind::Legacy) return;
    flush();
    const auto snapshot = std::make_shared<const SaveGame>(std::move(game));
    const auto picture = std::make_shared<const engine::Image>(std::move(thumbnail));
    const auto job = [ref, file = path(ref), png = thumbnailPath(ref), snapshot, picture] {
        const GameSaves::Written w = GameSaves::write(file, *snapshot);
        Written out{ref, w.ok, w.error, w.bytes, w.formatMs, w.writeMs};
        if (w.ok && !picture->empty()) {
            engine::savePng(png, *picture);
        } else if (w.ok) {
            engine::removeFile(png);  // no picture this time: not the old one under the new save
        }
        return out;
    };
    try {
        inFlight_ = std::async(std::launch::async, job);
    } catch (const std::system_error&) {  // no thread to be had: write it here
        finished_ = job();
    }
}

void SlotStore::flush() {
    if (inFlight_.valid()) finished_ = inFlight_.get();
}

std::optional<SlotStore::Written> SlotStore::poll() {
    if (inFlight_.valid() && inFlight_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        finished_ = inFlight_.get();
    }
    std::optional<Written> done = std::move(finished_);
    finished_.reset();
    return done;
}

}  // namespace rpg
