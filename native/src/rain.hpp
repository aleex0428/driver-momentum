// SPDX-License-Identifier: MIT
// 0.3.0: the rain. How wet the track is, each driver's hand in the wet and what both make of this weekend's form. Plain C++
// with no game calls, so the tests can run whole races.
//
// - The water is the launcher's track wetness (0 dry .. 1 soaked), moved slowly so nothing jumps when a shower comes.
// - The hand is -1 (lost in the rain) .. +1 (a rain master), and the grid's hands add up to nothing: the rain changes the
//   order, it doesn't make the field faster. A short list of recognised specialists always has a good one. Everybody else's
//   comes from the game's experience and awareness and a roll kept with the career, so two careers don't have the same ones.
// - In the dry, or with the setting off, the form is exactly the weekend's.
#pragma once

#include "momentum.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rain {

enum class Level { off, light, normal, strong };

inline Level level_of(std::string_view name)
{
    return name == "off" ? Level::off : name == "light" ? Level::light : name == "strong" ? Level::strong : Level::normal;
}

// what a soaked track leaves of the form, and what the hand adds
struct Share {
    float form = 1, hand = 0;
};
inline Share share_of(Level level)
{
    switch (level) {
    case Level::off:
        break;
    case Level::light:
        return {0.85f, 0.35f};
    case Level::normal:
        return {0.70f, 0.70f};
    case Level::strong:
        return {0.60f, 1.00f};
    }
    return {};
}

// A hand worth a mark on the screen: a rain master, or lost in the rain.
constexpr float kGood = 0.45f, kWeak = -0.45f;

// The track's water, smoothed. Without a reading (a launcher that can't tell) it stays as it was; never read, it is dry.
class Water {
public:
    static constexpr float kSeconds = 20;                 // from dry to soaked
    static constexpr float kDry = 0.10f, kSoaked = 0.60f; // of the launcher's 0..1
    void reset() { *this = Water{}; }
    void step(double dt, std::optional<float> reading)
    {
        if (!reading || !std::isfinite(*reading))
            return;
        const float to = std::clamp(*reading, 0.0f, 1.0f), most = float(std::clamp(dt, 0.0, 5.0)) / kSeconds;
        water_ = known_ ? water_ + std::clamp(to - water_, -most, most) : to; // the first reading is the track as it is
        known_ = true;
        // a step at a time, and none back and forth when the reading hovers between two
        const float now = std::clamp((water_ - kDry) / (kSoaked - kDry), 0.0f, 1.0f);
        if (now <= 0 || now >= 1 || std::fabs(now - wet_) >= kStep * 0.99f)
            wet_ = std::round(now / kStep) * kStep;
    }
    bool known() const { return known_; }
    float water() const { return water_; } // 0..1, what the screen says
    // how much of the rain the form feels, 0..1 in steps (the levers are made again at each one)
    float wet() const { return wet_; }

private:
    static constexpr float kStep = 0.05f;
    float water_ = 0, wet_ = 0;
    bool known_ = false;
};

// entrants.drivers' label without a season addon's prefix ("sw22_vettel" -> "vettel")
inline std::string_view plain_label(std::string_view label)
{
    if (label.size() > 5 && label.substr(0, 2) == "sw" && label[2] >= '0' && label[2] <= '9' && label[3] >= '0' && label[3] <= '9' &&
        label[4] == '_')
        label.remove_prefix(5);
    return label;
}

inline bool specialist(std::string_view label)
{
    static constexpr std::string_view known[] = {
        "ayrton_senna",  "michael_schumacher", "micheal_schumacher", "lewis_hamilton", "max_verstappen",  "fernando_alonso",
        "jenson_button", "sebastian_vettel",   "vettel",             "pierre_gasly",   "nico_hulkenberg", "rubens_barrichello"};
    const std::string_view plain = plain_label(label);
    return std::find(std::begin(known), std::end(known), plain) != std::end(known);
}

// a driver's own roll in one career, 0..1: the same every time it is asked
inline float roll_of(uint32_t seed, uint32_t stat, int which)
{
    uint32_t h = momentum::text_hash(std::to_string(seed) + ":" + std::to_string(stat) + ":" + std::to_string(which));
    h ^= h >> 15; // FNV's low bits move little between close texts
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return float(h % 100000u) / 99999.0f;
}

// before even_out
inline float raw_hand(std::string_view label, const momentum::Ratings &ratings, uint32_t seed, uint32_t stat)
{
    if (specialist(label))
        return 0.65f + 0.25f * roll_of(seed, stat, 0);
    float sum = 0;
    int known = 0;
    for (float value : {ratings.experience, ratings.awareness})
        if (value > 0 && value <= 100)
            sum += value, ++known;
    const float skill = known ? std::clamp((sum / float(known) - 75.0f) / 25.0f, -1.0f, 1.0f) : 0.0f;
    // three rolls: most hands near the middle, a few at the ends
    const float dice = (roll_of(seed, stat, 0) + roll_of(seed, stat, 1) + roll_of(seed, stat, 2)) * 2.0f / 3.0f - 1.0f;
    return std::clamp(0.30f * skill + 1.25f * dice, -0.90f, 0.90f);
}

struct Dealt {
    float hand = 0;
    bool keeps = false; // a specialist
};
// Makes the grid's hands add up to nothing. The specialists keep theirs and the others share the difference; only when the
// others can't take any more (a grid full of specialists) does it come off the specialists too.
inline void even_out(std::vector<Dealt> &hands)
{
    float left = 0;
    for (const Dealt &d : hands)
        left += d.hand;
    for (bool keepers : {false, true})
        for (int pass = 0; pass < 8 && std::fabs(left) > 1e-5f; ++pass) {
            auto can = [&](const Dealt &d) { return d.keeps == keepers && (left > 0 ? d.hand > -1 : d.hand < 1); };
            const auto n = std::count_if(hands.begin(), hands.end(), can);
            if (!n)
                break;
            const float each = left / float(n);
            for (Dealt &d : hands)
                if (can(d)) {
                    const float to = std::clamp(d.hand - each, -1.0f, 1.0f);
                    left -= d.hand - to;
                    d.hand = to;
                }
        }
}

inline float form_in(float form, float hand, float wet, Level level)
{
    if (wet <= 0 || level == Level::off)
        return form;
    const Share s = share_of(level);
    return std::clamp(form * (1 + (s.form - 1) * wet) + s.hand * wet * hand, -1.0f, 1.0f);
}

} // namespace rain
