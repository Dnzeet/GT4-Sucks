// A host on a relay server lets go of the relay channel of a player who came in through it and left (the engine's
// own since GT3 Revisited #768; SpecII carried it as a patch before). Before, the host bound it again once a second and the relay refused it each time, one more
// for every player who left or came back, until the host's own check-ins met the relay's rate limit. Loopback only.

#include "test_framework.h"

#include "net/relay_server.h"
#include "net/session.h"
#include "net/socket.h"
#include "net_ports.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <thread>

namespace {

struct FakeClock {
    static inline std::atomic<double> ms{0};
    static double read() { return ms.load(); }
    FakeClock() { ms = 1e6, gt3r::net::set_clock(&read); }
    ~FakeClock() { gt3r::net::set_clock(nullptr); }
};

} // namespace

TEST(net_relay_channel_let_go_when_player_leaves) {
    FakeClock fake;
    gt3r::net::Session::set_advertise_lan(false);
    gt3r::net::RelayServer relay;
    if (!gt4r::test::on_free_port([&](gt3r::u16 port) { return relay.open(port); })) SKIP("no UDP sockets here");
    const std::string server = "127.0.0.1:" + std::to_string(relay.port());
    gt3r::net::Session host;
    std::unique_ptr<gt3r::net::Session> guest;
    auto wait = [&](const std::function<bool()>& done, double step_ms = 5) {
        for (int i = 0; i < 4000; ++i) {
            host.poll();
            if (guest) guest->poll();
            relay.step(0);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::microseconds(500));
            FakeClock::ms.store(FakeClock::ms.load() + step_ms);
        }
        return false;
    };
    host.set_disc({"gt4", "a test"});
    CHECK(host.host_via(server, "One", "a", 0));
    CHECK(wait([&] { return !host.code().empty(); }));
    for (int round = 0; round < 3; ++round) { // comes in through the relay and leaves, three times
        guest = std::make_unique<gt3r::net::Session>();
        guest->set_disc({"gt4", "a test"});
        guest->set_block_direct(true), guest->set_punch_give_up_ms(500);
        guest->join_code(server, host.code(), "Two", "b", 0);
        CHECK(wait([&] { return host.players().size() == 2 && guest->players().size() == 2; }));
        CHECK(host.relay_channels() >= 1);
        // Stays past the host's hold on its join (two minutes; a guest leaving sooner was let go before too).
        const double joined = FakeClock::ms.load();
        CHECK(wait([&] { return FakeClock::ms.load() > joined + 130000; }, 100));
        CHECK(host.players().size() == 2);
        guest->close();
        CHECK(wait([&] { return host.players().size() == 1; }));
        guest.reset();
        CHECK(wait([&] { return host.relay_channels() == 0; }));
    }
    CHECK(host.relay_channels() == 0);
    // The lobby still takes players.
    guest = std::make_unique<gt3r::net::Session>();
    guest->set_disc({"gt4", "a test"});
    guest->set_block_direct(true), guest->set_punch_give_up_ms(500);
    guest->join_code(server, host.code(), "Two", "b", 0);
    CHECK(wait([&] { return host.players().size() == 2; }));
}
