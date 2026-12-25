// SPDX-License-Identifier: GPL-3.0-or-later
#include "subtitle_encoding.hpp"

#include "tr.hpp"

#include <iconv.h>
#include <strings.h>

#include <cerrno>
#include <cstdint>

namespace vplayer {
namespace {

struct CodePage {
    const char *name;
    uint16_t high[128];  // bytes 0x80..0xFF
};

const CodePage kPages[] = {
#include "player/codepages.inc"
};

const CodePage *find_page(const std::string &name) {
    for (const auto &p : kPages)
        if (strcasecmp(p.name, name.c_str()) == 0) return &p;
    return nullptr;
}

void put_utf8(std::string &out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | cp >> 6);
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | cp >> 12);
        out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string from_page(const std::string &bytes, const CodePage &page) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const char ch : bytes) {
        const auto c = static_cast<uint8_t>(ch);
        put_utf8(out, c < 0x80 ? c : page.high[c - 0x80]);
    }
    return out;
}

// Through iconv; false when it has no converter for `encoding` or the text is not in it. A byte
// sequence it cannot read becomes U+FFFD and conversion goes on.
bool from_iconv(const std::string &bytes, const std::string &encoding, std::string *out) {
    iconv_t cd = iconv_open("UTF-8", encoding.c_str());
    if (cd == reinterpret_cast<iconv_t>(-1)) return false;
    out->clear();
    char buf[1024];
    char *in = const_cast<char *>(bytes.data());
    size_t in_left = bytes.size();
    int bad = 0;
    while (in_left > 0) {
        char *o = buf;
        size_t o_left = sizeof buf;
        const size_t r = iconv(cd, &in, &in_left, &o, &o_left);
        out->append(buf, sizeof buf - o_left);
        if (r != static_cast<size_t>(-1)) continue;
        if (errno == E2BIG) continue;
        // EILSEQ or EINVAL (a truncated sequence at the end): skip a byte.
        put_utf8(*out, 0xFFFD);
        ++in;
        --in_left;
        if (++bad > 8 && bad * 4 > static_cast<int>(bytes.size())) break;  // not this encoding at all
    }
    iconv_close(cd);
    return bad * 4 <= static_cast<int>(bytes.size());
}

}  // namespace

const std::vector<SubtitleEncoding> &subtitle_encodings() {
    static const std::vector<SubtitleEncoding> list = {
        {N_("Automatic"), ""},
        {N_("Western European (Windows-1252)"), "Windows-1252"},
        {N_("Western European (ISO-8859-15)"), "ISO-8859-15"},
        {N_("Central European (Windows-1250)"), "Windows-1250"},
        {N_("Central European (ISO-8859-2)"), "ISO-8859-2"},
        {N_("Cyrillic (Windows-1251)"), "Windows-1251"},
        {N_("Russian (KOI8-R)"), "KOI8-R"},
        {N_("Ukrainian (KOI8-U)"), "KOI8-U"},
        {N_("Greek (Windows-1253)"), "Windows-1253"},
        {N_("Turkish (Windows-1254)"), "Windows-1254"},
        {N_("Hebrew (Windows-1255)"), "Windows-1255"},
        {N_("Arabic (Windows-1256)"), "Windows-1256"},
        {N_("Baltic (Windows-1257)"), "Windows-1257"},
        {N_("Vietnamese (Windows-1258)"), "Windows-1258"},
        {N_("Thai (Windows-874)"), "Windows-874"},
        {N_("Simplified Chinese (GB18030)"), "GB18030"},
        {N_("Traditional Chinese (Big5)"), "Big5"},
        {N_("Japanese (Shift_JIS)"), "Shift_JIS"},
        {N_("Korean (CP949)"), "CP949"},
    };
    return list;
}

int subtitle_encoding_index(const std::string &name) {
    const auto &list = subtitle_encodings();
    for (size_t i = 1; i < list.size(); ++i)
        if (strcasecmp(list[i].name, name.c_str()) == 0) return static_cast<int>(i);
    return 0;
}

const char *language_encoding(const std::string &language) {
    struct Entry {
        const char *languages;  // ISO 639-1 codes, space-separated
        const char *encoding;
    };
    static const Entry table[] = {
        {"ru uk be bg mk", "Windows-1251"},
        {"pl cs sk hu hr sl ro sr bs sq", "Windows-1250"},
        {"el", "Windows-1253"},
        {"tr az", "Windows-1254"},
        {"he yi", "Windows-1255"},
        {"ar fa ur", "Windows-1256"},
        {"lt lv et", "Windows-1257"},
        {"vi", "Windows-1258"},
        {"th", "Windows-874"},
        {"zh", "GB18030"},
        {"ja", "Shift_JIS"},
        {"ko", "CP949"},
    };
    if (language.size() >= 2) {
        const std::string code = language.substr(0, 2);
        for (const auto &e : table) {
            const std::string list = std::string(" ") + e.languages + " ";
            if (list.find(" " + code + " ") != std::string::npos) return e.encoding;
        }
    }
    return "Windows-1252";
}

std::string resolve_subtitle_encoding(const std::string &setting, const std::string &subtitle_language,
                                      const std::string &ui_language) {
    if (subtitle_encoding_index(setting) > 0) return setting;
    if (!subtitle_language.empty() && subtitle_language != "any") return language_encoding(subtitle_language);
    return language_encoding(ui_language);
}

std::string to_utf8(const std::string &bytes, const std::string &encoding) {
    if (const CodePage *page = find_page(encoding)) return from_page(bytes, *page);
    std::string out;
    if (!encoding.empty() && from_iconv(bytes, encoding, &out)) return out;
    return from_page(bytes, *find_page("Windows-1252"));
}

}  // namespace vplayer
