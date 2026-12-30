// SPDX-License-Identifier: Apache-2.0

#include "steamgb/local_link.hpp"
#include "steamgb/memory_bus.hpp"

#include <stdexcept>

namespace steamgb {

LocalLinkCable::LocalLinkCable(MemoryBus& first, MemoryBus& second)
    : first_(first), second_(second) {
    if (&first == &second || first.serial_peer_ || second.serial_peer_) {
        throw std::invalid_argument("A local cable requires two disconnected emulators.");
    }
    first_.serial_peer_ = &second_;
    second_.serial_peer_ = &first_;
}

LocalLinkCable::~LocalLinkCable() {
    first_.serial_peer_ = nullptr;
    second_.serial_peer_ = nullptr;
}

} // namespace steamgb
