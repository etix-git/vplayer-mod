// SPDX-License-Identifier: GPL-3.0-or-later
#include "tr.hpp"

#include "wnk/log.hpp"

namespace vplayer {
namespace {

wnk::i18n::Catalog &the_catalog() {
    static wnk::i18n::Catalog c;
    return c;
}

}  // namespace

size_t init_language(const wnk::i18n::Locale &tv_locale, const std::string &override_tag) {
    const wnk::i18n::Locale locale = override_tag.empty() ? tv_locale : wnk::i18n::Locale::parse(override_tag);
    wnk::i18n::Catalog c(locale);
    // Most specific first: its entries win over the ones a broader tag adds later.
    int files = 0;
    for (const auto &tag : wnk::i18n::fallback_chain(locale)) {
        for (const auto &e : embedded_catalogs()) {
            if (tag != e.tag) continue;
            std::string err;
            if (c.add_json(e.json, &err)) ++files;
            if (!err.empty()) WNK_LOGW("i18n", "embedded %s.json: %s", e.tag, err.c_str());
        }
    }
    the_catalog() = std::move(c);
    WNK_LOGI("i18n", "ui language %s (tv %s, override %s): %d catalog(s), %zu entries", locale.tag().c_str(),
             tv_locale.tag().c_str(), override_tag.empty() ? "none" : override_tag.c_str(), files,
             the_catalog().size());
    return the_catalog().size();
}

const wnk::i18n::Catalog &catalog() { return the_catalog(); }

std::string tr(std::string_view english, const wnk::i18n::Args &args) { return the_catalog().tr(english, args); }

std::string trn(std::string_view one, std::string_view other, int64_t n, const wnk::i18n::Args &args) {
    return the_catalog().trn(one, other, n, args);
}

const std::vector<UiLanguage> &ui_languages() {
    static const std::vector<UiLanguage> list = {
        {"en", "English"},  {"de", "Deutsch"}, {"es", "Español"},    {"fr", "Français"},
        {"sr", "Srpski"},   {"ru", "Русский"}, {"uk", "Українська"},
    };
    return list;
}

}  // namespace vplayer
