#include "game/guide/guide.h"

#include <array>
#include <cctype>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"

namespace rpg {
namespace {

constexpr std::array<std::string_view, static_cast<std::size_t>(GuideEventKind::Count)> kEventNames = {
    "start", "obtain", "hold",  "gather", "skill", "craft", "forge", "learn", "place",  "finisher", "dodge", "guard",
    "kill",  "enter",  "talk",  "trade",  "eat",   "open",  "coins", "night", "dawn", "rain",     "defeat",
    "equip",
};

std::string countKey(std::string_view entry, int condition) {
    return std::string(entry) + ":" + std::to_string(condition);
}

}  // namespace

std::string_view guideEventName(GuideEventKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < kEventNames.size() ? kEventNames[i] : std::string_view();
}

std::optional<GuideEventKind> parseGuideEvent(std::string_view word) {
    for (std::size_t i = 0; i < kEventNames.size(); ++i) {
        if (kEventNames[i] == word) return static_cast<GuideEventKind>(i);
    }
    return std::nullopt;
}

std::string guideSubject(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (const char c : name) {
        if (c == ' ' || c == '-') {
            if (!out.empty() && out.back() != '_') out += '_';
        } else {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

bool GuideCondition::matches(const GuideEvent& event) const {
    if (event.kind != kind) return false;
    if (!subject.empty() && subject != event.subject && subject != event.alt && subject != event.also) return false;
    return event.value >= value;
}

// --- the data -----------------------------------------------------------------------------------

class GuideParser {
public:
    static bool parse(std::string_view text, GuideDb& out, std::vector<std::string>& errors) {
        out = GuideDb{};
        const std::size_t before = errors.size();
        GuideEntry* entry = nullptr;
        int entryLine = 0;
        const auto finishEntry = [&]() {
            if (!entry) return;
            if (entry->title.empty()) {
                errors.push_back("line " + std::to_string(entryLine) + ": entry '" + entry->id + "' has no title");
            }
            if (!entry->start && entry->unlocks.empty()) {
                errors.push_back("line " + std::to_string(entryLine) + ": entry '" + entry->id +
                                 "' never unlocks (give it 'unlock ...' or 'start')");
            }
            entry = nullptr;
        };
        engine::forEachLine(text, [&](int line, std::string_view raw) {
            const auto error = [&](const std::string& message) {
                errors.push_back("line " + std::to_string(line) + ": " + message);
            };
            const std::string_view stripped = engine::trim(engine::stripComment(raw));
            const std::vector<std::string_view> words = engine::splitWords(stripped);
            if (words.empty()) return;
            const std::string_view key = words[0];
            const std::string rest(engine::trim(stripped.substr(key.size())));
            if (key == "chapter") {
                finishEntry();
                if (words.size() < 3) return error("expected 'chapter <id> <name>'");
                const std::string id(words[1]);
                for (const GuideChapter& c : out.chapters_) {
                    if (c.id == id) return error("chapter '" + id + "' is defined twice");
                }
                GuideChapter chapter;
                chapter.id = id;
                chapter.name = std::string(engine::trim(std::string_view(rest).substr(words[1].size())));
                out.chapters_.push_back(std::move(chapter));
                return;
            }
            if (key == "entry") {
                finishEntry();
                if (words.size() != 2) return error("expected 'entry <id>'");
                if (out.chapters_.empty()) return error("entry '" + std::string(words[1]) + "' before any chapter");
                if (out.find(words[1])) return error("entry '" + std::string(words[1]) + "' is defined twice");
                GuideEntry e;
                e.id = std::string(words[1]);
                e.chapter = static_cast<int>(out.chapters_.size()) - 1;
                out.chapters_.back().entries.push_back(static_cast<int>(out.entries_.size()));
                out.entries_.push_back(std::move(e));
                entry = &out.entries_.back();
                entryLine = line;
                return;
            }
            if (!entry) return error("'" + std::string(key) + "' outside an entry");
            if (key == "title") {
                if (rest.empty()) return error("expected 'title <text>'");
                entry->title = rest;
            } else if (key == "icon") {
                if (words.size() != 2) return error("expected 'icon <item>'");
                entry->icon = std::string(words[1]);
            } else if (key == "start") {
                if (words.size() != 1) return error("'start' takes nothing");
                entry->start = true;
            } else if (key == "text") {
                if (rest.empty()) return error("expected 'text <paragraph>'");
                entry->text.push_back(rest);
            } else if (key == "tip") {
                if (rest.empty()) return error("expected 'tip <text>'");
                entry->tips.push_back(rest);
            } else if (key == "hint") {
                if (rest.empty()) return error("expected 'hint <text>'");
                entry->hints.push_back(rest);
            } else if (key == "unlock") {
                if (words.size() < 2) return error("expected 'unlock <event> [<subject>] [<value>] [x<count>]'");
                const std::optional<GuideEventKind> kind = parseGuideEvent(words[1]);
                if (!kind) return error("unknown event '" + std::string(words[1]) + "'");
                GuideCondition c;
                c.kind = *kind;
                bool subject = false, value = false, count = false;
                for (std::size_t i = 2; i < words.size(); ++i) {
                    const std::string_view w = words[i];
                    if (w.size() > 1 && w[0] == 'x' && engine::parseInt(w.substr(1))) {
                        if (count) return error("two counts in one 'unlock'");
                        c.count = *engine::parseInt(w.substr(1));
                        if (c.count < 1) return error("a count must be at least 1");
                        count = true;
                    } else if (const std::optional<int> n = engine::parseInt(w)) {
                        if (value) return error("two values in one 'unlock'");
                        c.value = *n;
                        value = true;
                    } else {
                        if (subject) return error("two subjects in one 'unlock' (several 'unlock' lines: any of them)");
                        c.subject = w == "any" ? std::string() : std::string(w);
                        subject = true;
                    }
                }
                entry->unlocks.push_back(std::move(c));
            } else {
                error("unknown key '" + std::string(key) + "'");
            }
        });
        finishEntry();
        return errors.size() == before;
    }
};

bool GuideDb::parse(std::string_view text, GuideDb& out, std::vector<std::string>& errors) {
    return GuideParser::parse(text, out, errors);
}

const GuideEntry* GuideDb::find(std::string_view id) const {
    const int i = indexOf(id);
    return i < 0 ? nullptr : &entries_[static_cast<std::size_t>(i)];
}

int GuideDb::indexOf(std::string_view id) const {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

bool GuideData::load(const std::string& path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        engine::logError("guide: can't read %s", path.c_str());
        return false;
    }
    GuideDb db;
    std::vector<std::string> errors;
    if (!GuideDb::parse(*text, db, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("guide not reloaded: fix the errors above and press F5");
        return false;
    }
    db_ = std::move(db);
    return true;
}

// --- the player's guide -------------------------------------------------------------------------

std::vector<const GuideEntry*> Guide::notify(const GuideDb& db, const GuideEvent& event) {
    std::vector<const GuideEntry*> unlockedNow;
    for (const GuideEntry& e : db.entries()) {
        if (unlocked(e.id)) continue;
        bool open = event.kind == GuideEventKind::Start && e.start;
        for (std::size_t i = 0; i < e.unlocks.size() && !open; ++i) {
            const GuideCondition& c = e.unlocks[i];
            if (!c.matches(event)) continue;
            if (c.count <= 1) {
                open = true;
                break;
            }
            const std::string key = countKey(e.id, static_cast<int>(i));
            int& n = state_.counts[key];
            n += std::max(event.amount, 1);
            if (n >= c.count) open = true;
        }
        if (!open) continue;
        for (std::size_t i = 0; i < e.unlocks.size(); ++i) state_.counts.erase(countKey(e.id, static_cast<int>(i)));
        state_.entries[e.id] = false;
        unlockedNow.push_back(&e);
    }
    return unlockedNow;
}

bool Guide::unlock(std::string_view id) {
    const auto [it, inserted] = state_.entries.try_emplace(std::string(id), false);
    (void)it;
    return inserted;
}

bool Guide::unlocked(std::string_view id) const {
    return state_.entries.contains(std::string(id));
}

bool Guide::unread(std::string_view id) const {
    const auto it = state_.entries.find(std::string(id));
    return it != state_.entries.end() && !it->second;
}

void Guide::markRead(std::string_view id) {
    const auto it = state_.entries.find(std::string(id));
    if (it != state_.entries.end()) it->second = true;
}

int Guide::counted(std::string_view entry, int condition) const {
    const auto it = state_.counts.find(countKey(entry, condition));
    return it == state_.counts.end() ? 0 : it->second;
}

Guide::Progress Guide::progress(const GuideDb& db, int chapter) const {
    Progress p;
    if (chapter < 0 || chapter >= static_cast<int>(db.chapters().size())) return p;
    for (const int i : db.chapters()[static_cast<std::size_t>(chapter)].entries) {
        const GuideEntry& e = db.entries()[static_cast<std::size_t>(i)];
        ++p.total;
        const auto it = state_.entries.find(e.id);
        if (it == state_.entries.end()) continue;
        ++p.unlocked;
        if (!it->second) ++p.unread;
    }
    return p;
}

Guide::Progress Guide::progress(const GuideDb& db) const {
    Progress total;
    for (int c = 0; c < static_cast<int>(db.chapters().size()); ++c) {
        const Progress p = progress(db, c);
        total.unlocked += p.unlocked;
        total.total += p.total;
        total.unread += p.unread;
    }
    return total;
}

}  // namespace rpg
