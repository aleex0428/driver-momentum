// SPDX-License-Identifier: MIT
// The Form Guide (0.3.0: redrawn from scratch, a quarter of the size and with letters to read at speed). One key:
// - on track the strip: three drivers that matter now;
// - a press opens it. In a race the Battle comes first: the two cars ahead, you and the two behind, with the gap and what
//   their form says. Then the whole grid on one tower, a page at a time: Form (this weekend's), Season (their last five
//   results, in a career) and Rain (their hand in the wet). A tap goes to the next, holding the key closes.
// Heat is the only colour: from ice (cold) to magma (hot). It never takes the mouse or the keys from the game.
// The game's thread fills the rows (set); the render thread draws them.
#pragma once
#include <swofty/mixin.hpp>
#include <swofty/hud_slot.hpp>
#include <swofty/overlay.hpp>

#include "guide_key.hpp"
#include "rain.hpp"
#include "seen_line.hpp"
#include "ui_kit.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace driver_form::guide {

namespace ov = swofty::overlay;
using namespace driver_form::ui;

// What a driver is doing right now, from the race's patches.
enum class Moment { none, hot, bad, mistake };

struct Row {
    std::string label;
    std::string tag;    // "HOT STREAK", "SLUMP", "FLYING", "STRUGGLING", "STEADY", "ERRATIC" or ""
    int recent[5]{-1, -1, -1, -1, -1}; // newest first: a position, 0 retired, -1 none, -2 disqualified, -3 not classified
    float form = 0;     // the form as the track is now, -1 .. +1
    float hand = 0;     // in the wet, -1 .. +1
    std::string role;   // the strip outside a race: "HOT", "COLD", "MATE"
    float streak = 0;   // -1 .. +1
    uint32_t team = 0;  // the team's colour, 0xRRGGBB; 0 unknown
    int position = 0;   // in the race; 0 unknown
    float gap = 0;      // seconds to you along the road: above 0 ahead, below 0 behind; 0 unknown
    Moment moment = Moment::none;
    bool human = false; // your car: shown, never changed
    bool record = false; // the career has races for this driver
};

struct Data {
    std::vector<Row> rows;     // best form first, yours last
    std::vector<Row> battle;   // a race: up to two cars ahead, yours and two behind, in their order on the road
    std::vector<Row> compact;  // the strip's rows (up to three)
    bool career = false;       // a career: streaks and results; a Grand Prix: the weekend's form only
    bool race = false;
    bool rain = false;         // the Rain setting is on
    float water = 0;           // how wet the track is, 0 .. 1
};

enum class View { battle, form, season, rain };

inline std::mutex g_lock;
inline Data g_data;
inline std::atomic<bool> g_live{false};     // a session with a grid is running
inline std::atomic<bool> g_hint_on{true};   // the "Form Guide reminder" setting
inline std::atomic<bool> g_hint_new{false}; // the reminder may show (set by the game's thread)
inline std::atomic<bool> g_reduced{false};  // "Form Guide motion: Reduced": no slide
inline SeenLine g_seen;                     // tools/humo.py's "seen" line: marked here, logged by frame()
inline std::atomic<bool> g_compact_on{true}; // the strip on track while the panel is closed
inline std::atomic<bool> g_hud_hidden{false}; // 0.2.0: the game hides its race HUD (replays, cutscenes, photo mode)
inline Binding g_key;                       // g_lock: the key, and the wheel's button (-1 none)
inline int g_wheel = -1;
inline std::atomic<bool> g_learn_asked{false}; // "Set wheel button" was pressed
inline std::atomic<int> g_learnt{-1};          // the button just learnt, for the game's thread to keep; -1 nothing

inline void set_key(const Binding &key, int wheel)
{
    std::lock_guard lock(g_lock);
    g_key = key;
    g_wheel = wheel;
}

inline void set(Data data, bool hint = false)
{
    std::lock_guard lock(g_lock);
    g_data = std::move(data);
    g_live = true;
    if (hint)
        g_hint_new = true;
}

inline void clear()
{
    g_live = false;
    std::lock_guard lock(g_lock);
    g_data = Data{};
}

// ---- readings ----

inline int heat_index(float v) { return int(std::lround(std::clamp(v, -1.0f, 1.0f) * 100)); }

inline std::string signed_text(int v)
{
    return v > 0 ? "+" + std::to_string(v) : v < 0 ? "\xE2\x88\x92" + std::to_string(-v) : "0";
}

inline std::string gap_text(float gap)
{
    char b[16];
    if (gap == 0 || std::fabs(gap) >= 99.95f)
        return {};
    std::snprintf(b, sizeof b, "%.1fs", double(std::fabs(gap))); // no sign: beside a form's it read as another form
    return b;
}

constexpr float kWetShown = 0.10f; // the chip, and the words about the rain, from here

// The word under a rival's name: what they are doing now, then the rain, then their form or their season.
struct Word {
    std::string text;
    uint32_t col = kSoft;
};
inline Word word_of(const Row &r, const Data &d)
{
    if (r.moment == Moment::mistake)
        return {"MISTAKE", kText};
    if (r.moment == Moment::bad)
        return {"LOSING TIME", kIce};
    if (r.moment == Moment::hot)
        return {"ON A CHARGE", kMagma};
    if (d.rain && d.water >= 0.25f) {
        if (r.hand >= rain::kGood && r.form > 0.3f)
            return {"RAIN MASTER", kWater};
        if (r.hand <= rain::kWeak && r.form < 0)
            return {"LOST IN THE RAIN", kDryish};
    }
    if (r.tag == "HOT STREAK" || r.tag == "SLUMP")
        return {r.tag, thermal(r.streak)};
    if (r.tag == "STEADY" || r.tag == "ERRATIC")
        return {r.tag, kSoft};
    // in the wet the form isn't the one the tag was given for
    return r.form >= 0.6f ? Word{"FLYING", thermal(r.form)} : r.form <= -0.6f ? Word{"STRUGGLING", thermal(r.form)} : Word{};
}

inline void moment_mark(ov::Paint *p, float x, float cy, float k, Moment m)
{
    if (m == Moment::hot)
        triangle(p, x, cy, 6 * k, true, kMagma);
    else if (m == Moment::bad)
        triangle(p, x, cy, 6 * k, false, kIce);
    else if (m == Moment::mistake)
        cross(p, x, cy, 4.5f * k, 2.2f * k, kText);
}

// the pages there are now, in the order a tap goes through them
inline std::vector<View> views_of(const Data &d)
{
    std::vector<View> v;
    if (d.race && d.battle.size() >= 2)
        v.push_back(View::battle);
    v.push_back(View::form);
    if (d.career && std::any_of(d.rows.begin(), d.rows.end(), [](const Row &r) { return r.record; }))
        v.push_back(View::season); // from the career's second race
    if (d.rain)
        v.push_back(View::rain);
    return v;
}

// ---- the panel ----
namespace hs = swofty::hud_slot;
// The launcher's hud.slot: the player moves, scales and switches each off in the game's own HUD editor. The same ids, rects
// and anchors as hud/slots.json. Without the core's export they stay in their default boxes.
inline constexpr hs::Slot kPanelSlot{"panel", "Form Guide", 0.83125f, 0.1037f, 0.15625f, 0.6019f, hs::Anchor::right};
inline constexpr hs::Slot kStripSlot{"strip", "Driver Momentum", 0.8646f, 0.24f, 0.1229f, 0.0907f, hs::Anchor::right};
inline constexpr hs::Slot kHintSlot{"hint", "Form Guide reminder", 0.8438f, 0.66f, 0.1437f, 0.05f, hs::Anchor::right};
inline constexpr float kPanelW = 300, kPanelH = 650, kStripW = 236, kStripH = 98, kHintH = 54; // at 1080p
inline constexpr float kHead = 42, kFoot = 36;

struct Box {
    float x, y, w, h, k;
};

// A small screen never makes it too small to read by itself (on 720p the names are 12 px); the player can, in the editor.
inline float scale_of(const hs::Placement &at, float unit_h) { return std::max(at.h / unit_h, 0.72f * std::min(at.scale, 1.0f)); }

// the left or top edge of something `size` long whose slot asks for `from`, kept on a screen `screen` long
inline float on_screen(float from, float size, float screen) { return std::max(0.0f, std::min(from, screen - size)); }

// where a drawing of w x h goes: against its slot's right edge, and whole on the screen
inline void put(ov::Paint *p, const hs::Placement &at, float w, float h, float &x, float &y)
{
    float W = 0, H = 0;
    ov::size(p, &W, &H);
    x = on_screen(at.x + at.w - w, w, W);
    y = on_screen(at.y, h, H);
}

// the frame of the panel and its title; returns its box
inline Box panel(ov::Paint *p, const hs::Placement &at, float height, std::string_view title, const Data &d, size_t page, size_t pages,
                 const std::string &key)
{
    const float k = scale_of(at, kPanelH), w = kPanelW * k;
    Box b{0, 0, w, height * k, k};
    put(p, at, b.w, b.h, b.x, b.y);
    ov::rect_rounded(p, b.x, b.y, b.w, b.h, 6 * k, kPanel);
    const float cy = b.y + 21 * k;
    ov::text(p, b.x + 14 * k, cy, ts(19 * k, kText, at::left, true), title);
    float right = b.x + b.w - 14 * k;
    if (pages > 1) {
        for (size_t i = pages; i-- > 0;) {
            right -= 9 * k;
            ov::rect_rounded(p, right, cy - 2 * k, 9 * k, 4 * k, 2 * k, i == page ? kText : alpha(kText, 0.25f));
            right -= 5 * k;
        }
        right -= 5 * k;
    }
    if (d.rain && d.water >= kWetShown) {
        char wet[24];
        std::snprintf(wet, sizeof wet, "WET %d%%", int(std::lround(d.water * 100)));
        const ov::TextStyle s = ts(14 * k, kWaterText, at::right);
        const float tw = text_w(p, s, wet);
        ov::rect_rounded(p, right - tw - 32 * k, cy - 11 * k, tw + 32 * k, 22 * k, 4 * k, kWaterChip);
        drop(p, right - tw - 19 * k, cy, 7 * k, true);
        ov::text(p, right - 8 * k, cy, s, wet);
    }
    const float fy = b.y + b.h - 18 * k;
    const ov::TextStyle fs = ts(14 * k, kSoft);
    const float kw = key.empty() ? 0 : keycap(p, b.x + 14 * k, fy, key, k);
    if (kw > 0 && pages > 1)
        ov::text(p, b.x + 14 * k + kw + 8 * k, fy, fs, "next page");
    if (kw > 0)
        ov::text(p, b.x + b.w - 14 * k, fy, ts(14 * k, kSoft, at::right), "hold: close");
    return b;
}

// a value from the middle of its track: to the right above 0, to the left below
inline void bar(ov::Paint *p, float mid, float cy, float half, float k, float v, uint32_t col)
{
    ov::rect_rounded(p, mid - half, cy - 2 * k, half * 2, 4 * k, 2 * k, kTrack);
    const float len = half * std::min(std::fabs(v), 1.0f);
    if (len > 0.5f)
        ov::rect_rounded(p, v > 0 ? mid : mid - len, cy - 4 * k, len, 8 * k, 2 * k, col);
    ov::rect(p, mid - 0.75f * k, cy - 6 * k, 1.5f * k, 12 * k, kMid);
}

inline void team_mark(ov::Paint *p, float x, float cy, float h, float k, uint32_t team)
{
    ov::rect_rounded(p, x, cy - h / 2, 4 * k, h, 2 * k, team ? (team << 8) | 0xFF : alpha(kSoft, 0.5f));
}

inline void result_cell(ov::Paint *p, float x, float cy, float h, float k, int result, float size)
{
    if (result == -1)
        return;
    uint32_t back = 0x1B212AFF, ink = kText2;
    std::string text = std::to_string(result);
    if (result <= 0) {
        back = 0x3A1D24FF;
        ink = 0xFF9AA8FF;
        text = result == 0 ? "R" : result == -2 ? "DQ" : "NC";
    } else if (result <= 3) {
        back = kAmber;
        ink = 0x231400FF;
    } else if (result <= 8) {
        back = 0x4A3A22FF;
        ink = 0xFFD9A0FF;
    }
    ov::rect_rounded(p, x, cy - h / 2, 29 * k, h, 3 * k, back);
    ov::text(p, x + 14.5f * k, cy, ts(size, ink, at::centre), text);
}

// the whole grid: 22 cars at their full height, up to 26 a little tighter in the same box
inline void draw_tower(ov::Paint *p, const Data &d, const hs::Placement &at, View view, size_t page, size_t pages, const std::string &key)
{
    const float room = kPanelH - kHead - kFoot, rows = float(std::max<size_t>(d.rows.size(), 1));
    const float rh = std::min(26.0f, room / rows);
    const Box b = panel(p, at, kHead + kFoot + rh * rows, view == View::form ? "FORM" : view == View::season ? "LAST 5 RACES" : "RAIN", d, page,
                        pages, key);
    const float k = b.k, tight = rh / 26;
    std::vector<const Row *> order;
    for (const Row &r : d.rows)
        order.push_back(&r);
    if (view == View::rain)
        std::stable_sort(order.begin(), order.end(), [](const Row *x, const Row *y) {
            return x->human != y->human ? !x->human : x->hand > y->hand;
        });
    const ov::TextStyle name = ts(17 * k * std::max(tight, 0.9f), kText), value = ts(18 * k * std::max(tight, 0.9f), kText, at::right, true);
    float y = b.y + kHead * k;
    int line = 0;
    for (const Row *row : order) {
        const Row &r = *row;
        const float h = rh * k, cy = y + h / 2, rx = b.x + b.w - 14 * k, mid = b.x + 206 * k;
        if (r.human)
            ov::rect_rounded(p, b.x + 6 * k, y, b.w - 12 * k, h, 3 * k, kYouRow);
        else if (line % 2 == 0)
            ov::rect_rounded(p, b.x + 6 * k, y, b.w - 12 * k, h, 3 * k, kStripe);
        team_mark(p, b.x + 10 * k, cy, 16 * k * tight, k, r.team);
        const float name_x = b.x + 22 * k;
        const bool marks = view == View::form && !r.human;
        const float drop_x = b.x + 156 * k, moment_x = b.x + 136 * k;
        const bool wet_mark = marks && d.rain && (r.hand >= rain::kGood || r.hand <= rain::kWeak);
        const float to = view == View::season ? b.x + 124 * k
                         : r.human            ? rx - 34 * k
                         : marks && r.moment != Moment::none ? moment_x - 9 * k
                         : wet_mark                          ? drop_x - 9 * k
                                                             : mid - 40 * k;
        ov::text(p, name_x, cy, name, fit(p, name, r.label, to - name_x));
        if (view == View::season) {
            for (int i = 0; i < 5; ++i)
                result_cell(p, b.x + (128 + 32 * float(i)) * k, cy, h - 6 * k * tight, k, r.recent[i], 15 * k * std::max(tight, 0.9f));
            if (!r.record)
                ov::text(p, rx, cy, ts(14 * k, kSoft, at::right), "no races yet");
        } else if (r.human) {
            ov::text(p, rx, cy, ts(15 * k, kYou, at::right, true), "YOU");
        } else {
            const float v = view == View::form ? r.form : r.hand;
            const uint32_t col = view == View::form ? thermal(v) : rain_colour(v);
            if (marks) {
                moment_mark(p, moment_x, cy, k * tight, r.moment);
                if (wet_mark)
                    drop(p, drop_x, cy, 7 * k * tight, r.hand > 0);
            }
            bar(p, mid, cy, 34 * k, k * tight, v, col);
            ov::TextStyle s = value;
            s.rgba = col;
            ov::text(p, rx, cy, s, signed_text(heat_index(v)));
        }
        y += h;
        ++line;
    }
}

// the cars around yours
inline void draw_battle(ov::Paint *p, const Data &d, const hs::Placement &at, size_t page, size_t pages, const std::string &key)
{
    constexpr float kRow = 46, kLast = 32;
    const Box b = panel(p, at, kHead + kRow * float(d.battle.size()) + kLast + kFoot, "BATTLE", d, page, pages, key);
    const float k = b.k, rx = b.x + b.w - 14 * k;
    float y = b.y + kHead * k;
    for (const Row &r : d.battle) {
        const float h = 42 * k, cy = y + h / 2;
        const uint32_t col = r.human ? kYou : thermal(r.form);
        ov::rect_rounded(p, b.x + 6 * k, y, b.w - 12 * k, h, 4 * k, r.human ? kYouRow : alpha(col, 0.13f));
        if (r.position > 0)
            ov::text(p, b.x + 14 * k, cy, ts(17 * k, r.human ? kYou : kSoft, at::left, r.human), "P" + std::to_string(r.position));
        const float name_x = b.x + 52 * k;
        if (r.human) {
            const ov::TextStyle ns = ts(19 * k, kText);
            ov::text(p, rx, cy, ts(16 * k, kYou, at::right, true), "YOU");
            ov::text(p, name_x, cy, ns, fit(p, ns, r.label, rx - 40 * k - name_x));
        } else {
            const ov::TextStyle vs = ts(25 * k, col, at::right, true), gs = ts(17 * k, kText2, at::right), ns = ts(19 * k, kText), ws = ts(14 * k, col);
            const std::string gap = gap_text(r.gap);
            const float gap_right = rx - text_w(p, vs, "\xE2\x88\x92" "100") - 8 * k;
            const float to = gap_right - (gap.empty() ? 0 : text_w(p, gs, gap) + 8 * k);
            ov::text(p, rx, cy, vs, signed_text(heat_index(r.form)));
            if (!gap.empty())
                ov::text(p, gap_right, cy, gs, gap);
            Word word = word_of(r, d);
            const bool two = !word.text.empty();
            ov::text(p, name_x, two ? cy - 8 * k : cy, ns, fit(p, ns, r.label, to - name_x));
            if (two) {
                ov::TextStyle s = ws;
                s.rgba = word.col;
                ov::text(p, name_x, cy + 11 * k, s, fit(p, s, word.text, to - name_x));
            }
        }
        y += kRow * k;
    }
    // the hottest driver of the grid
    if (!d.rows.empty() && !d.rows.front().human) {
        const Row &r = d.rows.front();
        const float cy = y + kLast * k / 2 - 1 * k;
        const ov::TextStyle ls = ts(14 * k, kSoft), ns = ts(16 * k, kText);
        const float lw = text_w(p, ls, "HOTTEST");
        ov::text(p, b.x + 14 * k, cy, ls, "HOTTEST");
        ov::text(p, b.x + 24 * k + lw, cy, ns, fit(p, ns, r.label, rx - 50 * k - (b.x + 24 * k + lw)));
        ov::text(p, rx, cy, ts(17 * k, thermal(r.form), at::right, true), signed_text(heat_index(r.form)));
    }
}

inline void draw_view(ov::Paint *p, const Data &d, const hs::Placement &at, View view, const std::string &key)
{
    if (!at.visible || at.w <= 0 || at.h <= 0)
        return;
    const std::vector<View> all = views_of(d);
    size_t page = size_t(std::find(all.begin(), all.end(), view) - all.begin());
    if (page >= all.size()) { // a page that isn't there any more
        page = 0;
        view = all.front();
    }
    if (view == View::battle)
        draw_battle(p, d, at, page, all.size(), key);
    else
        draw_tower(p, d, at, view, page, all.size(), key);
}

// ---- the strip and the reminder ----

inline float slot_opacity(const hs::Placement &at) // the game's opacity, 0..1 (a percentage taken as one, to be safe)
{
    return std::clamp(at.opacity > 1.5f ? at.opacity / 100.0f : at.opacity, 0.0f, 1.0f);
}

// three drivers that matter now, while the panel is closed
inline void draw_strip(ov::Paint *p, const Data &d, const hs::Placement &at)
{
    if (d.compact.empty() || !at.visible || at.w <= 0 || at.h <= 0)
        return;
    const float k = scale_of(at, kStripH), w = kStripW * k, rh = 30 * k, all = 8 * k + rh * float(d.compact.size());
    float x = 0, y = 0;
    put(p, at, w, all, x, y);
    ov::OpacityScope fade(p, slot_opacity(at));
    ov::rect_rounded(p, x, y, w, all, 6 * k, kPanel);
    const ov::TextStyle first = ts(15 * k, kSoft), ns = ts(18 * k, kText);
    float role_w = 0;
    auto role = [](const Row &r) { return r.position > 0 && r.role.empty() ? "P" + std::to_string(r.position) : r.role; };
    for (const Row &r : d.compact)
        role_w = std::max(role_w, text_w(p, first, role(r)));
    y += 4 * k;
    for (const Row &r : d.compact) {
        const float cy = y + rh / 2, rx = x + w - 12 * k, name_x = x + 14 * k + role_w + 8 * k;
        const uint32_t col = r.human ? kYou : thermal(r.form);
        ov::rect_rounded(p, x + 4 * k, y + 2 * k, 4 * k, rh - 4 * k, 2 * k, col);
        ov::text(p, x + 14 * k, cy, first, role(r));
        const ov::TextStyle vs = ts(20 * k, col, at::right, true), gs = ts(15 * k, kText2, at::right);
        float to = rx - text_w(p, vs, "+100") - 6 * k;
        ov::text(p, rx, cy, r.human ? ts(15 * k, kYou, at::right, true) : vs, r.human ? std::string("YOU") : signed_text(heat_index(r.form)));
        if (r.moment != Moment::none) {
            moment_mark(p, to - 8 * k, cy, k, r.moment);
            to -= 20 * k;
        } else if (const std::string gap = gap_text(r.gap); !gap.empty()) {
            ov::text(p, to, cy, gs, gap);
            to -= text_w(p, gs, gap) + 6 * k;
        }
        ov::text(p, name_x, cy, ns, fit(p, ns, r.label, to - name_x));
        y += rh;
    }
}

constexpr float kHintSeconds = 7;

// The reminder of the key, a few seconds at each weekend's first session; `text` when it has something else to say.
inline void draw_hint(ov::Paint *p, const Data &d, float t, const hs::Placement &at, const std::string &key, const char *title = nullptr,
                      const char *text = nullptr)
{
    if (t < 0 || t > kHintSeconds || !at.visible || at.h <= 0 || (key.empty() && !title))
        return;
    const float k = scale_of(at, kHintH), h = kHintH * k;
    const float in = g_reduced.load() ? 1.0f : ease_out(t / 0.25f) * (1 - ease_out((t - (kHintSeconds - 0.3f)) / 0.3f));
    int good = 0;
    for (const Row &r : d.rows)
        good += !r.human && r.hand >= rain::kGood;
    const bool wet = d.rain && d.water >= kWetShown;
    const std::string sub = text ? std::string(text)
                            : wet && good ? "It is wet: " + std::to_string(good) + (good == 1 ? " driver is" : " drivers are") + " good in it"
                                          : std::string("Who is hot and who is cold");
    const ov::TextStyle ts1 = ts(17 * k, kText, at::left, true), ts2 = ts(14 * k, kSoft);
    const std::string head = title ? title : "FORM GUIDE";
    const float kw = title ? 0 : std::max(28 * k, text_w(p, ts(14 * k, kText, at::centre, true), key) + 12 * k) + 10 * k;
    const float w = 28 * k + kw + std::max(text_w(p, ts1, head), text_w(p, ts2, sub));
    float x = 0, y = 0;
    put(p, at, w, h, x, y);
    ov::OpacityScope fade(p, slot_opacity(at) * in);
    ov::rect_rounded(p, x, y, w, h, 6 * k, kPanel);
    if (!title)
        keycap(p, x + 14 * k, y + h / 2, key, k);
    ov::text(p, x + 14 * k + kw, y + 18 * k, ts1, head);
    ov::text(p, x + 14 * k + kw, y + 37 * k, ts2, sub);
}

inline hs::Placement slot_place(const hs::Slot &s, float W, float H, std::atomic<int> &last)
{
    hs::Placement at;
    hs::Result r = hs::get(s, W, H, at);
    if (int(r) != last.exchange(int(r)))
        swofty::log("[driver-momentum] hud slot %s: %s", s.id,
                    r == hs::Result::ok ? "ok" : r == hs::Result::no_slot ? "not loaded yet (its default box)" : "unavailable (its default box)");
    return at;
}

// the editor rows' names, once the core knows the slots
inline void name_slots()
{
    static std::atomic<bool> done[3];
    const hs::Slot *slots[] = {&kPanelSlot, &kStripSlot, &kHintSlot};
    for (int i = 0; i < 3; ++i)
        if (!done[i].load() && hs::declare(*slots[i]) == hs::Result::ok)
            done[i] = true;
}

// what the game's HUD editor shows in the boxes while the player places them
inline Data sample_data()
{
    Data d;
    d.career = d.race = d.rain = true;
    d.water = 0.4f;
    for (int i = 0; i < 22; ++i) {
        Row r;
        r.label = i == 21 ? "YOU" : "DRIVER " + std::to_string(i + 1);
        r.form = 1 - float(i) / 10;
        r.hand = float((i * 7) % 21) / 10 - 1;
        r.human = i == 21;
        r.position = i + 1;
        r.gap = i == 21 ? 0 : i < 11 ? 1.2f : -0.8f;
        d.rows.push_back(r);
    }
    for (int i : {2, 7, 21, 12, 18})
        d.battle.push_back(d.rows[size_t(i)]);
    for (int i : {2, 12, 7})
        d.compact.push_back(d.rows[size_t(i)]);
    return d;
}

// The overlay's paint callback (render thread).
inline void paint(ov::Paint *p, void *)
{
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point zero = Clock::now();
    static bool open = false, hint = false;
    static View view = View::form;
    static KeyPress press;
    static WheelLearn learn;
    static bool was_down = false;
    static double opened = 0, hint_from = 0, learn_said = -100;
    static bool learn_ok = false;
    static std::atomic<int> state[3] = {-1, -1, -1};
    const double now = std::chrono::duration<double>(Clock::now() - zero).count();

    float W = 0, H = 0;
    ov::size(p, &W, &H);
    name_slots();
    const hs::Placement at_panel = slot_place(kPanelSlot, W, H, state[0]), at_strip = slot_place(kStripSlot, W, H, state[1]),
                        at_hint = slot_place(kHintSlot, W, H, state[2]);
    Binding key;
    int wheel = -1;
    {
        std::lock_guard lock(g_lock);
        key = g_key;
        wheel = g_wheel;
    }
    const std::string name = key_name(key, wheel);
    if (at_panel.editor_open || at_strip.editor_open || at_hint.editor_open) {
        const Data sample = sample_data();
        {
            // the strip and the reminder have their places over the panel's (they never show at once): it stays behind them
            ov::OpacityScope fade(p, slot_opacity(at_panel) * 0.4f);
            draw_view(p, sample, at_panel, View::form, name);
        }
        draw_strip(p, sample, at_strip);
        draw_hint(p, sample, 1.5f, at_hint, name.empty() ? "F6" : name);
        return;
    }

    const ov::Input in = ov::input(p);
    // the wheel's button being learnt: from the settings, in a session or out of it
    if (g_learn_asked.exchange(false))
        learn.start(now);
    if (learn.on()) {
        const std::optional<int> got = learn.frame(in.joy_buttons, now);
        if (got)
            g_learnt = *got;
        if (!learn.on()) {
            learn_ok = got.has_value();
            learn_said = now;
        }
    }
    if (learn.on() || now - learn_said < 3) {
        // in the reminder's place even when the player has hidden the reminder: he has just asked for this one
        hs::Placement here = at_hint;
        here.visible = true;
        here.opacity = 1;
        draw_hint(p, Data{}, 1, here, "", learn.on() ? "WHEEL BUTTON" : learn_ok ? "WHEEL BUTTON SET" : "NO BUTTON SET",
                  learn.on() ? "Hold the one you want for a second" : learn_ok ? "It opens the Form Guide" : "Try again from the settings");
        was_down = true; // the button being learnt is not a press
        press.reset();
        return;
    }
    const bool down = key.down(in) || (wheel >= 0 && in.joy_held(uint32_t(wheel)));
    const bool hit = key.pressed(in, was_down) || (wheel >= 0 && in.joy_hit(uint32_t(wheel)));
    was_down = down;

    if (!g_live.load()) {
        open = hint = false;
        press.reset();
        return;
    }
    // the reminder waits for the race HUD: a session starts behind the track's intro and the grid
    if (!g_hud_hidden.load() && g_hint_new.exchange(false) && g_hint_on.load()) {
        hint_from = now;
        hint = true;
    }
    const KeyPress::What what = press.frame(hit, down, now);
    const bool compact = !open && g_compact_on.load();
    if (!open && !hint && !compact && what == KeyPress::none)
        return;
    Data data;
    {
        std::lock_guard lock(g_lock);
        data = g_data;
    }
    if (data.rows.empty())
        return;
    // hidden in the HUD editor, the panel never opens: the key would only take the strip away
    open = open && at_panel.visible;
    if (const std::vector<View> all = views_of(data); std::find(all.begin(), all.end(), view) == all.end())
        view = all.front(); // the page it was on isn't there any more
    if (!open && at_panel.visible && (what == KeyPress::press || what == KeyPress::tap)) {
        press.done();
        open = true;
        hint = false; // found it
        g_hint_new = false;
        opened = now;
        view = views_of(data).front();
        swofty::log("[driver-momentum] Form Guide opened");
    } else if (open && what == KeyPress::hold) {
        open = false;
        swofty::log("[driver-momentum] Form Guide closed");
    } else if (open && what == KeyPress::tap) {
        const std::vector<View> all = views_of(data);
        const size_t at = size_t(std::find(all.begin(), all.end(), view) - all.begin());
        view = all[at + 1 < all.size() ? at + 1 : 0];
    }
    if (open) {
        const float t = g_reduced.load() ? 1.0f : ease_out(float(now - opened) / 0.18f);
        ov::OpacityScope fade(p, slot_opacity(at_panel) * t);
        draw_view(p, data, at_panel, view, name);
        g_seen.mark();
        return;
    }
    // 0.2.0: the strip and the reminder only while the game shows its race HUD
    if (g_hud_hidden.load())
        return;
    if (g_compact_on.load()) {
        draw_strip(p, data, at_strip);
        g_seen.mark();
    }
    if (hint) {
        const float t = float(now - hint_from);
        if (t > kHintSeconds)
            hint = false;
        else
            draw_hint(p, data, t, at_hint, name);
    }
}

} // namespace driver_form::guide
