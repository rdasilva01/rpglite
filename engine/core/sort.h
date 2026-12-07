#pragma once

#include <utility>

namespace engine {

// Sorts a handful of elements in place: a stable insertion sort, for the first few entries
// of a short fixed array. (std::sort gives the same order for so few, but optimizing
// compilers warn about its code for long ranges reaching past a small array.)
template <class It, class Less>
constexpr void sortFew(It first, It last, Less less) {
    if (first == last) return;
    for (It i = first + 1; i != last; ++i) {
        for (It j = i; j != first && less(*j, *(j - 1)); --j) std::swap(*j, *(j - 1));
    }
}

}  // namespace engine
