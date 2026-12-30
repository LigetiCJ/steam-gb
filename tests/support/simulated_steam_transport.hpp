// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

namespace steamgb::test {

struct LinkImpairments {
    unsigned a_to_b_us;
    unsigned b_to_a_us;
    unsigned jitter_us;
    unsigned drop_every = 0;
};

// Test double for the application-facing reliable, ordered message mode.
// This models message delivery, not Steam's retransmission or relay algorithms.
class SimulatedSteamTransport {
public:
    struct Message {
        unsigned receiver;
        unsigned arrival_us;
        std::vector<std::uint8_t> bytes;
        bool retried;
        bool held_for_order;
    };

    SimulatedSteamTransport(LinkImpairments impairments, std::mt19937& random)
        : impairments_(impairments), random_(random) {}

    void send(unsigned sender, unsigned now_us, std::vector<std::uint8_t> bytes) {
        const auto transit = sender ? impairments_.b_to_a_us : impairments_.a_to_b_us;
        auto arrival = now_us + transit + static_cast<unsigned>(random_() % (impairments_.jitter_us + 1));
        const auto sequence = ++sent_[sender];
        const bool retried = impairments_.drop_every != 0 && sequence % impairments_.drop_every == 0;
        if (retried) {
            // Lose the first attempt. Model one retry after a round trip and
            // a fixed timeout allowance. Deliver only the successful copy.
            arrival += impairments_.a_to_b_us + impairments_.b_to_a_us + 50'000;
        }
        const bool held = arrival < delivered_after_[sender];
        arrival = std::max(arrival, delivered_after_[sender]);
        delivered_after_[sender] = arrival;
        messages_.push_back({1U - sender, arrival, std::move(bytes), retried, held});
    }

    std::vector<Message> drain() {
        // Preserve send order when several messages become deliverable at once.
        std::stable_sort(messages_.begin(), messages_.end(), [](const auto& left, const auto& right) {
            return left.arrival_us < right.arrival_us;
        });
        return std::exchange(messages_, {});
    }

private:
    LinkImpairments impairments_;
    std::mt19937& random_;
    std::array<unsigned, 2> delivered_after_{};
    std::array<unsigned, 2> sent_{};
    std::vector<Message> messages_;
};

} // namespace steamgb::test
