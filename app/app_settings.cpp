// SPDX-License-Identifier: GPL-3.0-or-later
#include "app_settings.hpp"

#include "toast_place.hpp"
#include "tr.hpp"
#include "ui/palette.hpp"

#include <cctype>

#include "wnk/log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>

namespace vplayer {

namespace {
constexpr const char *kKey = "settings";
}

const std::vector<Language> &languages() {
    static const std::vector<Language> list = {
        {N_("English"), "en"}, {N_("French"), "fr"}, {N_("German"), "de"}, {N_("Spanish"), "es"},
        {N_("Italian"), "it"}, {N_("Portuguese"), "pt"}, {N_("Dutch"), "nl"}, {N_("Swedish"), "sv"},
        {N_("Danish"), "da"}, {N_("Norwegian"), "no"}, {N_("Finnish"), "fi"}, {N_("Polish"), "pl"},
        {N_("Russian"), "ru"}, {N_("Turkish"), "tr"}, {N_("Arabic"), "ar"}, {N_("Hindi"), "hi"},
        {N_("Nepali"), "ne"}, {N_("Japanese"), "ja"}, {N_("Korean"), "ko"}, {N_("Chinese"), "zh"},
    };
    return list;
}

bool language_matches(const std::string &track, const std::string &code) {
    if (track.empty() || code.empty()) return false;
    std::string t;
    for (const char c : track) {
        if (c == '-' || c == '_') break;  // "pt-BR": the language part
        t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (t == code) return true;
    // ISO 639-2 (bibliographic and terminology) to 639-1, for the languages offered.
    static const char *const three[][3] = {
        {"eng", "", "en"}, {"fre", "fra", "fr"}, {"ger", "deu", "de"}, {"spa", "", "es"}, {"ita", "", "it"},
        {"por", "", "pt"}, {"dut", "nld", "nl"}, {"swe", "", "sv"},    {"dan", "", "da"},  {"nor", "nob", "no"},
        {"fin", "", "fi"}, {"pol", "", "pl"},    {"rus", "", "ru"},    {"tur", "", "tr"},  {"ara", "", "ar"},
        {"hin", "", "hi"}, {"nep", "", "ne"},    {"jpn", "", "ja"},    {"kor", "", "ko"},  {"chi", "zho", "zh"},
    };
    for (const auto &row : three)
        if (code == row[2] && (t == row[0] || (row[1][0] != 0 && t == row[1]))) return true;
    return false;
}

namespace {

nlohmann::json subtitles_json(const SubtitleLook &l) {
    return {{"size", l.size},
            {"colour", l.colour},
            {"transparency", l.transparency},
            {"outline", l.outline},
            {"outline_colour", l.outline_colour},
            {"outline_transparency", l.outline_transparency},
            {"box_colour", l.box_colour},
            {"box_transparency", l.box_transparency},
            {"position", l.position},
            {"margin", l.margin}};
}

void read_int(const nlohmann::json &j, const char *key, int lo, int hi, int *out) {
    if (auto it = j.find(key); it != j.end() && it->is_number_integer()) *out = std::clamp(it->get<int>(), lo, hi);
}

void read_colour(const nlohmann::json &j, const char *key, uint32_t *out) {
    if (auto it = j.find(key); it != j.end() && it->is_number_integer())
        *out = static_cast<uint32_t>(std::clamp<int64_t>(it->get<int64_t>(), 0, 0xFFFFFF));
}

// The "subtitles" object; without it, the settings before it (subtitle_size, a white or yellow
// subtitle_colour, subtitle_box: a dark box, no outline).
SubtitleLook subtitles_from_json(const nlohmann::json &j) {
    SubtitleLook l;
    if (auto it = j.find("subtitles"); it != j.end() && it->is_object()) {
        const auto &o = *it;
        read_int(o, "size", 0, 3, &l.size);
        read_colour(o, "colour", &l.colour);
        read_int(o, "transparency", 0, 90, &l.transparency);
        read_int(o, "outline", 0, 4, &l.outline);
        read_colour(o, "outline_colour", &l.outline_colour);
        read_int(o, "outline_transparency", 0, 90, &l.outline_transparency);
        read_colour(o, "box_colour", &l.box_colour);
        read_int(o, "box_transparency", 0, 100, &l.box_transparency);
        read_int(o, "position", 0, 3, &l.position);
        read_int(o, "margin", 0, 300, &l.margin);
        return l;
    }
    read_int(j, "subtitle_size", 0, 3, &l.size);
    if (auto it = j.find("subtitle_colour"); it != j.end() && it->is_number_integer() && it->get<int>() == 1)
        l.colour = 0xFFFF00;
    if (auto it = j.find("subtitle_box"); it != j.end() && it->is_boolean() && it->get<bool>()) {
        l.box_transparency = 35;  // the box it had: black at 65 %
        l.outline = 0;
    }
    return l;
}

nlohmann::json clock_json(const ClockLook &c) {
    return {{"show", c.show},
            {"corner", c.corner},
            {"margin_x", c.margin_x},
            {"margin_y", c.margin_y},
            {"size", c.size},
            {"leading_zero", c.leading_zero},
            {"ampm", c.ampm},
            {"colour", c.colour},
            {"transparency", c.transparency},
            {"outline", c.outline},
            {"outline_colour", c.outline_colour},
            {"outline_transparency", c.outline_transparency}};
}

void read_bool(const nlohmann::json &j, const char *key, bool *out) {
    if (auto it = j.find(key); it != j.end() && it->is_boolean()) *out = it->get<bool>();
}

// The "clock" object; without it (settings from before the clock), the defaults.
ClockLook clock_from_json(const nlohmann::json &j) {
    ClockLook c;
    auto it = j.find("clock");
    if (it == j.end() || !it->is_object()) return c;
    const auto &o = *it;
    read_bool(o, "show", &c.show);
    read_int(o, "corner", 0, 3, &c.corner);
    read_int(o, "margin_x", 0, 100, &c.margin_x);
    read_int(o, "margin_y", 0, 100, &c.margin_y);
    read_int(o, "size", 0, 4, &c.size);
    read_bool(o, "leading_zero", &c.leading_zero);
    read_bool(o, "ampm", &c.ampm);
    read_colour(o, "colour", &c.colour);
    read_int(o, "transparency", 0, 90, &c.transparency);
    read_int(o, "outline", 0, 4, &c.outline);
    read_colour(o, "outline_colour", &c.outline_colour);
    read_int(o, "outline_transparency", 0, 90, &c.outline_transparency);
    return c;
}

nlohmann::json ui_clock_json(const UiClock &c) {
    return {{"mode", c.mode}, {"right", c.right}, {"bottom", c.bottom}, {"margin_x", c.margin_x}, {"margin_y", c.margin_y}, {"size", c.size},
            {"transparency", c.transparency}, {"leading_zero", c.leading_zero}, {"ampm", c.ampm}};
}

// The "ui_clock" object; without it, the defaults (off).
UiClock ui_clock_from_json(const nlohmann::json &j) {
    UiClock c;
    auto it = j.find("ui_clock");
    if (it == j.end() || !it->is_object()) return c;
    const auto &o = *it;
    read_int(o, "mode", 0, 2, &c.mode);
    read_bool(o, "right", &c.right);
    read_bool(o, "bottom", &c.bottom);
    read_int(o, "margin_x", kUiClockMinMargin, 200, &c.margin_x);
    read_int(o, "margin_y", kUiClockMinMargin, 40, &c.margin_y);
    read_int(o, "size", 0, 2, &c.size);
    read_int(o, "transparency", 0, 90, &c.transparency);
    read_bool(o, "leading_zero", &c.leading_zero);
    read_bool(o, "ampm", &c.ampm);
    return c;
}

}  // namespace

const std::vector<int> &slideshow_intervals() {
    static const std::vector<int> list = {2, 5, 10, 20, 30, 60};
    return list;
}

std::string settings_json(const AppSettings &s) {
    nlohmann::json views = nlohmann::json::object();
    for (const auto &[key, v] : s.views) views[key] = {{"list", v.list}, {"sort", v.sort}};
    return nlohmann::json{{"software_only", s.software_only}, {"resume", s.resume},
                          {"subtitles", subtitles_json(s.subtitles)}, {"audio_pcm", s.audio_pcm},
                          {"disc_menus", s.disc_menus},
                          {"audio_language", s.audio_language}, {"subtitle_language", s.subtitle_language},
                          {"subtitle_encoding", s.subtitle_encoding},
                          {"views", views}, {"bar_opacity", s.bar_opacity}, {"bar_margin", s.bar_margin},
                          {"bar_hide_s", s.bar_hide_s}, {"skip_buttons", s.skip_buttons}, {"bar_scale", s.bar_scale}, {"play_colour", s.play_colour}, {"panel_tabs", s.panel_tabs}, {"double_back", s.double_back}, {"pip_corner", s.pip_corner}, {"pip_size", s.pip_size}, {"slideshow_s", s.slideshow_s},
                          {"clock", clock_json(s.clock)}, {"ui_clock", ui_clock_json(s.ui_clock)},
                          {"root_usb_share", s.root_usb_share}, {"replace_tv_player", s.replace_tv_player}, {"survival_mode", s.survival_mode},
                          {"ui_language", s.ui_language}, {"theme", s.theme}, {"toast_place", s.toast_place}, {"focus_colour", s.focus_colour}, {"focus_transparency", s.focus_transparency},
                          {"solid_background", s.solid_background}, {"text_colour", s.text_colour}, {"ui_font", s.ui_font},
                          {"subtitle_font", s.subtitle_font}}
        .dump();
}

AppSettings settings_from_json(const std::string &text) {
    AppSettings s;
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return s;
    if (auto it = j.find("software_only"); it != j.end() && it->is_boolean()) s.software_only = it->get<bool>();
    if (auto it = j.find("resume"); it != j.end() && it->is_boolean()) s.resume = it->get<bool>();
    s.subtitles = subtitles_from_json(j);
    if (auto it = j.find("audio_pcm"); it != j.end() && it->is_boolean()) s.audio_pcm = it->get<bool>();
    if (auto it = j.find("disc_menus"); it != j.end() && it->is_boolean()) s.disc_menus = it->get<bool>();
    if (auto it = j.find("audio_language"); it != j.end() && it->is_string()) s.audio_language = it->get<std::string>();
    if (auto it = j.find("subtitle_language"); it != j.end() && it->is_string())
        s.subtitle_language = it->get<std::string>();
    if (auto it = j.find("subtitle_encoding"); it != j.end() && it->is_string())
        s.subtitle_encoding = it->get<std::string>();
    if (auto it = j.find("views"); it != j.end() && it->is_object()) {
        for (const auto &[key, v] : it->items()) {
            if (!v.is_object()) continue;
            ViewPrefs p;
            if (auto l = v.find("list"); l != v.end() && l->is_boolean()) p.list = l->get<bool>();
            if (auto o = v.find("sort"); o != v.end() && o->is_number_integer()) p.sort = std::clamp(o->get<int>(), 0, 2);
            s.views[key] = p;
        }
    }
    if (auto it = j.find("bar_opacity"); it != j.end() && it->is_number_integer())
        s.bar_opacity = std::clamp(it->get<int>(), 40, 100);
    if (auto it = j.find("bar_margin"); it != j.end() && it->is_number_integer())
        s.bar_margin = std::clamp(it->get<int>(), 0, 160);
    if (auto it = j.find("bar_hide_s"); it != j.end() && it->is_number_integer())
        s.bar_hide_s = std::clamp(it->get<int>(), 1, 10);
    if (auto it = j.find("skip_buttons"); it != j.end() && it->is_boolean()) s.skip_buttons = it->get<bool>();
    if (auto it = j.find("bar_scale"); it != j.end() && it->is_number_integer())
        s.bar_scale = (std::clamp(it->get<int>(), 50, 100) + 5) / 10 * 10;
    read_int(j, "play_colour", 0, 2, &s.play_colour);
    read_int(j, "panel_tabs", 0, 2, &s.panel_tabs);
    read_bool(j, "double_back", &s.double_back);
    read_int(j, "pip_corner", 0, 3, &s.pip_corner);
    read_int(j, "pip_size", 0, 4, &s.pip_size);
    if (auto it = j.find("slideshow_s"); it != j.end() && it->is_number_integer())
        s.slideshow_s = slideshow_intervals()[static_cast<size_t>(nearest_index(slideshow_intervals(), it->get<int>()))];
    s.clock = clock_from_json(j);
    s.ui_clock = ui_clock_from_json(j);
    if (auto it = j.find("root_usb_share"); it != j.end() && it->is_boolean()) s.root_usb_share = it->get<bool>();
    if (auto it = j.find("replace_tv_player"); it != j.end() && it->is_boolean())
        s.replace_tv_player = it->get<bool>();
    read_bool(j, "survival_mode", &s.survival_mode);
    if (auto it = j.find("ui_language"); it != j.end() && it->is_string()) s.ui_language = it->get<std::string>();
    if (auto it = j.find("theme"); it != j.end() && it->is_string()) s.theme = it->get<std::string>();
    if (auto it = j.find("focus_colour"); it != j.end() && it->is_string()) s.focus_colour = it->get<std::string>();
    if (auto it = j.find("focus_transparency"); it != j.end() && it->is_number_integer())
        s.focus_transparency = ui::clamp_focus_transparency(it->get<int>());
    if (auto it = j.find("toast_place"); it != j.end() && it->is_number_integer())
        s.toast_place = clamp_toast_place(it->get<int>());
    read_bool(j, "solid_background", &s.solid_background);
    if (auto it = j.find("text_colour"); it != j.end() && it->is_string()) s.text_colour = it->get<std::string>();
    if (auto it = j.find("ui_font"); it != j.end() && it->is_string()) s.ui_font = it->get<std::string>();
    if (auto it = j.find("subtitle_font"); it != j.end() && it->is_string()) s.subtitle_font = it->get<std::string>();
    return s;
}

std::optional<AppSettings> read_settings_checked(wnk::storage::KeyValueStore *store) {
    if (store == nullptr) return std::nullopt;
    wnk::storage::Entry e;
    const auto st = store->get(kKey, &e);
    if (st == wnk::storage::Status::NotFound) return AppSettings{};
    if (st != wnk::storage::Status::Ok) return std::nullopt;
    return settings_from_json(e.value);
}

AppSettings read_settings(wnk::storage::KeyValueStore *store) { return read_settings_checked(store).value_or(AppSettings{}); }

void save_settings(wnk::storage::KeyValueStore *store, const AppSettings &s, wnk::async::WorkerPool &pool) {
    if (store == nullptr) return;
    pool.submit([store, s](const wnk::async::CancellationToken &) { store_settings(store, s); });
}

bool store_settings(wnk::storage::KeyValueStore *store, const AppSettings &s) {
    if (store != nullptr && store->put(kKey, settings_json(s)).status == wnk::storage::Status::Ok) return true;
    WNK_LOGW("settings", "settings not stored");
    return false;
}

}  // namespace vplayer
