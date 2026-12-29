// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Collects the events of all threads in the order of time, and writes them as a trace. Recording itself is in perf.hpp, because it
// has to be fast.
#include "perf.hpp"

#include <algorithm>
#include <cstdio>

namespace cad::perf {

Recorder::Buffer *Recorder::acquire() {
    std::lock_guard lock(mutex_);
    for (auto &b : buffers_) {
        if (!b->leased) {
            b->leased = true;
            return b.get();
        }
    }
    if (buffers_.size() >= kMaxThreads) return nullptr;
    buffers_.push_back(std::make_unique<Buffer>());
    buffers_.back()->index = static_cast<std::uint16_t>(buffers_.size() - 1);
    buffers_.back()->leased = true;
    return buffers_.back().get();
}

void Recorder::release(Buffer *buffer) {
    std::lock_guard lock(mutex_);
    buffer->leased = false;
}

void Recorder::keep_slow(const Event &event) noexcept {
    std::lock_guard lock(mutex_);
    slow_[slow_count_ % kSlowCapacity] = event;
    ++slow_count_;
}

std::vector<Event> Recorder::snapshot() const {
    std::lock_guard lock(mutex_);
    std::vector<Event> out;
    for (const auto &b : buffers_) {
        const std::uint64_t head = b->head.load(std::memory_order_acquire);
        const std::uint64_t first =
            std::max(b->cleared.load(std::memory_order_relaxed), head > kCapacity ? head - kCapacity : 0);
        const std::size_t begin = out.size();
        for (std::uint64_t i = first; i < head; ++i) {
            const Slot &s = b->entries[i & (kCapacity - 1)];
            const std::uint64_t meta = s.meta.load(std::memory_order_relaxed);
            const auto thread = static_cast<std::uint16_t>((meta >> 16) & 1 ? 0x8000 | (meta & 0xff00) >> 1 | b->index : b->index);
            out.push_back({s.start.load(std::memory_order_relaxed), s.duration.load(std::memory_order_relaxed),
                           static_cast<std::uint32_t>(meta >> 32), thread,
                           static_cast<Subsystem>((meta >> 8) & 0xff), static_cast<Result>(meta & 0xff)});
        }
        // Drop slots the owner may have overwritten while they were being copied.
        std::atomic_thread_fence(std::memory_order_acquire);
        const std::uint64_t writing = b->writing.load(std::memory_order_relaxed);
        const std::uint64_t oldest_safe = writing > kCapacity ? writing - kCapacity : 0;
        if (oldest_safe > first) {
            const auto drop = static_cast<std::ptrdiff_t>(std::min(oldest_safe - first, head - first));
            out.erase(out.begin() + static_cast<std::ptrdiff_t>(begin),
                      out.begin() + static_cast<std::ptrdiff_t>(begin) + drop);
        }
    }
    const auto same = [](const Event &a, const Event &b) {
        return a.start_ns == b.start_ns && a.duration_ns == b.duration_ns && a.thread == b.thread &&
               a.subsystem == b.subsystem && a.feature == b.feature;
    };
    for (std::uint64_t i = slow_count_ > kSlowCapacity ? slow_count_ - kSlowCapacity : 0; i < slow_count_; ++i) {
        const Event &slow = slow_[i % kSlowCapacity];
        if (std::none_of(out.begin(), out.end(), [&](const Event &e) { return same(e, slow); })) out.push_back(slow);
    }
    std::sort(out.begin(), out.end(), [](const Event &a, const Event &b) { return a.start_ns < b.start_ns; });
    return out;
}

void Recorder::clear() {
    std::lock_guard lock(mutex_);
    for (auto &b : buffers_) b->cleared.store(b->head.load(std::memory_order_acquire), std::memory_order_relaxed);
    slow_count_ = 0;
    lost_.store(0, std::memory_order_relaxed);
}

std::size_t Recorder::memory_bytes() const {
    std::lock_guard lock(mutex_);
    return sizeof(Recorder) + buffers_.size() * sizeof(Buffer);
}

std::string to_trace_json(const std::vector<Event> &events) {
    std::string out = "{\"traceEvents\":[";
    const std::uint64_t origin = events.empty() ? 0 : events.front().start_ns;
    bool first = true;
    for (const Event &e : events) {
        const std::string_view name = kSubsystemNames[static_cast<std::size_t>(e.subsystem)];
        char line[256];
        std::snprintf(line, sizeof line,
                      "%s\n{\"name\":\"%.*s\",\"ph\":\"X\",\"pid\":1,\"tid\":%u,\"ts\":%.3f,\"dur\":%.3f,"
                      "\"args\":{\"feature\":%u,\"result\":%u}}",
                      first ? "" : ",", static_cast<int>(name.size()), name.data(), unsigned{e.thread},
                      static_cast<double>(e.start_ns - origin) / 1e3, static_cast<double>(e.duration_ns) / 1e3,
                      unsigned{e.feature}, static_cast<unsigned>(e.result));
        out += line;
        first = false;
    }
    return out + "\n]}\n";
}

} // namespace cad::perf
