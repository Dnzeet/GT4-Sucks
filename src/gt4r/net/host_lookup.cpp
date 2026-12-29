#include "gt4r/net/host_lookup.h"

#include <system_error>
#include <thread>
#include <utility>

namespace gt4r::net {

HostLookup::State HostLookup::start(const std::string& host, u16 default_port) {
    if (host != host_) host_ = host, address_ = {}, work_.reset(), state_ = State::Idle;
    if (state_ == State::Found || state_ == State::Looking) return poll();
    error_.clear();
    if (gt3r::net::parse_address(host, default_port, address_)) return state_ = State::Found; // (digits: known without asking anyone)
    work_ = std::make_shared<Work>();
    try {
        std::thread([work = work_, host, default_port] {
            work->found = gt3r::net::resolve(host, default_port, work->address, &work->error);
            work->done.store(true, std::memory_order_release);
        }).detach();
        state_ = State::Looking;
    } catch (const std::system_error&) { // (no thread to be had)
        work_.reset(), error_ = "no thread for the lookup", state_ = State::Failed;
    }
    return state_;
}

HostLookup::State HostLookup::poll() {
    if (state_ != State::Looking || !work_->done.load(std::memory_order_acquire)) return state_;
    const std::shared_ptr<Work> work = std::exchange(work_, nullptr);
    if (work->found) address_ = work->address;
    else error_ = work->error;
    return state_ = work->found ? State::Found : State::Failed;
}

} // namespace gt4r::net
