#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rpg {

// --- the save file's text format ----------------------------------------------------------------
//
//   rpglite-save 1             the format and its version (the first line)
//   # a comment                lines starting with '#' are skipped
//   [player]                   a section, up to the next one
//   position 12.5 3.25 -40     a line: a key, then words
//   end                        the last line: a file without it was cut short
//
// Numbers are written in their shortest form that reads back exactly (floats and doubles
// round-trip bit for bit), ids in hex, an empty word as "-". Text that may hold spaces (a
// chest's name) is the rest of its line, so it goes last. Readers skip sections and keys
// they don't know: an older game skips what a newer one adds, and a newer game reads an
// older save with defaults for what it lacks. The version only goes up for changes old
// readers would misread.

inline constexpr std::string_view kSaveMagic = "rpglite-save";

// Builds a save file. Calls chain: w.line("position").f(x).f(y).f(z).
class SaveWriter {
public:
    explicit SaveWriter(int version);

    void comment(std::string_view text);
    void section(std::string_view name);
    // Starts a line with its key (ending the one before).
    SaveWriter& line(std::string_view key);
    SaveWriter& word(std::string_view word);  // one word (spaces become '_'); empty: "-"
    SaveWriter& i(std::int64_t value);
    SaveWriter& u(std::uint64_t value);
    SaveWriter& f(float value);
    SaveWriter& d(double value);
    SaveWriter& id(std::uint64_t value);  // hex
    SaveWriter& flag(bool value);         // 1 or 0
    // The rest of the line: text that may hold spaces (line breaks become spaces). Last.
    SaveWriter& rest(std::string_view text);

    // The file: everything written, then "end".
    std::string finish();

private:
    void endLine();
    std::string text_;
    bool inLine_ = false;
};

// One line of a section, read word by word with typed getters. A word that is missing or
// doesn't parse (or a number that isn't finite) makes the line bad (ok() false) and reads
// as 0 or "".
class SaveLine {
public:
    SaveLine(int number, std::string_view text);

    int number() const { return number_; }  // in the file, for error messages
    std::string_view key() const { return key_; }
    bool ok() const { return ok_; }
    bool done() const;  // no words left

    std::string_view word();  // as written
    std::string text();       // a word, "-" read as ""
    std::int64_t i();
    int i32();
    std::uint64_t u();
    std::uint32_t u32();
    float f();
    double d();
    std::uint64_t id();
    bool flag();
    std::string_view rest();  // everything after the words read so far, trimmed

private:
    std::string_view next();
    int number_ = 0;
    std::string_view text_;
    std::string_view key_;
    std::size_t at_ = 0;
    bool ok_ = true;
};

struct SaveSection {
    std::string_view name;
    std::vector<std::pair<int, std::string_view>> lines;  // (line number, text): views into the file
};

struct SaveText {
    int version = 0;
    std::vector<SaveSection> sections;
    const SaveSection* find(std::string_view name) const;
};

// Splits a save into its sections (views into `text`, which must outlive `out`). False,
// with `error`, if it isn't a save, was made by a newer version than `maxVersion`, or was
// cut short (no "end" line).
bool splitSave(std::string_view text, int maxVersion, SaveText& out, std::string& error);

}  // namespace rpg
