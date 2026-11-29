// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app's UI language. Translations are i18n/<tag>.json in the source tree (English text as the key,
// as wnk/i18n/i18n.hpp describes); the build embeds them in the executable (cmake/embed_i18n.cmake), so
// the package carries no catalog files. A string missing from the catalog shows in English.
//
// The language is the one the user picked in Settings (AppSettings::ui_language), else the TV's
// (ctx.i18n().locale(): settingsservice localeInfo, LANG on the host, {"wnkLocale":"ru"} at launch).
// init_language() runs once in on_start, before the screens are built; until then (and in unit tests)
// tr() gives the English text.
#pragma once

#include "wnk/i18n/i18n.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Marks a table entry ("White") as a key for tools/i18n-check.py; the code translates it where it is
// shown, tr(entry), since such tables are built before the language is known.
#define N_(s) s

namespace vplayer {

// The catalogs embedded at build time: tag ("ru", "sr") and the JSON text.
struct EmbeddedCatalog {
    const char *tag;
    std::string_view json;
};
const std::vector<EmbeddedCatalog> &embedded_catalogs();

// The UI language: `override_tag` when not empty, else `tv_locale`. Returns the number of entries.
size_t init_language(const wnk::i18n::Locale &tv_locale, const std::string &override_tag);
const wnk::i18n::Catalog &catalog();

std::string tr(std::string_view english, const wnk::i18n::Args &args = {});
// {n} is the count, formatted for the language; the count's plural category picks the form.
std::string trn(std::string_view one, std::string_view other, int64_t n, const wnk::i18n::Args &args = {});

// The languages offered in Settings, in the order shown: tag and the language's own name.
struct UiLanguage {
    const char *tag;
    const char *native_name;
};
const std::vector<UiLanguage> &ui_languages();

}  // namespace vplayer
