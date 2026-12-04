// Build from the repository root in an x64 Developer Command Prompt:
// cl /EHsc /std:c++17 /utf-8 tests\match_heartbeat.cpp team_project\team_project\netframe.cpp
#include <winsock2.h>
#include "../team_project/team_project/netframe.h"
#undef NDEBUG
#include <cassert>
#include <iostream>

int main() {
    using namespace std::chrono_literals;
    MatchHeartbeat host, guest;
    SendState toGuest, toHost;
    std::uint32_t hostSeq = UINT32_MAX, guestSeq = 3;
    auto take = [](SendState& state) {
        std::vector<DecodedFrame> frames;
        assert(state.sendQueue.size() == 1);
        assert(decodeFrames(state.sendQueue.front(), frames) && frames.size() == 1);
        state.sendQueue.pop_front();
        return frames.front();
    };

    assert(host.poll(toGuest, hostSeq) && toGuest.sendQueue.empty());
    host.lastReceived -= 2600ms;
    assert(host.poll(toGuest, hostSeq) && hostSeq == 1);
    assert(host.poll(toGuest, hostSeq) && toGuest.sendQueue.size() == 1);
    auto request = take(toGuest);
    assert(guest.receive(request, toHost, guestSeq) && guestSeq == 4);
    auto response = take(toHost);
    assert(response.body == request.body && response.header.sequence == 3);
    auto wrong = response;
    wrong.body.back() = 0;
    assert(!host.receive(wrong, toGuest, hostSeq));
    assert(host.receive(response, toGuest, hostSeq) && host.pendingId == 0);
    assert(!host.receive(response, toGuest, hostSeq));
    assert(toGuest.sendQueue.empty());

    // Regular traffic must not hide a missing response.
    assert(host.poll(toGuest, hostSeq));
    host.lastReceived = MatchHeartbeat::Clock::now();
    host.requestedAt -= 5100ms;
    assert(!host.poll(toGuest, hostSeq));
    guest.lastReceived -= 5100ms;
    assert(!guest.poll(toHost, guestSeq));
    std::cout << "Heartbeat PASS\n";
}
