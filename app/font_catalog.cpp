// SPDX-License-Identifier: GPL-3.0-or-later
#include "font_catalog.hpp"

#include "prefs_copy.hpp"

#include "wnk/render/font.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <unistd.h>

namespace vplayer {

namespace {

// Reads `len` bytes at `offset` of the file (false past its end).
using ReadAt = std::function<bool(uint32_t offset, uint32_t len, std::string *out)>;

uint16_t u16(const std::string &b, size_t at) {
    return at + 2 <= b.size() ? static_cast<uint16_t>((static_cast<uint8_t>(b[at]) << 8) | static_cast<uint8_t>(b[at + 1])) : 0;
}
uint32_t u32(const std::string &b, size_t at) {
    return at + 4 <= b.size() ? (static_cast<uint32_t>(u16(b, at)) << 16) | u16(b, at + 2) : 0;
}

// UTF-16BE to UTF-8 (pairs of surrogates joined; a lone one dropped).
std::string utf16be_to_utf8(const std::string &s) {
    std::string out;
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        uint32_t c = u16(s, i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) {
            const uint32_t lo = u16(s, i + 2);
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        if (c >= 0xD800 && c < 0xE000) continue;
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

// Mac Roman names: their ASCII part (the rest is rare in family names).
std::string mac_roman(const std::string &s) {
    std::string out;
    for (char ch : s) out += static_cast<unsigned char>(ch) < 0x80 ? ch : '?';
    return out;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

std::string lower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A family name (name ID 1) without the weight words some fonts put in it ("Ubuntu Medium").
std::string without_weight_words(std::string name) {
    static const char *const words[] = {"extrabold", "extra bold", "ultrabold", "semibold", "semi bold", "demibold",
                                        "demi bold", "extralight", "extra light", "ultralight", "bold", "black",
                                        "heavy", "medium", "light", "thin", "regular", "book"};
    for (bool again = true; again;) {
        again = false;
        const std::string low = lower(name);
        for (const char *w : words) {
            const std::string word = std::string(" ") + w;
            if (low.size() > word.size() && low.compare(low.size() - word.size(), word.size(), word) == 0) {
                name = trim(name.substr(0, name.size() - word.size()));
                again = true;
                break;
            }
        }
    }
    return name;
}

struct Table {
    uint32_t offset = 0, length = 0;
};

FontFileInfo parse(const ReadAt &read, const std::string &path) {
    FontFileInfo info;
    info.path = path;
    std::string head;
    if (!read(0, 12, &head)) return info;
    uint32_t base = 0;
    const uint32_t tag = u32(head, 0);
    if (tag == 0x74746366) {  // "ttcf": the first face, as the kit takes
        std::string ttc;
        if (!read(12, 4, &ttc)) return info;
        base = u32(ttc, 0);
        if (!read(base, 12, &head)) return info;
    }
    const uint32_t version = u32(head, 0);
    if (version != 0x00010000 && version != 0x74727565 /* true */ && version != 0x4F54544F /* OTTO */) return info;
    const uint16_t count = u16(head, 4);
    if (count == 0 || count > 200) return info;
    std::string dir;
    if (!read(base + 12, static_cast<uint32_t>(count) * 16, &dir)) return info;
    std::map<std::string, Table> tables;
    for (uint16_t i = 0; i < count; ++i) tables[dir.substr(i * 16u, 4)] = Table{u32(dir, i * 16u + 8), u32(dir, i * 16u + 12)};
    const bool outlines = (tables.count("glyf") && tables.count("loca")) || tables.count("CFF ");
    if (!tables.count("cmap") || !outlines) return info;  // CFF2 alone: the kit's stb_truetype cannot draw it
    info.variable = tables.count("fvar") > 0;

    std::string t;
    if (auto it = tables.find("OS/2"); it != tables.end() && read(it->second.offset, std::min<uint32_t>(it->second.length, 64), &t)) {
        if (const uint16_t w = u16(t, 4); w >= 1 && w <= 1000) info.weight = w;
        if (t.size() >= 64) info.italic = (u16(t, 62) & 0x0201) != 0;  // ITALIC or OBLIQUE
    }
    if (auto it = tables.find("head"); it != tables.end() && read(it->second.offset, std::min<uint32_t>(it->second.length, 54), &t))
        info.italic = info.italic || (u16(t, 44) & 0x0002) != 0;

    // The names: Windows English first, then any Windows, then Mac Roman.
    if (auto it = tables.find("name"); it != tables.end() && it->second.length < (1u << 20) &&
                                       read(it->second.offset, it->second.length, &t)) {
        const uint16_t n = u16(t, 2), strings = u16(t, 4);
        std::map<uint16_t, std::pair<int, std::string>> best;  // name ID → (rank, text)
        for (uint16_t i = 0; i < n; ++i) {
            const size_t r = 6 + i * 12u;
            if (r + 12 > t.size()) break;
            const uint16_t platform = u16(t, r), encoding = u16(t, r + 2), language = u16(t, r + 4), id = u16(t, r + 6);
            const uint16_t len = u16(t, r + 8), off = u16(t, r + 10);
            if (id != 1 && id != 2 && id != 4 && id != 16 && id != 17) continue;
            int rank;
            if (platform == 3 && (encoding == 1 || encoding == 10)) {
                rank = language == 0x409 ? 3 : 2;
            } else if (platform == 1 && encoding == 0) {
                rank = 1;
            } else if (platform == 0) {
                rank = 1;
            } else {
                continue;
            }
            const size_t at = static_cast<size_t>(strings) + off;
            if (at + len > t.size()) continue;
            auto &slot = best[id];
            if (rank <= slot.first) continue;
            const std::string raw = t.substr(at, len);
            slot = {rank, trim(platform == 1 ? mac_roman(raw) : utf16be_to_utf8(raw))};
        }
        auto name = [&best](uint16_t id) { return best.count(id) ? best[id].second : std::string(); };
        info.family = !name(16).empty() ? name(16) : without_weight_words(name(1));
        info.style = !name(17).empty() ? name(17) : name(2);
        info.full_name = name(4);
    }
    if (info.family.empty()) {  // no names: the file's
        const size_t slash = path.find_last_of('/');
        std::string file = path.substr(slash == std::string::npos ? 0 : slash + 1);
        info.family = file.substr(0, file.find_last_of('.'));
    }
    info.ok = true;
    return info;
}

bool font_file_name(const std::string &name) {
    const std::string low = lower(name);
    auto ends = [&low](const char *s) {
        const std::string x = s;
        return low.size() > x.size() && low.compare(low.size() - x.size(), x.size(), x) == 0;
    };
    return ends(".ttf") || ends(".otf") || ends(".ttc");
}

bool has_letters(const wnk::render::FontFace &face, const std::u32string &letters) {
    return std::all_of(letters.begin(), letters.end(), [&face](char32_t c) { return face.covers(c); });
}

std::u32string range(char32_t from, char32_t to) {
    std::u32string s;
    for (char32_t c = from; c <= to; ++c) s += c;
    return s;
}

}  // namespace

FontFileInfo parse_font_info(const std::string &bytes, const std::string &path) {
    return parse(
        [&bytes](uint32_t offset, uint32_t len, std::string *out) {
            if (static_cast<uint64_t>(offset) + len > bytes.size()) return false;
            *out = bytes.substr(offset, len);
            return true;
        },
        path);
}

FontFileInfo read_font_info(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        FontFileInfo info;
        info.path = path;
        return info;
    }
    return parse(
        [&f](uint32_t offset, uint32_t len, std::string *out) {
            out->assign(len, '\0');
            f.clear();
            f.seekg(offset);
            f.read(out->data(), len);
            return static_cast<uint32_t>(f.gcount()) == len;
        },
        path);
}

std::vector<FontFamily> group_families(const std::vector<FontFileInfo> &files, bool system) {
    std::map<std::string, std::vector<const FontFileInfo *>> by_name;
    for (const auto &f : files)
        if (f.ok && !f.italic && !f.family.empty()) by_name[lower(f.family)].push_back(&f);
    std::vector<FontFamily> out;
    for (auto &[key, faces] : by_name) {
        std::sort(faces.begin(), faces.end(), [](const FontFileInfo *a, const FontFileInfo *b) {
            return a->weight != b->weight ? a->weight < b->weight : a->path < b->path;
        });
        // The text: nearest 600 (Inter SemiBold), the lighter of two as near, among the faces that leave
        // a heavier one for the bold (a Regular and a Bold: the Regular); any face when none does.
        const int heaviest = faces.back()->weight;
        const FontFileInfo *regular = nullptr;
        for (const auto *f : faces) {
            if (f->weight >= heaviest && f->weight != faces.front()->weight) continue;
            if (regular == nullptr || std::abs(f->weight - 600) < std::abs(regular->weight - 600)) regular = f;
        }
        // The bold: nearest 800 among the heavier ones, the heavier of two as near.
        const FontFileInfo *bold = nullptr;
        for (const auto *f : faces) {
            if (f->weight <= regular->weight) continue;
            if (bold == nullptr || std::abs(f->weight - 800) <= std::abs(bold->weight - 800)) bold = f;
        }
        if (bold == nullptr) bold = regular;
        FontFamily fam;
        fam.name = regular->family;
        fam.regular = regular->path;
        fam.bold = bold->path;
        fam.regular_weight = regular->weight;
        fam.bold_weight = bold->weight;
        fam.system = system;
        out.push_back(std::move(fam));
    }
    std::sort(out.begin(), out.end(), [](const FontFamily &a, const FontFamily &b) { return lower(a.name) < lower(b.name); });
    return out;
}

std::u32string required_letters(const std::string &language) {
    std::u32string s = range(U'A', U'Z') + range(U'a', U'z') + range(U'0', U'9');
    const std::string lang = lower(language.substr(0, language.find_first_of("-_")));
    const std::u32string cyrillic = range(U'А', U'я');
    if (lang == "ru") s += cyrillic + U"Ёё";
    if (lang == "uk") s += cyrillic + U"ЄІЇҐєіїґ";
    if (lang == "sr") s += U"ČčĆćĐđŠšŽž";  // Pylon's Serbian is Latin
    if (lang == "de") s += U"ÄÖÜäöüß";
    if (lang == "fr") s += U"àâçèéêëîïôùûœ";
    if (lang == "es") s += U"áéíñóúü¿¡";
    return s;
}

std::vector<FontFamily> scan_font_families(const std::string &app_dir, const std::string &language,
                                           const std::string &system_dir) {
    const std::u32string letters = required_letters(language);
    auto usable = [&letters](const std::string &path) {
        const FontFileInfo info = read_font_info(path);
        if (!info.ok || info.italic) return FontFileInfo{};
        const auto face = wnk::render::FontFace::from_file(path);
        if (!face || !has_letters(*face, letters)) return FontFileInfo{};
        return info;
    };
    std::vector<FontFileInfo> own, tv;
    const std::string dir = app_dir + "/fonts";
    if (DIR *d = ::opendir(dir.c_str())) {
        std::vector<std::string> names;
        while (const dirent *e = ::readdir(d)) names.emplace_back(e->d_name);
        ::closedir(d);
        std::sort(names.begin(), names.end());
        for (const auto &n : names) {
            if (n.empty() || n[0] == '.' || n.rfind("Fallback-", 0) == 0 || !font_file_name(n)) continue;
            if (FontFileInfo info = usable(dir + "/" + n); info.ok) own.push_back(std::move(info));
        }
    }
    if (!system_dir.empty()) {
        const wnk::render::FontFinder finder({system_dir});
        for (const auto &path : finder.files())
            if (FontFileInfo info = usable(path); info.ok) tv.push_back(std::move(info));
    }
    std::vector<FontFamily> out = group_families(own, false);
    // Pylon's own: the family its default text file is in, with the default's two files, first.
    const std::string regular = app_dir + "/" + kDefaultFontRegular, bold = app_dir + "/" + kDefaultFontBold;
    const auto def = std::find_if(own.begin(), own.end(), [&regular](const FontFileInfo &f) { return f.path == regular; });
    const auto bold_info = std::find_if(own.begin(), own.end(), [&bold](const FontFileInfo &f) { return f.path == bold; });
    if (def != own.end()) {
        const auto fam = std::find_if(out.begin(), out.end(), [&def](const FontFamily &f) { return lower(f.name) == lower(def->family); });
        if (fam != out.end()) {
            fam->name = kPylonDefaultName;
            fam->regular = regular;
            fam->regular_weight = def->weight;
            if (bold_info != own.end()) {
                fam->bold = bold;
                fam->bold_weight = bold_info->weight;
            }
            fam->pylon_default = true;
            std::rotate(out.begin(), fam, fam + 1);
        }
    }
    for (auto &f : group_families(tv, true)) out.push_back(std::move(f));
    return out;
}

FontChoice parse_font_choice(const std::string &text) {
    FontChoice c;
    const size_t bar = text.find('|');
    c.regular = trim(text.substr(0, bar));
    c.bold = bar == std::string::npos ? c.regular : trim(text.substr(bar + 1));
    if (c.regular.empty() || c.bold.empty()) return {};
    return c;
}

std::string font_choice_text(const FontChoice &c) { return c.empty() ? std::string() : c.regular + "|" + c.bold; }

FontChoice font_choice_for(const FontFamily &f, const std::string &app_dir) {
    const std::string prefix = app_dir + "/";
    auto rel = [&prefix](const std::string &p) { return p.rfind(prefix, 0) == 0 ? p.substr(prefix.size()) : p; };
    FontChoice c{rel(f.regular), rel(f.bold)};
    return is_default_font(c) ? FontChoice{} : c;
}

bool is_default_font(const FontChoice &c) {
    return c.empty() || (c.regular == kDefaultFontRegular && c.bold == kDefaultFontBold);
}

std::string font_file(const std::string &app_dir, const std::string &path) {
    return !path.empty() && path[0] == '/' ? path : app_dir + "/" + path;
}

std::string kit_font_path(const std::string &app_dir, const std::string &path) {
    if (path.empty() || path[0] != '/') return path;
    // One "../" per folder of app_dir, and some to spare (".." at the root stays there): app_dir is the
    // real folder (/proc/self/exe's), but the spare ones cover a link in it all the same.
    size_t depth = 0;
    for (size_t i = 0; i < app_dir.size(); ++i)
        if (app_dir[i] != '/' && (i == 0 || app_dir[i - 1] == '/')) ++depth;
    std::string out;
    for (size_t i = 0; i < depth + 8; ++i) out += "../";
    return out + path.substr(1);
}

std::string font_choice_name(const std::string &app_dir, const FontChoice &c) {
    if (is_default_font(c)) return kPylonDefaultName;
    const std::string path = font_file(app_dir, c.regular);
    const FontFileInfo info = read_font_info(path);
    if (!info.family.empty()) return info.family;
    const size_t slash = path.find_last_of('/');
    const std::string file = path.substr(slash == std::string::npos ? 0 : slash + 1);
    return file.substr(0, file.find_last_of('.'));  // gone or unreadable: its file's name
}

SubtitleFont subtitle_font_for(const std::string &stored, const FontChoice &ui_in_use, const std::string &app_dir) {
    const FontChoice c = stored == kSubtitleFontAsInterface ? ui_in_use : parse_font_choice(stored);
    SubtitleFont out;
    out.name = kPylonDefaultName;
    out.text = font_file(app_dir, kDefaultFontRegular);
    out.bold = font_file(app_dir, kDefaultFontBold);
    if (is_default_font(c)) return out;
    // Only whether they are there: the list offers fonts already read, and a TV's CJK face is 20 MB.
    for (const std::string *p : {&c.regular, &c.bold}) {
        const std::string path = font_file(app_dir, *p);
        if (::access(path.c_str(), R_OK) != 0) {
            out.missing = path;
            return out;
        }
    }
    out.name = font_choice_name(app_dir, c);
    out.text = font_file(app_dir, c.regular);
    out.bold = font_file(app_dir, c.bold);
    out.ass_name = read_font_info(out.text).full_name;
    if (out.ass_name.find(',') != std::string::npos) out.ass_name.clear();
    out.pylon_default = false;
    return out;
}

bool font_choice_usable(const std::string &app_dir, const FontChoice &c, std::string *why) {
    if (c.empty()) return true;
    const std::u32string latin = required_letters("en");
    for (const std::string *p : {&c.regular, &c.bold}) {
        const std::string path = font_file(app_dir, *p);
        std::string err;
        const auto face = wnk::render::FontFace::from_file(path, &err);
        if (!face) {
            if (why != nullptr) *why = path + ": " + (err.empty() ? "not a font" : err);
            return false;
        }
        if (!has_letters(*face, latin)) {
            if (why != nullptr) *why = path + ": no Latin letters or digits";
            return false;
        }
    }
    return true;
}

float digit_height(const std::string &path) {
    const auto face = wnk::render::FontFace::from_file(path);
    if (!face) return 0;
    const int glyph = face->glyph_index(U'0');
    if (glyph == 0) return 0;
    constexpr float kPx = 200;
    const wnk::render::GlyphBitmap g = face->rasterize(glyph, kPx);
    if (g.height <= 0) return 0;
    return static_cast<float>(-g.y_offset) / kPx;
}

float clock_digit_height(const std::string &path, const std::string &inter_path) {
    const float inter = digit_height(inter_path);
    const float font = digit_height(path);
    if (inter <= 0 || font <= 0) return 0;
    return 0.727f * font / inter;
}

const char *weight_name(int weight) {
    static const char *const names[] = {"Thin", "ExtraLight", "Light", "Regular", "Medium", "SemiBold", "Bold", "ExtraBold", "Black"};
    const int i = std::clamp((weight + 50) / 100, 1, 9) - 1;
    return names[i];
}

FontChoice read_font_cache(const std::string &dir) { return parse_font_choice(read_prefs_line(dir, "font")); }
bool write_font_cache(const std::string &dir, const FontChoice &c) { return write_prefs_line(dir, "font", font_choice_text(c)); }
FontChoice read_font_trial(const std::string &dir) { return parse_font_choice(read_prefs_line(dir, "font-trial")); }
bool write_font_trial(const std::string &dir, const FontChoice &c) {
    return write_prefs_line(dir, "font-trial", font_choice_text(c));
}

}  // namespace vplayer
