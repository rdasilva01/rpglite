#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rpg {

// What villagers say, by role: data/dialogue.txt (format in its header).
struct RoleLines {
    std::vector<std::string> first;  // the first time you talk to someone
    std::vector<std::string> lines;  // every time after, in turn
};

// Values for the {placeholders} in lines.
struct DialogueVars {
    std::string_view name;        // the speaker
    std::string_view settlement;  // where they live
    std::string_view kind;        // hut, village, town
    std::string_view role;        // their role's display name
    std::string_view goods;       // vendors at a stall: what it sells
};

class DialogueDb {
public:
    // Each bad line adds one message to `errors` ("line 12: ..."); false if there were any.
    static bool parse(std::string_view text, DialogueDb& out, std::vector<std::string>& errors);

    // The line a villager says on their talk-th conversation (0 = the first), a pure
    // function of (role, villager id, talk): it opens with a "first" line, then walks
    // through the role's lines (mixed with the "any" lines) starting at a place picked by
    // the id. Placeholders are filled in from `vars`. Empty if there are no lines at all.
    std::string line(std::string_view role, std::uint64_t villager, int talk, const DialogueVars& vars) const;
    // One of a role's lines (its "first" lines if it has no others), picked by `seed`, with
    // the placeholders filled in: reactions such as "trade_buy" (data/dialogue.txt). Pure.
    // Empty if the role has none.
    std::string pick(std::string_view role, std::uint32_t seed, const DialogueVars& vars) const;

    const RoleLines* role(std::string_view id) const;
    bool empty() const { return roles_.empty(); }

private:
    std::unordered_map<std::string, RoleLines> roles_;
};

// Replaces {name}, {settlement}, {kind}, {role} and {goods}. Unknown placeholders stay.
std::string fillLine(std::string_view text, const DialogueVars& vars);

}  // namespace rpg
