// SPDX-License-Identifier: GPL-3.0-or-later
#include "default_player.hpp"

#include "wnk/platform/process.hpp"

#include <sstream>
#include <utility>

namespace vplayer {

namespace {

// DB8 as it is, but putKind: answered as done without asking, the kind being Pylon's.
class NoRegisterTransport final : public wnk::storage::Db8Transport {
 public:
    explicit NoRegisterTransport(std::unique_ptr<Db8Transport> db8) : db8_(std::move(db8)) {}

    bool call(const std::string &method, const std::string &payload, std::string *reply) override {
        if (method == "putKind") {
            *reply = R"({"returnValue":true})";
            return true;
        }
        return db8_->call(method, payload, reply);
    }

 private:
    std::unique_ptr<Db8Transport> db8_;
};

}  // namespace

std::string default_player_command(const std::string &app_dir, bool on) {
    if (app_dir.empty() || app_dir.find('\'') != std::string::npos) return {};
    return std::string("setsid /bin/sh '") + app_dir + "/scripts/default-player.sh' " + (on ? "on" : "off") +
           " </dev/null >" + kDefaultPlayerLog + " 2>&1 &";
}

bool tv_player_replaced(const std::string &mounts) {
    const std::string dir = std::string("/usr/palm/applications/") + kTvPlayerId;
    std::istringstream in(mounts);
    std::string device, mount_point, rest;
    while (in >> device >> mount_point && std::getline(in, rest)) {
        if (mount_point == dir) return true;
    }
    return false;
}

std::unique_ptr<wnk::storage::KeyValueStore> open_pylon_store(const std::string &app_id) {
    if (!wnk::platform::kIsWebOS || app_id == kPylonId) return nullptr;
    return open_pylon_store(wnk::storage::luna_db8_transport());
}

std::unique_ptr<wnk::storage::KeyValueStore> open_pylon_store(std::unique_ptr<wnk::storage::Db8Transport> transport) {
    auto store = wnk::storage::open_db8_store(kPylonId, std::make_unique<NoRegisterTransport>(std::move(transport)));
    const wnk::storage::Status s = store->get("wnk.probe", nullptr);
    if (s == wnk::storage::Status::Ok || s == wnk::storage::Status::NotFound) return store;
    return nullptr;
}

}  // namespace vplayer
