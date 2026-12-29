// SPDX-License-Identifier: GPL-3.0-or-later
// The interface's font (font_catalog.hpp): a font file's names and weight, families and their two files,
// what the kit cannot draw, the paths the kit is given, and the copies read at start.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "font_catalog.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace vplayer;
namespace fs = std::filesystem;

namespace {
const std::string kFonts = VPLAYER_TEST_FONT_DIR;

void put(const std::string &path, const std::string &bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << bytes;
}

// A font's header with these tables (empty ones), for what the kit cannot draw.
std::string sfnt(uint32_t version, std::initializer_list<const char *> tags) {
    auto be32 = [](uint32_t v) {
        return std::string{static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)};
    };
    const uint16_t n = static_cast<uint16_t>(tags.size());
    std::string s = be32(version) + std::string{static_cast<char>(n >> 8), static_cast<char>(n)} + std::string(6, '\0');
    for (const char *t : tags) s += std::string(t, 4) + be32(0) + be32(12 + 16u * n) + be32(0);
    return s;
}

FontFileInfo face(const std::string &family, int weight, bool italic = false, const std::string &path = {}) {
    FontFileInfo f;
    f.family = family;
    f.weight = weight;
    f.italic = italic;
    f.ok = true;
    f.path = path.empty() ? family + "-" + std::to_string(weight) + (italic ? "i" : "") + ".ttf" : path;
    return f;
}
}  // namespace

TEST("inter_read") {
    const FontFileInfo semi = read_font_info(kFonts + "/Inter-SemiBold.ttf");
    REQUIRE(semi.ok);
    CHECK_EQ(semi.family, std::string("Inter"));
    CHECK_EQ(semi.weight, 600);
    CHECK(!semi.italic);
    CHECK_EQ(read_font_info(kFonts + "/Inter-ExtraBold.ttf").weight, 800);
    CHECK_EQ(read_font_info(kFonts + "/Inter-Regular.ttf").weight, 400);
    CHECK_EQ(read_font_info(kFonts + "/Inter-Regular.ttf").family, std::string("Inter"));
    CHECK(!read_font_info("/nonexistent.ttf").ok);
}

TEST("what_the_kit_cannot_draw") {
    CHECK(!parse_font_info("hello").ok);
    CHECK(!parse_font_info("").ok);
    CHECK(!parse_font_info(std::string("wOFF") + std::string(40, '\0')).ok);  // WOFF
    CHECK(!parse_font_info(std::string("wOF2") + std::string(40, '\0')).ok);  // WOFF2
    CHECK(!parse_font_info(sfnt(0x4F54544F, {"CFF2", "cmap", "name"})).ok);   // CFF2 outlines only
    CHECK(!parse_font_info(sfnt(0x00010000, {"glyf", "loca"})).ok);           // no character map
    CHECK(parse_font_info(sfnt(0x00010000, {"cmap", "glyf", "loca"}), "x/Some-Font.ttf").ok);
    CHECK(parse_font_info(sfnt(0x4F54544F, {"CFF ", "cmap"})).ok);           // OpenType CFF: drawn
    const FontFileInfo v = parse_font_info(sfnt(0x00010000, {"cmap", "fvar", "glyf", "loca"}), "x/Var.ttf");
    CHECK(v.ok);
    CHECK(v.variable);
    CHECK_EQ(v.family, std::string("Var"));  // no names: the file's
}

TEST("families_and_their_two_files") {
    // Inter as Pylon has it: SemiBold for the text, ExtraBold for the bold.
    auto fams = group_families({face("Inter", 400), face("Inter", 600), face("Inter", 800), face("Inter", 600, true)}, false);
    REQUIRE(fams.size() == size_t{1});
    CHECK_EQ(fams[0].name, std::string("Inter"));
    CHECK_EQ(fams[0].regular, std::string("Inter-600.ttf"));
    CHECK_EQ(fams[0].bold, std::string("Inter-800.ttf"));
    CHECK(!fams[0].system);
    // A regular and a bold only: the regular for the text, the bold for the bold.
    fams = group_families({face("Golos", 700), face("Golos", 400)}, true);
    REQUIRE(fams.size() == size_t{1});
    CHECK_EQ(fams[0].regular_weight, 400);
    CHECK_EQ(fams[0].bold_weight, 700);
    CHECK(fams[0].system);
    // One file: both.
    fams = group_families({face("Solo", 500)}, false);
    CHECK_EQ(fams[0].regular, fams[0].bold);
    // Medium and Bold as near 600: the lighter; Black and ExtraBold: ExtraBold, the nearer 800.
    fams = group_families({face("F", 500), face("F", 700), face("F", 900), face("F", 800)}, false);
    CHECK_EQ(fams[0].regular_weight, 500);
    CHECK_EQ(fams[0].bold_weight, 800);
    // Italics alone, broken files: no family. Names compared without case, sorted.
    fams = group_families({face("Slanted", 400, true), face("b family", 400), face("A Family", 400), face("B FAMILY", 700)}, false);
    REQUIRE(fams.size() == size_t{2});
    CHECK_EQ(fams[0].name, std::string("A Family"));
    CHECK_EQ(fams[1].bold_weight, 700);
    FontFileInfo broken = face("Broken", 400);
    broken.ok = false;
    CHECK(group_families({broken}, false).empty());
}

TEST("letters_needed") {
    CHECK_EQ(required_letters("en").size(), size_t{62});
    CHECK_EQ(required_letters("").size(), size_t{62});
    CHECK_EQ(required_letters("ru").size(), size_t{62 + 64 + 2});
    CHECK(required_letters("uk-UA").find(U'і') != std::u32string::npos);  // і
    CHECK(required_letters("de").find(U'ß') != std::u32string::npos);     // ß
    CHECK(required_letters("sr").find(U'đ') != std::u32string::npos);     // đ, Latin
}

TEST("scan_the_app_and_the_tv") {
    const std::string root = fs::absolute("test-font-catalog").string();
    fs::remove_all(root);
    fs::create_directories(root + "/app/fonts");
    fs::create_directories(root + "/tv/sub");
    for (const char *f : {"Inter-Regular.ttf", "Inter-SemiBold.ttf", "Inter-ExtraBold.ttf", "Fallback-Latin.ttf"})
        fs::copy_file(kFonts + "/" + f, root + "/app/fonts/" + f);
    put(root + "/app/fonts/junk.ttf", "not a font at all");
    put(root + "/app/fonts/web.woff2", "wOF2....");
    fs::copy_file(kFonts + "/Inter-SemiBold.ttf", root + "/tv/sub/TvSans.ttf");
    const auto fams = scan_font_families(root + "/app", "ru", root + "/tv");
    REQUIRE(fams.size() == size_t{2});
    CHECK(!fams[0].system);  // the app's first
    CHECK(fams[0].pylon_default);
    CHECK_EQ(fams[0].name, std::string(kPylonDefaultName));  // Inter, under Pylon's name
    CHECK_EQ(fams[0].regular, root + "/app/fonts/Inter-SemiBold.ttf");
    CHECK_EQ(fams[0].bold, root + "/app/fonts/Inter-ExtraBold.ttf");
    CHECK(fams[1].system);
    CHECK_EQ(fams[1].regular, root + "/tv/sub/TvSans.ttf");
    CHECK(is_default_font(font_choice_for(fams[0], root + "/app")));  // Inter: the default, stored as nothing
    const FontChoice tv = font_choice_for(fams[1], root + "/app");
    CHECK_EQ(tv.regular, root + "/tv/sub/TvSans.ttf");  // the TV's: absolute
    // A language Inter lacks the letters of (Thai is not asked for: Latin only here) still lists it.
    CHECK_EQ(scan_font_families(root + "/app", "en", "").size(), size_t{1});
    CHECK(scan_font_families(root + "/nothing", "en", "").empty());
    fs::remove_all(root);
}

// What Pylon carries: Pylon Default first, then Roboto Condensed (Regular and Bold), Ubuntu (Medium for
// the text, Bold for the bold) and Ubuntu Condensed (one face), each with the letters of every language
// Pylon speaks.
TEST("the_fonts_pylon_carries") {
    const std::string app = fs::path(kFonts).parent_path().string();  // assets/: fonts/ under it
    for (const char *lang : {"en", "ru", "uk", "de", "fr", "es", "sr"}) {
        const auto fams = scan_font_families(app, lang, "");
        REQUIRE(fams.size() == size_t{4});
        CHECK_EQ(fams[0].name, std::string(kPylonDefaultName));
        CHECK_EQ(fams[0].regular, app + "/" + kDefaultFontRegular);
        CHECK_EQ(fams[0].bold, app + "/" + kDefaultFontBold);
        CHECK_EQ(fams[1].name, std::string("Roboto Condensed"));
        CHECK_EQ(fams[1].regular, app + "/fonts/RobotoCondensed-Regular.ttf");
        CHECK_EQ(fams[1].bold, app + "/fonts/RobotoCondensed-Bold.ttf");
        CHECK_EQ(fams[2].name, std::string("Ubuntu"));
        CHECK_EQ(fams[2].regular, app + "/fonts/Ubuntu-M.ttf");
        CHECK_EQ(fams[2].bold, app + "/fonts/Ubuntu-B.ttf");
        CHECK_EQ(fams[3].name, std::string("Ubuntu Condensed"));
        CHECK_EQ(fams[3].regular, fams[3].bold);
    }
}

TEST("choices") {
    CHECK(parse_font_choice("").empty());
    CHECK(parse_font_choice("|").empty());
    const FontChoice c = parse_font_choice("fonts/Ubuntu-M.ttf|fonts/Ubuntu-B.ttf");
    CHECK_EQ(c.regular, std::string("fonts/Ubuntu-M.ttf"));
    CHECK_EQ(c.bold, std::string("fonts/Ubuntu-B.ttf"));
    CHECK_EQ(font_choice_text(c), std::string("fonts/Ubuntu-M.ttf|fonts/Ubuntu-B.ttf"));
    CHECK_EQ(parse_font_choice("/usr/share/fonts/One.ttf").bold, std::string("/usr/share/fonts/One.ttf"));
    CHECK_EQ(font_choice_text(FontChoice{}), std::string());
    CHECK(is_default_font(FontChoice{}));
    CHECK(is_default_font(FontChoice{kDefaultFontRegular, kDefaultFontBold}));
    CHECK(!is_default_font(c));
    FontFamily f;
    f.regular = "/opt/app/fonts/Ubuntu-M.ttf";
    f.bold = "/opt/app/fonts/Ubuntu-B.ttf";
    CHECK(font_choice_for(f, "/opt/app") == c);
    CHECK_EQ(font_file("/opt/app", "fonts/x.ttf"), std::string("/opt/app/fonts/x.ttf"));
    CHECK_EQ(font_file("/opt/app", "/usr/share/fonts/x.ttf"), std::string("/usr/share/fonts/x.ttf"));
}

// The kit puts app_dir + "/" before the path: an absolute one climbs to the root first.
TEST("kit_paths") {
    CHECK_EQ(kit_font_path("/a/b/c", "fonts/Inter-SemiBold.ttf"), std::string("fonts/Inter-SemiBold.ttf"));
    std::string up;
    for (int i = 0; i < 3 + 8; ++i) up += "../";
    CHECK_EQ(kit_font_path("/a/b/c", "/usr/share/fonts/x.ttf"), up + "usr/share/fonts/x.ttf");
    // And it opens: from a real folder to a real file.
    const std::string app = fs::absolute("test-font-kit-path/x/y").string();
    fs::create_directories(app);
    const std::string target = fs::absolute(kFonts + "/Inter-SemiBold.ttf").string();
    std::FILE *f = std::fopen((app + "/" + kit_font_path(app, target)).c_str(), "rb");
    CHECK(f != nullptr);
    if (f != nullptr) std::fclose(f);
    fs::remove_all("test-font-kit-path");
}

TEST("usable_at_start") {
    const std::string app = fs::path(kFonts).parent_path().string();  // assets/: fonts/ under it
    std::string why;
    CHECK(font_choice_usable(app, FontChoice{}, &why));
    CHECK(font_choice_usable(app, FontChoice{"fonts/Inter-Regular.ttf", "fonts/Inter-ExtraBold.ttf"}, &why));
    CHECK(!font_choice_usable(app, FontChoice{"fonts/nothing.ttf", "fonts/nothing.ttf"}, &why));
    CHECK(why.find("nothing.ttf") != std::string::npos);
    CHECK(!font_choice_usable(app, FontChoice{"fonts/Inter-Regular.ttf", "fonts/OFL.txt"}, &why));
    CHECK_EQ(font_choice_name(app, FontChoice{}), std::string(kPylonDefaultName));
    CHECK_EQ(font_choice_name(app, FontChoice{kDefaultFontRegular, kDefaultFontBold}), std::string(kPylonDefaultName));
    CHECK_EQ(font_choice_name(app, FontChoice{"fonts/Ubuntu-M.ttf", "fonts/Ubuntu-B.ttf"}), std::string("Ubuntu"));
    CHECK_EQ(font_choice_name(app, FontChoice{"/gone/Some-Font.ttf", "/gone/Some-Font.ttf"}), std::string("Some-Font"));
}

// Settings → Subtitles → Subtitle font: the files subtitles are drawn with, paired as Pylon Default.
TEST("subtitle_font") {
    const std::string app = fs::path(kFonts).parent_path().string();  // assets/: fonts/ under it
    const FontChoice ubuntu{"fonts/Ubuntu-M.ttf", "fonts/Ubuntu-B.ttf"};
    const FontChoice none;

    SubtitleFont f = subtitle_font_for("", ubuntu, app);  // the default: Pylon Default, whatever the interface's
    CHECK(f.pylon_default);
    CHECK_EQ(f.name, std::string(kPylonDefaultName));
    CHECK_EQ(f.text, app + "/" + kDefaultFontRegular);
    CHECK_EQ(f.bold, app + "/" + kDefaultFontBold);
    CHECK(f.missing.empty());

    CHECK(f.ass_name.empty());  // the style keeps Inter

    f = subtitle_font_for(kSubtitleFontAsInterface, ubuntu, app);
    CHECK(!f.pylon_default);
    CHECK_EQ(f.name, std::string("Ubuntu"));
    CHECK_EQ(f.text, app + "/fonts/Ubuntu-M.ttf");
    CHECK_EQ(f.bold, app + "/fonts/Ubuntu-B.ttf");
    CHECK_EQ(f.ass_name, std::string("Ubuntu Medium"));  // its full name: libass finds a TrueType face by that

    f = subtitle_font_for(kSubtitleFontAsInterface, none, app);  // the interface's is Pylon Default
    CHECK(f.pylon_default);
    CHECK_EQ(f.text, app + "/" + kDefaultFontRegular);

    f = subtitle_font_for("fonts/RobotoCondensed-Regular.ttf|fonts/RobotoCondensed-Bold.ttf", none, app);
    CHECK(!f.pylon_default);
    CHECK_EQ(f.name, std::string("Roboto Condensed"));
    CHECK_EQ(f.text, app + "/fonts/RobotoCondensed-Regular.ttf");
    CHECK_EQ(f.bold, app + "/fonts/RobotoCondensed-Bold.ttf");
    CHECK_EQ(f.ass_name, std::string("Roboto Condensed"));

    f = subtitle_font_for(std::string(kDefaultFontRegular) + "|" + kDefaultFontBold, ubuntu, app);
    CHECK(f.pylon_default);

    f = subtitle_font_for("/gone/Some-Font.ttf|/gone/Some-Font-Bold.ttf", ubuntu, app);  // gone: Pylon Default
    CHECK(f.pylon_default);
    CHECK_EQ(f.missing, std::string("/gone/Some-Font.ttf"));
    CHECK_EQ(f.bold, app + "/" + kDefaultFontBold);
}

TEST("copies_for_the_next_start") {
    const std::string dir = "test-font-cache";
    fs::remove_all(dir);
    fs::create_directories(dir);
    CHECK(read_font_cache(dir).empty());
    CHECK(read_font_trial(dir).empty());
    const FontChoice c{"fonts/Ubuntu-M.ttf", "fonts/Ubuntu-B.ttf"};
    CHECK(write_font_cache(dir, c));
    CHECK(read_font_cache(dir) == c);
    CHECK(write_font_trial(dir, c));
    CHECK(read_font_trial(dir) == c);
    CHECK(write_font_trial(dir, FontChoice{}));  // the start got through
    CHECK(read_font_trial(dir).empty());
    CHECK(write_font_cache(dir, FontChoice{}));
    CHECK(read_font_cache(dir).empty());
    fs::remove_all(dir);
}

TEST("digits_and_weights") {
    const std::string inter_bold = kFonts + "/Inter-ExtraBold.ttf";
    const float inter = digit_height(inter_bold);
    CHECK(inter > 0.58f && inter < 0.62f);  // 1490 units of 1984 + 494
    CHECK_EQ(digit_height("/nonexistent.ttf"), 0.0f);
    // The clock: Inter where it was, Ubuntu's higher digits a little higher.
    CHECK(std::abs(clock_digit_height(inter_bold, inter_bold) - 0.727f) < 0.001f);
    const float ubuntu = clock_digit_height(kFonts + "/Ubuntu-B.ttf", inter_bold);
    CHECK(ubuntu > 0.73f && ubuntu < 0.77f);
    CHECK_EQ(clock_digit_height("/nonexistent.ttf", inter_bold), 0.0f);
    CHECK_EQ(clock_digit_height(inter_bold, "/nonexistent.ttf"), 0.0f);
    CHECK_EQ(std::string(weight_name(600)), std::string("SemiBold"));
    CHECK_EQ(std::string(weight_name(800)), std::string("ExtraBold"));
    CHECK_EQ(std::string(weight_name(400)), std::string("Regular"));
    CHECK_EQ(std::string(weight_name(1)), std::string("Thin"));
    CHECK_EQ(std::string(weight_name(1000)), std::string("Black"));
}
