#pragma once

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// Small helpers for the line-based data files (data/*.txt): splitting, trimming and
// strict number parsing.

namespace engine {

// Calls fn(lineNumber, line) for every line, numbered from 1, without the '\n' (a
// trailing '\r' is kept; trim() removes it).
template <typename Fn>
void forEachLine(std::string_view text, Fn fn) {
    int number = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        fn(++number, text.substr(start, end - start));
        start = end + 1;
    }
}

// The line up to a '#' comment.
std::string_view stripComment(std::string_view line);
// Without leading and trailing spaces, tabs and '\r'.
std::string_view trim(std::string_view text);
// Words separated by spaces or tabs.
std::vector<std::string_view> splitWords(std::string_view line);
// Whole-string numbers: "12" parses, "12x" and "" don't.
std::optional<int> parseInt(std::string_view text);
std::optional<float> parseFloat(std::string_view text);
// "3" -> {3, 3}, "2-5" -> {2, 5}. Fails on negative numbers or min > max.
std::optional<std::pair<int, int>> parseRange(std::string_view text);

}  // namespace engine
