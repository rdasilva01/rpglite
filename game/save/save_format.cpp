#include "game/save/save_format.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <optional>
#include <system_error>
#include <type_traits>

#include "engine/core/text.h"

namespace rpg {
namespace {

bool isBlank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

template <typename T>
void appendNumber(std::string& out, T value, int base = 10) {
    char buffer[48];
    std::to_chars_result r;
    if constexpr (std::is_floating_point_v<T>) {
        r = std::to_chars(buffer, buffer + sizeof(buffer), value);  // shortest form that reads back exactly
    } else {
        r = std::to_chars(buffer, buffer + sizeof(buffer), value, base);
    }
    out.append(buffer, r.ptr);
}

template <typename T>
bool parseNumber(std::string_view word, T& value, int base = 10) {
    if (word.empty()) return false;
    std::from_chars_result r;
    if constexpr (std::is_floating_point_v<T>) {
        r = std::from_chars(word.data(), word.data() + word.size(), value);
    } else {
        r = std::from_chars(word.data(), word.data() + word.size(), value, base);
    }
    return r.ec == std::errc() && r.ptr == word.data() + word.size();
}

}  // namespace

// --- writing ------------------------------------------------------------------------------------

SaveWriter::SaveWriter(int version) {
    text_.reserve(16 * 1024);
    text_ += kSaveMagic;
    text_ += ' ';
    appendNumber(text_, version);
    text_ += '\n';
}

void SaveWriter::endLine() {
    if (!inLine_) return;
    text_ += '\n';
    inLine_ = false;
}

void SaveWriter::comment(std::string_view text) {
    endLine();
    text_ += "# ";
    for (const char c : text) text_ += c == '\n' || c == '\r' ? ' ' : c;
    text_ += '\n';
}

void SaveWriter::section(std::string_view name) {
    endLine();
    text_ += '[';
    text_ += name;
    text_ += "]\n";
}

SaveWriter& SaveWriter::line(std::string_view key) {
    endLine();
    text_ += key;
    inLine_ = true;
    return *this;
}

SaveWriter& SaveWriter::word(std::string_view word) {
    text_ += ' ';
    if (word.empty()) {
        text_ += '-';
        return *this;
    }
    for (const char c : word) text_ += c == ' ' || c == '\t' || c == '\n' || c == '\r' ? '_' : c;
    return *this;
}

SaveWriter& SaveWriter::i(std::int64_t value) {
    text_ += ' ';
    appendNumber(text_, value);
    return *this;
}

SaveWriter& SaveWriter::u(std::uint64_t value) {
    text_ += ' ';
    appendNumber(text_, value);
    return *this;
}

SaveWriter& SaveWriter::f(float value) {
    text_ += ' ';
    appendNumber(text_, value);
    return *this;
}

SaveWriter& SaveWriter::d(double value) {
    text_ += ' ';
    appendNumber(text_, value);
    return *this;
}

SaveWriter& SaveWriter::id(std::uint64_t value) {
    text_ += ' ';
    appendNumber(text_, value, 16);
    return *this;
}

SaveWriter& SaveWriter::flag(bool value) {
    text_ += value ? " 1" : " 0";
    return *this;
}

SaveWriter& SaveWriter::rest(std::string_view text) {
    text_ += ' ';
    for (const char c : text) text_ += c == '\n' || c == '\r' ? ' ' : c;
    return *this;
}

std::string SaveWriter::finish() {
    endLine();
    text_ += "end\n";
    return std::move(text_);
}

// --- reading ------------------------------------------------------------------------------------

SaveLine::SaveLine(int number, std::string_view text) : number_(number), text_(engine::trim(text)) {
    key_ = next();
}

std::string_view SaveLine::next() {
    while (at_ < text_.size() && isBlank(text_[at_])) ++at_;
    const std::size_t start = at_;
    while (at_ < text_.size() && !isBlank(text_[at_])) ++at_;
    return text_.substr(start, at_ - start);
}

bool SaveLine::done() const {
    std::size_t at = at_;
    while (at < text_.size() && isBlank(text_[at])) ++at;
    return at >= text_.size();
}

std::string_view SaveLine::word() {
    const std::string_view w = next();
    if (w.empty()) ok_ = false;
    return w;
}

std::string SaveLine::text() {
    const std::string_view w = word();
    return w == "-" ? std::string() : std::string(w);
}

std::int64_t SaveLine::i() {
    std::int64_t value = 0;
    if (!parseNumber(word(), value)) ok_ = false;
    return ok_ ? value : 0;
}

int SaveLine::i32() {
    const std::int64_t value = i();
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
        ok_ = false;
        return 0;
    }
    return static_cast<int>(value);
}

std::uint64_t SaveLine::u() {
    std::uint64_t value = 0;
    if (!parseNumber(word(), value)) ok_ = false;
    return ok_ ? value : 0;
}

std::uint32_t SaveLine::u32() {
    const std::uint64_t value = u();
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        ok_ = false;
        return 0;
    }
    return static_cast<std::uint32_t>(value);
}

// Saves never hold infinities or NaNs: one is damage.
float SaveLine::f() {
    float value = 0.0f;
    if (!parseNumber(word(), value) || !std::isfinite(value)) ok_ = false;
    return ok_ ? value : 0.0f;
}

double SaveLine::d() {
    double value = 0.0;
    if (!parseNumber(word(), value) || !std::isfinite(value)) ok_ = false;
    return ok_ ? value : 0.0;
}

std::uint64_t SaveLine::id() {
    std::uint64_t value = 0;
    if (!parseNumber(word(), value, 16)) ok_ = false;
    return ok_ ? value : 0;
}

bool SaveLine::flag() {
    const std::string_view w = word();
    if (w != "0" && w != "1") ok_ = false;
    return w == "1";
}

std::string_view SaveLine::rest() {
    const std::string_view r = engine::trim(text_.substr(std::min(at_, text_.size())));
    at_ = text_.size();
    return r;
}

const SaveSection* SaveText::find(std::string_view name) const {
    for (const SaveSection& s : sections) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

bool splitSave(std::string_view text, int maxVersion, SaveText& out, std::string& error) {
    out = {};
    const std::size_t eol = text.find('\n');
    const std::vector<std::string_view> header =
        engine::splitWords(engine::trim(text.substr(0, eol == std::string_view::npos ? text.size() : eol)));
    if (header.size() != 2 || header[0] != kSaveMagic) {
        error = "not a save file";
        return false;
    }
    const std::optional<int> version = engine::parseInt(header[1]);
    if (!version || *version < 1) {
        error = "bad format version '" + std::string(header[1]) + "'";
        return false;
    }
    if (*version > maxVersion) {
        error = "made by a newer version of the game (save format " + std::to_string(*version) +
                ", this game reads up to " + std::to_string(maxVersion) + ")";
        return false;
    }
    out.version = *version;
    bool ended = false, failed = false;
    engine::forEachLine(text, [&](int number, std::string_view raw) {
        if (number == 1 || failed) return;
        const std::string_view line = engine::trim(raw);
        if (line.empty() || line.front() == '#') return;
        const auto fail = [&](const char* why) {
            error = "line " + std::to_string(number) + ": " + why;
            failed = true;
        };
        if (ended) return fail("text after the end");
        if (line == "end") {
            ended = true;
            return;
        }
        if (line.front() == '[') {
            if (line.size() < 3 || line.back() != ']') return fail("bad section header");
            out.sections.push_back({line.substr(1, line.size() - 2), {}});
            return;
        }
        if (out.sections.empty()) return fail("a line before the first section");
        out.sections.back().lines.emplace_back(number, line);
    });
    if (failed) return false;
    if (!ended) {
        error = "cut short (no 'end' line)";
        return false;
    }
    return true;
}

}  // namespace rpg
