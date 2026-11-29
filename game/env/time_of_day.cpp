#include "game/env/time_of_day.h"

#include <array>
#include <cmath>

#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Vec3;

Vec3 pal(Pal entry) {
    return engine::toVec3(color(entry));
}

float smoothstep(float edge0, float edge1, float x) {
    const float t = engine::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// One keyframe of the day. Between keys every value blends linearly; the table wraps
// from the last key back to the first across midnight.
struct SkyKey {
    float hour;
    Pal zenith, horizon;  // sky dome; the horizon is also the fog
    Pal light;            // key light color (the sun's, or the moon's at night)
    float lightIntensity;
    Pal ambientSky, ambientGround;
    float ambientIntensity;
    Pal cloudLit, cloudShade;
    Pal glow;             // around the sun when it's low
};

// Day keys (9:00 to 16:30) are exactly the old fixed lighting: a Cream sun at 0.8, a cool
// SkyLight/LavenderLight ambient at 0.4 and Sky fog. Night keeps a strong, cool lavender
// ambient and a pale moon, so it stays pastel and readable instead of going dark.
constexpr std::array<SkyKey, 12> kKeys = {{
    // hour  zenith       horizon          light          I      ambient sky     ambient ground   I     cloud lit       cloud shade     glow
    {0.0f, Pal::Denim, Pal::Violet, Pal::SkyLight, 0.3f, Pal::Blue, Pal::Lavender, 0.57f, Pal::Lavender, Pal::Violet, Pal::Lavender},
    {4.4f, Pal::Denim, Pal::Violet, Pal::SkyLight, 0.3f, Pal::Blue, Pal::Lavender, 0.57f, Pal::Lavender, Pal::Violet, Pal::Lavender},
    {5.4f, Pal::Violet, Pal::Rose, Pal::PinkLight, 0.3f, Pal::Lavender, Pal::Lavender, 0.6f, Pal::Pink, Pal::Violet, Pal::Pink},
    {6.3f, Pal::Lavender, Pal::Peach, Pal::Peach, 0.62f, Pal::LavenderLight, Pal::PinkLight, 0.54f, Pal::PeachLight, Pal::Lavender, Pal::Peach},
    {7.6f, Pal::Sky, Pal::PeachLight, Pal::PeachLight, 0.76f, Pal::SkyLight, Pal::LavenderLight, 0.41f, Pal::Cream, Pal::LavenderLight, Pal::PeachLight},
    {9.0f, Pal::Blue, Pal::Sky, Pal::Cream, 0.8f, Pal::SkyLight, Pal::LavenderLight, 0.4f, Pal::Cream, Pal::LavenderLight, Pal::Butter},
    {16.5f, Pal::Blue, Pal::Sky, Pal::Cream, 0.8f, Pal::SkyLight, Pal::LavenderLight, 0.4f, Pal::Cream, Pal::LavenderLight, Pal::Butter},
    {17.7f, Pal::Sky, Pal::PeachLight, Pal::Butter, 0.78f, Pal::SkyLight, Pal::PeachLight, 0.41f, Pal::Butter, Pal::LavenderLight, Pal::PeachLight},
    {18.6f, Pal::Lavender, Pal::Peach, Pal::Peach, 0.66f, Pal::LavenderLight, Pal::PinkLight, 0.56f, Pal::PeachLight, Pal::Lavender, Pal::Peach},
    {19.4f, Pal::Violet, Pal::Pink, Pal::Pink, 0.4f, Pal::LavenderLight, Pal::Lavender, 0.62f, Pal::Pink, Pal::Violet, Pal::Pink},
    {20.4f, Pal::Denim, Pal::Lavender, Pal::LavenderLight, 0.32f, Pal::Lavender, Pal::Lavender, 0.6f, Pal::Lavender, Pal::Violet, Pal::Lavender},
    {21.4f, Pal::Denim, Pal::Violet, Pal::SkyLight, 0.3f, Pal::Blue, Pal::Lavender, 0.57f, Pal::Lavender, Pal::Violet, Pal::Lavender},
}};

// The sun's angle along its circle: 0 at sunrise, pi at sunset, 2 pi at the next sunrise.
float sunAngle(float hour) {
    constexpr float kDay = kSunset - kSunrise;
    constexpr float kNight = static_cast<float>(kHoursPerDay) - kDay;
    float h = hour - kSunrise;
    if (h < 0.0f) h += static_cast<float>(kHoursPerDay);
    return h <= kDay ? engine::kPi * h / kDay : engine::kPi + engine::kPi * (h - kDay) / kNight;
}

}  // namespace

TimeOfDay::TimeOfDay(double startHour, double dayMinutes)
    : total_(startHour), dayMinutes_(dayMinutes > 0.01 ? dayMinutes : kDefaultDayMinutes) {}

void TimeOfDay::tick(double seconds, double speed) {
    total_ += seconds * speed * hoursPerSecond();
}

void TimeOfDay::setHour(double hour) {
    total_ = static_cast<double>(day()) * kHoursPerDay + std::fmod(std::fmod(hour, kHoursPerDay) + kHoursPerDay, kHoursPerDay);
}

float TimeOfDay::hour() const {
    return hourOfDay(total_);
}

std::int64_t TimeOfDay::day() const {
    return static_cast<std::int64_t>(std::floor(total_ / kHoursPerDay));
}

float hourOfDay(double totalHours) {
    const double h = std::fmod(totalHours, kHoursPerDay);
    const auto hour = static_cast<float>(h < 0.0 ? h + kHoursPerDay : h);
    return hour >= 24.0f ? 0.0f : hour;
}

Vec3 sunDirection(float hour) {
    const float a = sunAngle(hour);
    return {std::cos(a), std::sin(a) * std::sin(kSunMaxElevation), std::sin(a) * std::cos(kSunMaxElevation)};
}

Vec3 moonDirection(float hour) {
    return -sunDirection(hour);
}

SkyState skyAt(float hour, float rain, std::int64_t day) {
    hour = hourOfDay(hour);
    rain = engine::clamp(rain, 0.0f, 1.0f);
    // The two keys around this hour, wrapping over midnight.
    std::size_t next = 0;
    while (next < kKeys.size() && kKeys[next].hour <= hour) ++next;
    const SkyKey& a = kKeys[(next + kKeys.size() - 1) % kKeys.size()];
    const SkyKey& b = kKeys[next % kKeys.size()];
    float span = b.hour - a.hour;
    float into = hour - a.hour;
    if (span <= 0.0f) span += static_cast<float>(kHoursPerDay);
    if (into < 0.0f) into += static_cast<float>(kHoursPerDay);
    const float t = engine::clamp(into / span, 0.0f, 1.0f);
    const auto mix = [t](Pal x, Pal y) { return engine::lerp(pal(x), pal(y), t); };

    SkyState s;
    s.hour = hour;
    s.rain = rain;
    s.sunDir = sunDirection(hour);
    s.moonDir = moonDirection(hour);
    s.zenith = mix(a.zenith, b.zenith);
    s.horizon = mix(a.horizon, b.horizon);
    s.lightColor = mix(a.light, b.light);
    s.ambientSky = mix(a.ambientSky, b.ambientSky);
    s.ambientGround = mix(a.ambientGround, b.ambientGround);
    s.ambientIntensity = engine::lerp(a.ambientIntensity, b.ambientIntensity, t);
    s.cloudLit = mix(a.cloudLit, b.cloudLit);
    s.cloudShade = mix(a.cloudShade, b.cloudShade);
    s.glow = mix(a.glow, b.glow);

    // The key light: whichever of the sun and moon is up, fading out at the horizon.
    const bool sunUp = s.sunDir.y >= 0.0f;
    s.lightDir = sunUp ? s.sunDir : s.moonDir;
    s.lightIntensity = engine::lerp(a.lightIntensity, b.lightIntensity, t) * smoothstep(0.0f, 0.1f, s.lightDir.y);

    s.daylight = smoothstep(-0.03f, 0.2f, s.sunDir.y);
    s.night = 1.0f - smoothstep(-0.12f, 0.05f, s.sunDir.y);
    s.stars = 1.0f - smoothstep(-0.2f, -0.02f, s.sunDir.y);
    s.sunColor = engine::lerp(pal(Pal::Cream), s.lightColor, 0.5f);
    s.moonColor = pal(Pal::Cream);
    s.moonPhase = static_cast<int>(((day % 8) + 8) % 8);
    s.clouds = 0.5f;

    // Rain greys everything toward stone (lavender slate at night), dims the key light and
    // thickens the clouds.
    if (rain > 0.0f) {
        const Vec3 grey = engine::lerp(pal(Pal::StoneLight), pal(Pal::Slate), s.night);
        const float k = 0.65f * rain;
        for (Vec3* c : {&s.zenith, &s.horizon, &s.ambientSky, &s.cloudLit, &s.glow}) *c = engine::lerp(*c, grey, k);
        s.cloudShade = engine::lerp(s.cloudShade, engine::lerp(pal(Pal::Stone), pal(Pal::Slate), 0.5f + 0.5f * s.night), k);
        s.lightColor = engine::lerp(s.lightColor, pal(Pal::StoneLight), k);
        s.lightIntensity *= 1.0f - 0.65f * rain;
        s.ambientIntensity *= 1.0f + 0.2f * rain;
        s.stars *= 1.0f - rain;
        s.clouds = engine::lerp(s.clouds, 1.0f, rain);
    }
    return s;
}

LightingSettings lightingFor(const SkyState& sky, bool linear) {
    LightingSettings s;
    s.linear = linear;
    s.sunDir = sky.lightDir;
    s.sunColor = sky.lightColor;
    s.sunIntensity = sky.lightIntensity;
    s.skyColor = sky.ambientSky;
    s.groundColor = sky.ambientGround;
    s.ambientIntensity = sky.ambientIntensity;
    s.fogColor = sky.horizon;
    return s;
}

}  // namespace rpg
