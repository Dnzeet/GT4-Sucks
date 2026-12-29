#pragma once

// A server's address by its name, looked up on a thread of its own: without a connection the system may take minutes to say
// that it does not know the name, and the game goes on meanwhile. An address found is kept.

#include "gt4r/base/types.h"
#include "net/socket.h"

#include <atomic>
#include <memory>
#include <string>

namespace gt4r::net {

class HostLookup {
public:
    enum class State { Idle, Looking, Found, Failed };
    // "host" or "host:port". Found at once when it is known already or in digits; never waits.
    State start(const std::string& host, u16 default_port);
    State poll(); // every frame while Looking
    State state() const { return state_; }
    const gt3r::net::Address& address() const { return address_; } // Found
    const std::string& error() const { return error_; }            // Failed

private:
    struct Work { // shared with its thread, which may outlive this
        std::atomic<bool> done{false};
        gt3r::net::Address address;
        std::string error;
        bool found = false;
    };
    std::shared_ptr<Work> work_;
    gt3r::net::Address address_;
    std::string host_, error_;
    State state_ = State::Idle;
};

} // namespace gt4r::net
