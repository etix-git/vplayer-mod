// SPDX-License-Identifier: GPL-3.0-or-later
#include "pip.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace vplayer::pip {

std::optional<std::string> window_type(const std::string &params_json) {
    const auto j = nlohmann::json::parse(params_json, nullptr, false);
    if (!j.is_object()) return std::nullopt;
    const auto it = j.find("pip");
    if (it == j.end() || !it->is_boolean() || !it->get<bool>()) return std::nullopt;
    // {"windowType": "popup"}: _WEBOS_WINDOW_TYPE_POPUP; a value starting "_WEBOS_" as it is.
    if (auto t = j.find("windowType"); t != j.end() && t->is_string() && !t->get<std::string>().empty()) {
        std::string v = t->get<std::string>();
        if (v.rfind("_WEBOS_", 0) == 0) return v;
        for (auto &c : v) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return "_WEBOS_WINDOW_TYPE_" + v;
    }
    return std::string(kWindowType);
}

wnk::Rect box(int corner, int size) {
    static constexpr int kWidths[] = {384, 512, 640, 768, 960};  // XS S M L XL
    const int w = kWidths[std::clamp(size, 0, 4)], h = w * 9 / 16;
    corner = std::clamp(corner, 0, 3);
    const bool right = corner == 1 || corner == 3, bottom = corner >= 2;
    return {static_cast<float>(right ? 1920 - kMargin - w : kMargin),
            static_cast<float>(bottom ? 1080 - kMargin - h : kMargin), static_cast<float>(w), static_cast<float>(h)};
}

std::string region(const wnk::Rect &box) {
    char text[64];
    std::snprintf(text, sizeof text, "%d,%d,%d,%d", static_cast<int>(box.x), static_cast<int>(box.y),
                  static_cast<int>(box.w), static_cast<int>(box.h));
    return text;
}

std::string survival_command(const std::string &app_dir, const std::vector<std::string> &ids) {
    if (app_dir.empty() || app_dir.find('\'') != std::string::npos) return {};
    std::string command = "/bin/sh '" + app_dir + "/scripts/survival-mode.sh' " + (ids.empty() ? "off" : "on");
    for (const auto &id : ids) command += " " + id;
    return command;
}

std::optional<MediaChange> media_change(std::string_view category, std::string_view message) {
    constexpr std::string_view kTaken = "event type=10002 ", kBack = "event type=10001 ";
    if (category != "starfish") return std::nullopt;
    const bool taken = message.substr(0, kTaken.size()) == kTaken;
    if (!taken && message.substr(0, kBack.size()) != kBack) return std::nullopt;
    const auto brace = message.find('{');
    if (brace == std::string_view::npos) return std::nullopt;
    const auto j = nlohmann::json::parse(message.begin() + brace, message.end(), nullptr, false);
    if (!j.is_object() || (taken && j.value("code", 0) != 16)) return std::nullopt;
    const std::string service = j.value("serviceType", std::string());
    if (service.empty()) return std::nullopt;
    return MediaChange{taken, service == "all"};
}

}  // namespace vplayer::pip
