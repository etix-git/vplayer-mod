// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(image-ext): see kit_compat.hpp.
#include "kit_compat/image_kinds.hpp"

#include <cctype>
#include <set>

namespace vplayer::compat {

namespace {

std::string lower_extension(const std::string &name) {
    const size_t dot = name.rfind('.');
    const size_t slash = name.rfind('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string e = name.substr(dot + 1);
    for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

}  // namespace

wnk::platform::FileKind file_kind(const std::string &name) {
    static const std::set<std::string> kMore = {"tif", "tiff", "tga", "psd", "ppm", "pgm", "pbm", "pnm", "jp2",
                                                "j2k", "qoi",  "exr", "hdr", "dds", "pcx", "jfif", "jpe"};
    const auto kind = wnk::platform::file_kind(name);
    if (kind == wnk::platform::FileKind::Other && kMore.count(lower_extension(name)) != 0) return wnk::platform::FileKind::Image;
    return kind;
}

void fix_kind(wnk::platform::FileEntry &e) {
    if (e.kind == wnk::platform::FileKind::Other) e.kind = file_kind(e.name);
}

}  // namespace vplayer::compat
