// SPDX-License-Identifier: GPL-3.0-or-later
// Settings: languages and their saved form (app_settings.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "app_settings.hpp"
#include "toast_place.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

using namespace vplayer;

TEST("language_matches") {
    CHECK(language_matches("eng", "en"));
    CHECK(language_matches("en", "en"));
    CHECK(language_matches("EN", "en"));
    CHECK(language_matches("ger", "de"));
    CHECK(language_matches("deu", "de"));
    CHECK(language_matches("fre", "fr"));
    CHECK(language_matches("fra", "fr"));
    CHECK(language_matches("pt-BR", "pt"));
    CHECK(language_matches("nep", "ne"));
    CHECK(!language_matches("fre", "en"));
    CHECK(!language_matches("", "en"));
    CHECK(!language_matches("und", "en"));
    CHECK(!language_matches("eng", ""));
}

TEST("languages_listed_have_codes") {
    for (const auto &l : languages()) {
        CHECK(std::string(l.code).size() == 2);
        CHECK(language_matches(l.code, l.code));
    }
}

TEST("settings_json_languages") {
    AppSettings s;
    s.audio_language = "fr";
    s.subtitle_language = "any";
    const AppSettings back = settings_from_json(settings_json(s));
    CHECK_EQ(back.audio_language, std::string("fr"));
    CHECK_EQ(back.subtitle_language, std::string("any"));
    const AppSettings old = settings_from_json("{\"resume\":false}");  // saved before languages existed
    CHECK(old.audio_language.empty());
    CHECK(old.subtitle_language.empty());
    CHECK(!old.resume);
}

TEST("settings_json_views") {
    AppSettings s;
    s.views["browse"] = ViewPrefs{true, 1};
    s.views["playlists"] = ViewPrefs{true, 0};
    const AppSettings back = settings_from_json(settings_json(s));
    CHECK_EQ(back.views.size(), size_t{2});
    CHECK(back.views.at("browse") == (ViewPrefs{true, 1}));
    CHECK(back.views.at("playlists") == (ViewPrefs{true, 0}));
    const AppSettings old = settings_from_json("{\"resume\":true}");  // saved before views existed
    CHECK(old.views.empty());
    const AppSettings bad = settings_from_json("{\"views\":{\"music\":{\"list\":true,\"sort\":7},\"x\":3}}");
    CHECK_EQ(bad.views.size(), size_t{1});
    CHECK_EQ(bad.views.at("music").sort, 2);  // clamped
    CHECK(bad.views.at("music").list);
}

TEST("settings_json_slideshow") {
    CHECK_EQ(AppSettings{}.slideshow_s, 5);
    CHECK_EQ(settings_from_json("{}").slideshow_s, 5);
    AppSettings s;
    s.slideshow_s = 20;
    CHECK_EQ(settings_from_json(settings_json(s)).slideshow_s, 20);
    // Not one of 2, 5, 10, 20, 30, 60: the nearest (the shorter one on a tie).
    CHECK_EQ(settings_from_json(R"({"slideshow_s": 7})").slideshow_s, 5);
    CHECK_EQ(settings_from_json(R"({"slideshow_s": 45})").slideshow_s, 30);
    CHECK_EQ(settings_from_json(R"({"slideshow_s": 1000})").slideshow_s, 60);
    CHECK_EQ(settings_from_json(R"({"slideshow_s": -3})").slideshow_s, 2);
}

TEST("settings_json_bar") {
    AppSettings s;
    CHECK_EQ(s.bar_opacity, 100);
    CHECK_EQ(s.bar_margin, 0);
    CHECK_EQ(s.bar_hide_s, 4);
    CHECK(!s.skip_buttons);
    s.bar_opacity = 60;
    s.bar_margin = 104;
    s.bar_hide_s = 7;
    s.skip_buttons = true;
    const AppSettings back = settings_from_json(settings_json(s));
    CHECK_EQ(back.bar_opacity, 60);
    CHECK_EQ(back.bar_margin, 104);
    CHECK_EQ(back.bar_hide_s, 7);
    CHECK(back.skip_buttons);
    const AppSettings old = settings_from_json("{}");
    CHECK_EQ(old.bar_opacity, 100);
    CHECK_EQ(old.bar_margin, 0);
    CHECK_EQ(old.bar_hide_s, 4);
    CHECK(!old.skip_buttons);  // hidden by default, for stored settings too
    const AppSettings out = settings_from_json("{\"bar_opacity\":5,\"bar_margin\":999,\"bar_hide_s\":0}");
    CHECK_EQ(out.bar_opacity, 40);
    CHECK_EQ(out.bar_margin, 160);
    CHECK_EQ(out.bar_hide_s, 1);
    CHECK_EQ(settings_from_json("{\"bar_hide_s\":99}").bar_hide_s, 10);
    // The bar's size: 100 % by default (as before), 50..100 by 10 kept, others clamped and rounded.
    CHECK_EQ(s.bar_scale, 100);
    s.bar_scale = 60;
    CHECK_EQ(settings_from_json(settings_json(s)).bar_scale, 60);
    CHECK_EQ(old.bar_scale, 100);
    CHECK_EQ(settings_from_json("{\"bar_scale\":140}").bar_scale, 100);
    CHECK_EQ(settings_from_json("{\"bar_scale\":10}").bar_scale, 50);
    CHECK_EQ(settings_from_json("{\"bar_scale\":74}").bar_scale, 70);
    CHECK_EQ(settings_from_json("{\"bar_scale\":76}").bar_scale, 80);
    // The play button: white by default (as before), none or the theme's accent kept, others clamped.
    CHECK_EQ(s.play_colour, 1);
    s.play_colour = 2;
    CHECK_EQ(settings_from_json(settings_json(s)).play_colour, 2);
    CHECK_EQ(old.play_colour, 1);
    CHECK_EQ(settings_from_json("{\"play_colour\":0}").play_colour, 0);
    CHECK_EQ(settings_from_json("{\"play_colour\":7}").play_colour, 2);
    CHECK_EQ(settings_from_json("{\"play_colour\":-1}").play_colour, 0);
    // The panel's tabs: text by default (as before), icons or both kept, others clamped.
    CHECK_EQ(s.panel_tabs, 0);
    s.panel_tabs = 2;
    CHECK_EQ(settings_from_json(settings_json(s)).panel_tabs, 2);
    CHECK_EQ(old.panel_tabs, 0);
    CHECK_EQ(settings_from_json("{\"panel_tabs\":1}").panel_tabs, 1);
    CHECK_EQ(settings_from_json("{\"panel_tabs\":7}").panel_tabs, 2);
    CHECK_EQ(settings_from_json("{\"panel_tabs\":-1}").panel_tabs, 0);
    // Closing the player on a second Back: on by default, off kept.
    CHECK(s.double_back);
    s.double_back = false;
    CHECK(!settings_from_json(settings_json(s)).double_back);
    CHECK(old.double_back);
    CHECK(!settings_from_json("{\"double_back\":false}").double_back);
    // Picture in picture: bottom right and M by default, others kept, out of range clamped.
    CHECK_EQ(s.pip_corner, 3);
    CHECK_EQ(s.pip_size, 2);
    s.pip_corner = 0;
    s.pip_size = 4;
    CHECK_EQ(settings_from_json(settings_json(s)).pip_corner, 0);
    CHECK_EQ(settings_from_json(settings_json(s)).pip_size, 4);
    CHECK_EQ(old.pip_corner, 3);
    CHECK_EQ(old.pip_size, 2);
    CHECK_EQ(settings_from_json("{\"pip_corner\":9,\"pip_size\":-2}").pip_corner, 3);
    CHECK_EQ(settings_from_json("{\"pip_corner\":9,\"pip_size\":-2}").pip_size, 0);
}

TEST("settings_json_focus_colour") {
    AppSettings s;
    CHECK(s.focus_colour.empty());  // white, as before
    s.focus_colour = "yellow";
    CHECK_EQ(settings_from_json(settings_json(s)).focus_colour, std::string("yellow"));
    CHECK(settings_from_json("{}").focus_colour.empty());
    CHECK_EQ(s.focus_transparency, 0);  // solid, as before
    s.focus_transparency = 30;
    CHECK_EQ(settings_from_json(settings_json(s)).focus_transparency, 30);
    CHECK_EQ(settings_from_json("{\"focus_transparency\":99}").focus_transparency, 90);
    CHECK_EQ(settings_from_json("{\"focus_transparency\":-5}").focus_transparency, 0);
    CHECK_EQ(settings_from_json("{\"focus_transparency\":44}").focus_transparency, 40);
}

// How subtitles look: the defaults (white, a normal black outline, no box, bottom), a round trip,
// clamping, and the settings before it (a yellow colour, a dark box).
TEST("settings_json_subtitles") {
    const SubtitleLook d;
    CHECK_EQ(d.colour, 0xFFFFFFu);
    CHECK_EQ(d.outline, 2);
    CHECK(!d.box());
    CHECK_EQ(d.position, static_cast<int>(SubtitleLook::Bottom));
    CHECK(settings_from_json("{}").subtitles == d);

    AppSettings s;
    s.subtitles.size = 3;
    s.subtitles.colour = 0x00FFFF;
    s.subtitles.transparency = 30;
    s.subtitles.outline = 4;
    s.subtitles.outline_colour = 0x800000;
    s.subtitles.outline_transparency = 20;
    s.subtitles.box_colour = 0x000080;
    s.subtitles.box_transparency = 40;
    s.subtitles.position = SubtitleLook::Right;
    s.subtitles.margin = 150;
    CHECK(settings_from_json(settings_json(s)).subtitles == s.subtitles);

    const SubtitleLook out = settings_from_json(
        "{\"subtitles\":{\"size\":9,\"colour\":-5,\"transparency\":95,\"outline\":7,\"box_transparency\":120,"
        "\"position\":4,\"margin\":999}}").subtitles;
    CHECK_EQ(out.size, 3);
    CHECK_EQ(out.colour, 0u);
    CHECK_EQ(out.transparency, 90);
    CHECK_EQ(out.outline, 4);
    CHECK_EQ(out.box_transparency, 100);
    CHECK_EQ(out.position, 3);
    CHECK_EQ(out.margin, 300);

    const SubtitleLook before = settings_from_json("{\"subtitle_size\":2,\"subtitle_colour\":1,\"subtitle_box\":true}").subtitles;
    CHECK_EQ(before.size, 2);
    CHECK_EQ(before.colour, 0xFFFF00u);
    CHECK(before.box());
    CHECK_EQ(before.box_transparency, 35);
    CHECK_EQ(before.outline, 0);
    // The old keys are not written any more.
    CHECK(settings_json(s).find("subtitle_box") == std::string::npos);
}

// The clock: the defaults (off, top right, 5 px in, M, HH:MM, white with a normal black outline),
// the settings before it, a round trip and clamping.
TEST("settings_json_clock") {
    const ClockLook d;
    CHECK(!d.show);
    CHECK_EQ(d.corner, static_cast<int>(ClockLook::TopRight));
    CHECK_EQ(d.margin_x, 5);
    CHECK_EQ(d.margin_y, 5);
    CHECK_EQ(d.size, 2);
    CHECK(d.leading_zero);
    CHECK(!d.ampm);
    CHECK_EQ(d.colour, 0xFFFFFFu);
    CHECK_EQ(d.outline, 2);
    CHECK(settings_from_json("{}").clock == d);

    AppSettings s;
    s.clock.show = true;
    s.clock.corner = ClockLook::BottomLeft;
    s.clock.margin_x = 40;
    s.clock.margin_y = 100;
    s.clock.size = 4;
    s.clock.leading_zero = false;
    s.clock.ampm = true;
    s.clock.colour = 0xFFFF00;
    s.clock.transparency = 30;
    s.clock.outline = 0;
    s.clock.outline_colour = 0x000080;
    s.clock.outline_transparency = 50;
    CHECK(settings_from_json(settings_json(s)).clock == s.clock);

    const ClockLook out = settings_from_json(
        "{\"clock\":{\"show\":1,\"corner\":-1,\"margin_x\":500,\"margin_y\":-3,\"size\":9,\"ampm\":1,"
        "\"colour\":-5,\"transparency\":95,\"outline\":7}}").clock;
    CHECK(!out.show);  // not a boolean: the default
    CHECK_EQ(out.corner, 0);
    CHECK_EQ(out.margin_x, 100);
    CHECK_EQ(out.margin_y, 0);
    CHECK_EQ(out.size, 4);
    CHECK(!out.ampm);
    CHECK_EQ(out.colour, 0u);
    CHECK_EQ(out.transparency, 90);
    CHECK_EQ(out.outline, 4);
}

// The clock in the app's own screens: off by default, a round trip and clamping.
TEST("settings_json_ui_clock") {
    const UiClock d;
    CHECK_EQ(d.mode, static_cast<int>(UiClock::Off));
    CHECK(d.right);
    CHECK(!d.bottom);
    CHECK_EQ(d.margin_x, 4);
    CHECK_EQ(d.margin_y, 4);
    CHECK_EQ(d.size, 1);
    CHECK_EQ(d.transparency, 0);
    CHECK(d.leading_zero);
    CHECK(!d.ampm);
    CHECK(settings_from_json("{}").ui_clock == d);

    AppSettings s;
    s.ui_clock.mode = UiClock::Accent;
    s.ui_clock.right = false;
    s.ui_clock.margin_x = 16;
    s.ui_clock.margin_y = 20;
    s.ui_clock.bottom = true;
    s.ui_clock.size = 2;
    s.ui_clock.transparency = 40;
    s.ui_clock.leading_zero = false;
    s.ui_clock.ampm = true;
    CHECK(settings_from_json(settings_json(s)).ui_clock == s.ui_clock);
    CHECK(settings_from_json(settings_json(s)).clock == s.clock);  // the player's clock untouched

    const UiClock out = settings_from_json(
        "{\"ui_clock\":{\"mode\":7,\"right\":0,\"margin_x\":-4,\"margin_y\":99,\"size\":-1,"
        "\"bottom\":1,\"transparency\":95}}").ui_clock;
    CHECK_EQ(out.mode, 2);
    CHECK(out.right);  // not a boolean: the default
    CHECK_EQ(out.margin_x, 4);  // never under 4 px
    CHECK_EQ(out.margin_y, 40);
    CHECK_EQ(out.size, 0);
    CHECK(!out.bottom);  // not a boolean: the default
    CHECK_EQ(out.transparency, 90);
    CHECK(settings_from_json("{\"ui_clock\":{\"margin_y\":0}}").ui_clock.margin_y == 4);
    // Its format is its own: the player clock's does not change it.
    AppSettings p;
    p.clock.ampm = true;
    p.clock.leading_zero = false;
    const UiClock pc = settings_from_json(settings_json(p)).ui_clock;
    CHECK(pc.leading_zero);
    CHECK(!pc.ampm);
}

TEST("subtitle_colours") {
    CHECK_EQ(subtitle_colours().size(), size_t{17});
    CHECK_EQ(subtitle_colours()[0].rgb, 0xFFFFFFu);  // white first
    bool orange = false;  // the accent (col::accent, the seek bar's)
    for (const auto &c : subtitle_colours()) orange |= std::string(c.name) == "Orange" && c.rgb == 0xFF8A00u;
    CHECK(orange);
    CHECK_EQ(outline_fraction(0), 0.0f);
    CHECK(outline_fraction(4) > outline_fraction(2));
}

TEST("settings_json_root_usb_share") {
    CHECK(!AppSettings{}.root_usb_share);                         // off by default
    CHECK(!settings_from_json("{\"resume\":true}").root_usb_share);  // saved before it existed
    AppSettings s;
    s.root_usb_share = true;
    CHECK(settings_from_json(settings_json(s)).root_usb_share);
    CHECK(!settings_from_json("{\"root_usb_share\":\"yes\"}").root_usb_share);  // not a boolean
}

TEST("settings_json_survival_mode") {
    CHECK(!AppSettings{}.survival_mode);                            // off by default
    CHECK(!settings_from_json("{\"resume\":true}").survival_mode);  // saved before it existed
    AppSettings s;
    s.survival_mode = true;
    CHECK(settings_from_json(settings_json(s)).survival_mode);
}

TEST("settings_json_replace_tv_player") {
    CHECK(!AppSettings{}.replace_tv_player);                            // off by default
    CHECK(!settings_from_json("{\"resume\":true}").replace_tv_player);  // saved before it existed
    AppSettings s;
    s.replace_tv_player = true;
    CHECK(settings_from_json(settings_json(s)).replace_tv_player);
    CHECK(!settings_from_json("{\"replace_tv_player\":1}").replace_tv_player);  // not a boolean
}

TEST("settings_json_ui_language") {
    CHECK(AppSettings{}.ui_language.empty());                        // the TV's by default
    CHECK(settings_from_json("{\"resume\":true}").ui_language.empty());  // saved before it existed
    AppSettings s;
    s.ui_language = "uk";
    CHECK_EQ(settings_from_json(settings_json(s)).ui_language, std::string("uk"));
    CHECK(settings_from_json("{\"ui_language\":3}").ui_language.empty());  // not a string
}

TEST("settings_json_theme") {
    CHECK(AppSettings{}.theme.empty());                        // the default theme
    CHECK(settings_from_json("{\"resume\":true}").theme.empty());  // saved before it existed
    AppSettings s;
    s.theme = "midnight";
    CHECK_EQ(settings_from_json(settings_json(s)).theme, std::string("midnight"));
    CHECK(settings_from_json("{\"theme\":7}").theme.empty());  // not a string
}

// The look (Settings → Appearance): the background, the text's colour and the font.
TEST("settings_json_look") {
    const AppSettings d;
    CHECK(d.solid_background);  // the default: as before the setting
    CHECK(d.text_colour.empty());
    CHECK(d.ui_font.empty());
    const AppSettings old = settings_from_json("{\"resume\":true}");  // saved before they existed
    CHECK(old.solid_background);
    CHECK(old.text_colour.empty());
    CHECK(old.ui_font.empty());
    AppSettings s;
    s.solid_background = false;
    s.text_colour = "cream";
    s.ui_font = "fonts/Ubuntu-M.ttf|fonts/Ubuntu-B.ttf";
    const AppSettings r = settings_from_json(settings_json(s));
    CHECK(!r.solid_background);
    CHECK_EQ(r.text_colour, std::string("cream"));
    CHECK_EQ(r.ui_font, s.ui_font);
    const AppSettings bad = settings_from_json("{\"solid_background\":0,\"text_colour\":1,\"ui_font\":[]}");
    CHECK(bad.solid_background);  // not a boolean, not strings: the defaults
    CHECK(bad.text_colour.empty());
    CHECK(bad.ui_font.empty());
}

// Settings → Subtitles → Subtitle font: empty (Pylon Default) unless chosen; "ui" or a family's files.
TEST("settings_json_subtitle_font") {
    CHECK(AppSettings{}.subtitle_font.empty());
    CHECK(settings_from_json("{\"resume\":true}").subtitle_font.empty());  // saved before it existed
    AppSettings s;
    s.subtitle_font = "ui";
    CHECK_EQ(settings_from_json(settings_json(s)).subtitle_font, std::string("ui"));
    s.subtitle_font = "fonts/Ubuntu-M.ttf|fonts/Ubuntu-B.ttf";
    CHECK_EQ(settings_from_json(settings_json(s)).subtitle_font, s.subtitle_font);
    CHECK(settings_from_json("{\"subtitle_font\":5}").subtitle_font.empty());
}

TEST("settings_json_toast_place") {
    CHECK_EQ(AppSettings{}.toast_place, int{kToastDefault});
    CHECK_EQ(settings_from_json("{\"resume\":true}").toast_place, int{kToastDefault});  // saved before it existed
    AppSettings s;
    s.toast_place = kToastTopRight;
    CHECK_EQ(settings_from_json(settings_json(s)).toast_place, int{kToastTopRight});
    CHECK_EQ(settings_from_json("{\"toast_place\":7}").toast_place, int{kToastDefault});  // none such
    CHECK_EQ(settings_from_json("{\"toast_place\":-1}").toast_place, int{kToastDefault});
    CHECK_EQ(settings_from_json("{\"toast_place\":\"top\"}").toast_place, int{kToastDefault});
}

TEST("toast_place_layout") {
    // Height: the default as given, the others 24 px from the bottom or top edge.
    CHECK_EQ(toast_bottom_for(kToastDefault, 440, 1080), 440.0f);
    for (int p : {kToastBottomCentre, kToastBottomLeft, kToastBottomRight})
        CHECK_EQ(toast_bottom_for(p, 440, 1080), kToastPill + kToastEdge);
    for (int p : {kToastTopCentre, kToastTopLeft, kToastTopRight}) CHECK_EQ(toast_bottom_for(p, 440, 1080), 1080 - kToastEdge);
    CHECK_EQ(toast_bottom_for(99, 440, 1080), 440.0f);
    // Side: the whole width, or a pixel at the left or right edge.
    auto span = [](int p, float panel = 0) {
        const ToastSpan s = toast_span_for(p, 1920, panel);
        return std::to_string(static_cast<int>(s.left)) + "-" + std::to_string(static_cast<int>(s.right));
    };
    CHECK_EQ(span(kToastDefault), std::string("0-0"));
    CHECK_EQ(span(kToastBottomCentre), std::string("0-0"));
    CHECK_EQ(span(kToastTopCentre), std::string("0-0"));
    CHECK_EQ(span(kToastBottomLeft), std::string("0-1"));
    CHECK_EQ(span(kToastTopLeft), std::string("0-1"));
    CHECK_EQ(span(kToastBottomRight), std::string("1919-1920"));
    CHECK_EQ(span(kToastTopRight), std::string("1919-1920"));
    // A side panel from x 1200: the centred and right-hand ones left of it, the left-hand ones stay.
    CHECK_EQ(span(kToastDefault, 1200), std::string("0-1200"));
    CHECK_EQ(span(kToastTopCentre, 1200), std::string("0-1200"));
    CHECK_EQ(span(kToastBottomRight, 1200), std::string("0-1200"));
    CHECK_EQ(span(kToastTopLeft, 1200), std::string("0-1"));
    CHECK_EQ(std::string(toast_place_id(kToastBottomCentre)), std::string("bottom-centre"));
    CHECK_EQ(std::string(toast_place_id(42)), std::string("default"));
}

TEST("toast_place_cache") {
    std::string tmpl = (std::filesystem::temp_directory_path() / "vplayer-toast-XXXXXX").string();
    REQUIRE(::mkdtemp(tmpl.data()) != nullptr);
    const std::string dir = tmpl;
    CHECK_EQ(read_toast_place_cache(dir), int{kToastDefault});  // none yet
    CHECK(write_toast_place_cache(dir, kToastBottomLeft));
    CHECK_EQ(read_toast_place_cache(dir), int{kToastBottomLeft});
    CHECK(write_toast_place_cache(dir, kToastTopCentre));  // replaced
    CHECK_EQ(read_toast_place_cache(dir), int{kToastTopCentre});
    std::ofstream(dir + "/toast-place", std::ios::trunc) << "top\n";  // not a number
    CHECK_EQ(read_toast_place_cache(dir), int{kToastDefault});
    std::ofstream(dir + "/toast-place", std::ios::trunc) << "12\n";  // none such
    CHECK_EQ(read_toast_place_cache(dir), int{kToastDefault});
    CHECK_EQ(read_toast_place_cache(""), int{kToastDefault});
    CHECK(!write_toast_place_cache("", kToastTopLeft));
    // Where the player's bar reaches: copied as a whole number, nothing or nonsense read as 0.
    CHECK_EQ(read_bar_top_cache(dir), 0.0f);
    CHECK(write_bar_top_cache(dir, 374.4f));
    CHECK_EQ(read_bar_top_cache(dir), 374.0f);
    std::ofstream(dir + "/bar-top", std::ios::trunc) << "-5\n";
    CHECK_EQ(read_bar_top_cache(dir), 0.0f);
    std::filesystem::remove_all(dir);
}

TEST("toast_default_above_the_bar") {
    CHECK_EQ(toast_default_bottom(0, 440), 440.0f);    // no copy: as before
    CHECK_EQ(toast_default_bottom(312, 440), 440.0f);  // the band at size M: already clear of it
    CHECK_EQ(toast_default_bottom(436, 440), 436.0f + kToastEdge + kToastPill);  // higher: the pill 24 above
}
