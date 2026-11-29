// SPDX-License-Identifier: GPL-3.0-or-later
// The embedded translations (tr.hpp): every catalog parses, the TV's tags find them, the Settings
// choice wins over the TV's, and a language or string without a translation shows in English.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "tr.hpp"

#include <string>

using namespace vplayer;
using wnk::i18n::Locale;

// Each catalog is a JSON object of strings and plural objects, with no entry the catalog rejects.
TEST("embedded_catalogs_parse") {
    CHECK(!embedded_catalogs().empty());
    for (const auto &e : embedded_catalogs()) {
        wnk::i18n::Catalog c(Locale::parse(e.tag));
        std::string err;
        CHECK(c.add_json(e.json, &err));
        CHECK_EQ(err, std::string());
        CHECK(c.size() > 100);
    }
}

// Every language offered in Settings, but English, has its catalog.
TEST("ui_languages_have_catalogs") {
    for (const auto &l : ui_languages()) {
        if (std::string(l.tag) == "en") continue;
        bool found = false;
        for (const auto &e : embedded_catalogs()) found = found || std::string(e.tag) == l.tag;
        CHECK(found);
    }
}

TEST("tv_locale_picks_the_catalog") {
    CHECK(init_language(Locale::parse("ru-RU"), "") > 0);
    CHECK_EQ(tr("Settings"), std::string("Настройки"));
    CHECK_EQ(tr("no such string {x}", {{"x", "1"}}), std::string("no such string 1"));  // English
    // The TV's Serbian, in either script's tag, finds sr.json (Latin).
    CHECK(init_language(Locale::parse("sr-Latn-RS"), "") > 0);
    const std::string sr = tr("Settings");
    CHECK(sr != "Settings");
    CHECK(init_language(Locale::parse("sr_RS"), "") > 0);
    CHECK_EQ(tr("Settings"), sr);
    CHECK(init_language(Locale::parse("uk-UA"), "") > 0);
    CHECK_EQ(tr("Settings"), std::string("Налаштування"));
}

TEST("settings_choice_wins") {
    init_language(Locale::parse("ru-RU"), "de");
    CHECK_EQ(catalog().locale().language, std::string("de"));
    CHECK_EQ(tr("Settings"), std::string("Einstellungen"));
    init_language(Locale::parse("ru-RU"), "en");
    CHECK_EQ(tr("Settings"), std::string("Settings"));
}

// A language without a catalog: English.
TEST("unknown_language_is_english") {
    CHECK_EQ(init_language(Locale::parse("ja-JP"), ""), size_t(0));
    CHECK_EQ(tr("Settings"), std::string("Settings"));
    CHECK_EQ(trn("{n} file", "{n} files", 3), std::string("3 files"));
}
