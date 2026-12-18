// The relay the Online battle menu offers and how a saved one is read (net/relay_setting.h), and how the lobby directory names
// a relay (net/relay_directory.h).

#include "test_framework.h"

#include "base/config.h"
#include "gt4r/net/relay_setting.h"
#include "gt4r/net/relay_directory.h"

using namespace gt4r;

namespace {

std::string server_of(const char* saved) {
    gt3r::IniDocument cfg;
    if (saved) cfg.set("online", "server", saved);
    return online_server(cfg);
}

} // namespace

TEST(relay_setting_default_is_the_relay_host) {
    CHECK(std::string(kOfferedServer) == "relay.gtmods.site:47631");
    CHECK(server_of(nullptr) == kOfferedServer);
}

TEST(relay_setting_former_defaults_become_todays) {
    for (const char* old : {"gtmods.site", "GTMods.site ", "gtmods.site:47631", "gt3r.gameversions.com", "gt3r.gameversions.com:47631"}) {
        CHECK(former_offered_server(old));
        CHECK(server_of(old) == kOfferedServer);
    }
}

TEST(relay_setting_a_chosen_relay_or_none_is_kept) {
    CHECK(server_of("") == "");
    CHECK(server_of("my.relay.example:5000") == "my.relay.example:5000");
    CHECK(server_of("relay.gtmods.site") == "relay.gtmods.site");
    CHECK(!former_offered_server("gtmods.site:5000"));
}

TEST(relay_setting_directory_names_one_relay_one_way) {
    CHECK(net::directory_relay("relay.gtmods.site:47631") == "relay.gtmods.site");
    CHECK(net::directory_relay(" Relay.GTMods.site ") == "relay.gtmods.site");
    CHECK(net::directory_relay("relay.gtmods.site:5000") == "relay.gtmods.site:5000");
    CHECK(net::directory_relay("[::1]:47631") == "[::1]:47631");
    CHECK(net::directory_relay("") == "");
}
