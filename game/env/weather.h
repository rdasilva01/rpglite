#pragma once

#include <cstdint>

namespace rpg {

// Light weather: now and then a rain shower. Whether it rains is a pure function of the
// world seed and the clock (TimeOfDay::totalHours), so a game replays the same weather.
// The day is cut in kWeatherSlotHours slots; each one rolls a shower with
// kRainChance, which builds up and dies down over kRainRampHours on either side, so the
// rain never switches on or off at once. The first day is always clear.

inline constexpr double kWeatherSlotHours = 4.0;
inline constexpr double kRainRampHours = 0.6;
inline constexpr float kRainChance = 0.18f;

enum class WeatherMode : std::uint8_t {
    Auto,   // the seed's schedule
    Clear,  // --weather clear
    Rain,   // --weather rain: a steady shower
};

// How hard it rains at `totalHours`: 0 dry .. 1 a downpour.
float rainAt(std::uint32_t seed, double totalHours);
float rainAt(std::uint32_t seed, double totalHours, WeatherMode mode);

}  // namespace rpg
