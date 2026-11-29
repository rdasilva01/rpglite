#pragma once

#include <cstdint>

#include "engine/math/vec.h"
#include "game/lighting.h"

namespace rpg {

// --- the clock -------------------------------------------------------------------------------
//
// Simulated time of day. It runs in the fixed tick (never on frame time), so it stops with
// --freeze-after and blends between ticks like everything else. totalHours() counts up
// from day 0, 00:00 and never wraps (a double keeps it exact for ages); hour() is its
// position in the day. A full day takes kDefaultDayMinutes real minutes by default.

inline constexpr double kHoursPerDay = 24.0;
inline constexpr double kDefaultDayMinutes = 24.0;  // one game hour is one real minute
inline constexpr double kStartHour = 10.0;          // mid-morning: the classic sun angle

class TimeOfDay {
public:
    explicit TimeOfDay(double startHour = kStartHour, double dayMinutes = kDefaultDayMinutes);

    // Advances by `seconds` of simulation, `speed` times faster than normal (F4).
    void tick(double seconds, double speed = 1.0);
    // Jumps to an hour of the current day.
    void setHour(double hour);
    // Jumps to a moment (totalHours(): a loaded save's).
    void setTotalHours(double hours) { total_ = hours; }

    double totalHours() const { return total_; }
    float hour() const;              // [0, 24)
    std::int64_t day() const;        // whole days since day 0
    double dayMinutes() const { return dayMinutes_; }
    double hoursPerSecond() const { return kHoursPerDay / (dayMinutes_ * 60.0); }
    // Seconds of normal-speed time since day 0, 00:00 (clouds drift with it).
    double seconds() const { return total_ / hoursPerSecond(); }

private:
    double total_ = kStartHour;
    double dayMinutes_ = kDefaultDayMinutes;
};

// [0, 24) of any total, negative ones too.
float hourOfDay(double totalHours);

// --- the sun and the moon --------------------------------------------------------------------
//
// The sun rises in the east (+X) at kSunrise, passes south (+Z) at its highest
// (kSunMaxElevation: it stays raking, so low-poly facets keep reading) and sets in the west
// (-X) at kSunset; at night it keeps going round below the horizon. The moon is opposite
// it, so it rises as the sun sets and is up all night.

inline constexpr float kSunrise = 6.0f;
inline constexpr float kSunset = 19.0f;
inline constexpr float kSunMaxElevation = 0.84f;  // radians, about 48 degrees

engine::Vec3 sunDirection(float hour);   // unit vector toward the sun (y < 0 at night)
engine::Vec3 moonDirection(float hour);  // unit vector toward the moon (-sunDirection)

// --- the sky ---------------------------------------------------------------------------------

// Everything the time of day decides about the look: the key light (the sun by day, the
// moon at night), ambient light, fog, the sky dome's gradient, clouds and how night it is.
// Colors are sRGB, blended between palette keyframes (sky.cpp's table), so the world goes
// from soft pastel day through peach and pink dusk to a lavender and denim night.
struct SkyState {
    float hour = 0.0f;
    float rain = 0.0f;  // 0..1, weather.h
    engine::Vec3 sunDir, moonDir;
    // The key light: the sun, or the moon while the sun is down. Its intensity fades to
    // zero as either reaches the horizon, so swapping them never shows.
    engine::Vec3 lightDir;
    engine::Vec3 lightColor;
    float lightIntensity = 0.0f;
    engine::Vec3 ambientSky, ambientGround;
    float ambientIntensity = 0.0f;
    engine::Vec3 zenith, horizon;  // the sky dome, top and bottom; fog is the horizon color
    engine::Vec3 sunColor;         // the sun's disc
    engine::Vec3 glow;             // the halo around the sun near the horizon
    engine::Vec3 moonColor;
    engine::Vec3 cloudLit, cloudShade;
    float daylight = 0.0f;  // 0 night .. 1 day: butterflies, dust motes
    float night = 0.0f;     // 0 day .. 1 night: window glow, lamps, fireflies
    float stars = 0.0f;     // star visibility
    float clouds = 0.0f;    // cloud cover 0..1 (more when it rains)
    int moonPhase = 0;      // 0..7, a step a day: 0 new .. 4 full
};

// The sky at an hour of day (0..24) of day `day`, with `rain` 0..1 greying it over.
SkyState skyAt(float hour, float rain = 0.0f, std::int64_t day = 0);

// The shared lighting uniforms for that sky (fog distances are left to the caller).
LightingSettings lightingFor(const SkyState& sky, bool linear);

}  // namespace rpg
