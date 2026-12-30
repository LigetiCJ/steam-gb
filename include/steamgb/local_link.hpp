// SPDX-License-Identifier: Apache-2.0

#pragma once

namespace steamgb {

class MemoryBus;

// In-process link cable. Both buses must outlive the cable and be stepped on
// the same thread. The console using the internal clock drives each edge.
class LocalLinkCable final {
public:
    LocalLinkCable(MemoryBus& first, MemoryBus& second);
    ~LocalLinkCable();
    LocalLinkCable(const LocalLinkCable&) = delete;
    LocalLinkCable& operator=(const LocalLinkCable&) = delete;

private:
    MemoryBus& first_;
    MemoryBus& second_;
};

} // namespace steamgb
