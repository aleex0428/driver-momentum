// SPDX-License-Identifier: MIT
// Driver Momentum's drawing kit: the thermal palette (ice for a cold driver, magma for a hot one), its letters, and the few
// shapes the screens are built from. 0.3.0: colour is only for what a driver's form says; everything else is white or grey
// on one dark panel, and no text is under 14 px at 1080p. Vector calls only; no textures.
#pragma once
#include <swofty/overlay.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace driver_form::ui {

namespace ov = swofty::overlay;

// ---- palette (RGBA) ----
constexpr uint32_t kPanel = 0x0B0E13EE; // the panel, a little of the track behind it
constexpr uint32_t kStripe = 0xFFFFFF09, kTrack = 0xFFFFFF1A, kMid = 0xFFFFFF59;
constexpr uint32_t kText = 0xF2F5F8FF, kText2 = 0xD5DCE4FF, kSoft = 0xA9B4C0FF;
constexpr uint32_t kCold = 0x7092FFFF, kIce = 0x40BEFFFF, kNeutral = 0x9EAAB8FF, kAmber = 0xFFB23EFF, kMagma = 0xFF5C26FF;
constexpr uint32_t kYou = 0xB7C3FFFF, kYouRow = 0x7F96FF38;
constexpr uint32_t kWater = 0x40BEFFFF, kWaterText = 0xBFE9FFFF, kWaterChip = 0x103247FF, kDryish = 0xD0967AFF;

inline uint32_t alpha(uint32_t rgba, float a)
{
    uint32_t al = static_cast<uint32_t>(std::clamp(a * static_cast<float>(rgba & 0xFF), 0.0f, 255.0f));
    return (rgba & 0xFFFFFF00u) | al;
}

// the colour between two by t (0..1), alpha included
inline uint32_t mix(uint32_t a, uint32_t b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8) {
        float va = static_cast<float>((a >> s) & 0xFF), vb = static_cast<float>((b >> s) & 0xFF);
        out |= static_cast<uint32_t>(va + (vb - va) * t + 0.5f) << s;
    }
    return out;
}

// The thermal scale: -1 cold blue, -0.5 ice, 0 grey, +0.5 amber, +1 magma. Every step reads on the panel (5.9 or more).
inline uint32_t thermal(float v)
{
    v = std::clamp(v, -1.0f, 1.0f);
    if (v < -0.5f)
        return mix(kCold, kIce, (v + 1.0f) * 2.0f);
    if (v < 0.0f)
        return mix(kIce, kNeutral, (v + 0.5f) * 2.0f);
    if (v < 0.5f)
        return mix(kNeutral, kAmber, v * 2.0f);
    return mix(kAmber, kMagma, (v - 0.5f) * 2.0f);
}

// a driver's hand in the wet: water blue for a good one, clay for a weak one
inline uint32_t rain_colour(float hand) { return hand >= 0 ? mix(kNeutral, kWater, hand * 2) : mix(kNeutral, kDryish, -hand * 2); }

inline float ease_out(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

// ---- text ----
// the addon's own letters (data/fonts, Saira Semi Condensed, SIL OFL); without them the launcher's
inline constexpr const char *kFont = "dm-semibold", *kFontBold = "dm-bold";
inline std::atomic<bool> g_fonts{false};

namespace at {
constexpr uint32_t left = ov::align::left | ov::align::middle, right = ov::align::right | ov::align::middle,
                   centre = ov::align::center | ov::align::middle;
}

inline ov::TextStyle ts(float size, uint32_t rgba = kText, uint32_t align = at::left, bool bold = false)
{
    ov::TextStyle s;
    s.size = size;
    s.rgba = rgba;
    s.align = align;
    if (g_fonts.load(std::memory_order_relaxed))
        s.font = bold ? kFontBold : kFont;
    return s;
}

// text bounds, remembered: the same strings are measured every frame. Paint thread only.
inline float text_w(ov::Paint *p, const ov::TextStyle &s, std::string_view t)
{
    static std::unordered_map<std::string, float> cache;
    char head[48];
    std::snprintf(head, sizeof head, "%.2f|", s.size);
    std::string key(head);
    key.append(s.font);
    key += '|';
    key.append(t);
    if (auto it = cache.find(key); it != cache.end())
        return it->second;
    float w = 0, h = 0;
    ov::measure(p, s, t, &w, &h);
    if (cache.size() > 4000)
        cache.clear();
    cache.emplace(std::move(key), w);
    return w;
}

// text cut to a width with "."
inline std::string fit(ov::Paint *p, const ov::TextStyle &s, std::string t, float max_w)
{
    if (text_w(p, s, t) <= max_w)
        return t;
    while (!t.empty() && (text_w(p, s, t + ".") > max_w || t.back() == '-' || t.back() == ' ')) {
        while (t.size() > 1 && (static_cast<unsigned char>(t.back()) & 0xC0) == 0x80) // a letter of more than a byte, whole
            t.pop_back();
        t.pop_back();
    }
    return t + ".";
}

// ---- shapes ----

// a filled convex polygon from points
inline void shape(ov::Paint *p, std::initializer_list<float> xy, uint32_t col)
{
    float pts[16];
    uint32_t n = 0;
    for (float v : xy)
        if (n < 16)
            pts[n++] = v;
    ov::polygon(p, pts, n / 2, col);
}

inline void triangle(ov::Paint *p, float cx, float cy, float s, bool up, uint32_t col)
{
    if (up)
        shape(p, {cx - s, cy + s * 0.7f, cx + s, cy + s * 0.7f, cx, cy - s * 0.8f}, col);
    else
        shape(p, {cx - s, cy - s * 0.7f, cx + s, cy - s * 0.7f, cx, cy + s * 0.8f}, col);
}

inline void cross(ov::Paint *p, float cx, float cy, float s, float t, uint32_t col)
{
    ov::line(p, cx - s, cy - s, cx + s, cy + s, t, col);
    ov::line(p, cx + s, cy - s, cx - s, cy + s, t, col);
}

// a drop of water: full for a good hand in the wet; empty and struck through for a weak one
inline void drop(ov::Paint *p, float cx, float cy, float s, bool good)
{
    constexpr int kArc = 14;
    float xy[2 * (kArc + 2)];
    const float r = s * 0.72f, y = cy + s * 0.34f;
    int n = 0;
    xy[n++] = cx;
    xy[n++] = cy - s;
    for (int i = 0; i <= kArc; ++i) { // round the bottom, from one side's tangent to the other's
        const float a = -0.42f + (3.14159265f + 0.84f) * float(i) / float(kArc);
        xy[n++] = cx + std::cos(a) * r;
        xy[n++] = y + std::sin(a) * r;
    }
    if (good) {
        ov::polygon(p, xy, uint32_t(n / 2), kWater);
        return;
    }
    ov::polyline(p, xy, uint32_t(n / 2), std::max(1.0f, s * 0.24f), kDryish, true);
    ov::line(p, cx - s * 0.9f, cy + s * 0.9f, cx + s * 0.9f, cy - s * 0.9f, std::max(1.0f, s * 0.26f), kDryish);
}

// a key's cap; returns its width
inline float keycap(ov::Paint *p, float x, float cy, std::string_view label, float k)
{
    ov::TextStyle s = ts(14 * k, kText, at::centre, true);
    const float w = std::max(28 * k, text_w(p, s, label) + 12 * k), h = 20 * k;
    ov::rect_rounded(p, x, cy - h / 2, w, h, 4 * k, 0xFFFFFF26);
    ov::text(p, x + w / 2, cy, s, label);
    return w;
}

} // namespace driver_form::ui
