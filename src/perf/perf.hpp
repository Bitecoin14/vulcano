// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Always-on performance recorder (feature PF-01, measured in prototype S4).
//
// Every thread writes to its own fixed-size ring buffer: no locks and no allocation while recording.
// Slots are relaxed atomics, so a snapshot can be taken while other threads keep recording.
// Zones are meant for whole operations (a fillet, a view, a save), never for inner loops.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cad::perf {

enum class Subsystem : std::uint8_t {
    Interface, Commands, SketchSolver, Boolean, Fillet, Geometry, Naming, Meshing,
    Rendering, ImportExport, Assembly, DrawingView, Standards, AiServer, Saving, Checking, Count
};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(Subsystem::Count)> kSubsystemNames{
    "Interface", "Commands", "Sketch solver", "Booleans", "Fillets", "Other geometry", "Naming", "Meshing",
    "Rendering", "Import/export", "Assembly solver", "Drawing views", "Standards checks", "AI server", "File saving", "Checking results"};

enum class Result : std::uint8_t { Done, Failed, Cancelled, FromCache };

struct Event {
    std::uint64_t start_ns = 0;
    std::uint64_t duration_ns = 0;
    std::uint32_t feature = 0; // 0 = not tied to a feature
    std::uint16_t thread = 0;
    Subsystem subsystem = Subsystem::Interface;
    Result result = Result::Done;
};

inline std::uint64_t now_ns() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
}

class Recorder {
public:
    static constexpr std::size_t kCapacity = 4096;  // events per thread, must be a power of two
    static constexpr std::size_t kMaxThreads = 64;  // more threads than this are counted, not recorded
    static constexpr std::size_t kSlowCapacity = 256;
    static constexpr std::uint64_t kSlowNs = 1'000'000'000;

    static Recorder &instance() {
        static Recorder recorder;
        return recorder;
    }

    void set_enabled(bool on) noexcept { enabled_.store(on, std::memory_order_relaxed); }
    bool enabled() const noexcept { return enabled_.load(std::memory_order_relaxed); }

    void record(Subsystem subsystem, std::uint32_t feature, Result result, std::uint64_t start,
                std::uint64_t duration) noexcept {
        Lease &lease = thread_lease();
        if (!lease.buffer) {
            lost_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        Buffer &b = *lease.buffer;
        const std::uint64_t head = b.head.load(std::memory_order_relaxed);
        Slot &slot = b.slots[head & (kCapacity - 1)];
        // Publish "being written" first, so a concurrent snapshot can discard a half-written slot.
        b.writing.store(head + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        slot.start.store(start, std::memory_order_relaxed);
        slot.duration.store(duration, std::memory_order_relaxed);
        slot.meta.store((std::uint64_t{feature} << 32) | (std::uint64_t{static_cast<std::uint8_t>(subsystem)} << 8) |
                            static_cast<std::uint8_t>(result),
                        std::memory_order_relaxed);
        b.head.store(head + 1, std::memory_order_release);
        if (duration >= kSlowNs) keep_slow({start, duration, feature, b.index, subsystem, result});
    }

    // Everything still held in the buffers, oldest first, plus slow operations that were overwritten.
    std::vector<Event> snapshot() const;
    void clear();

    std::uint64_t lost() const noexcept { return lost_.load(std::memory_order_relaxed); }
    std::size_t memory_bytes() const;

private:
    struct Slot {
        std::atomic<std::uint64_t> start{0}, duration{0}, meta{0};
    };
    struct Buffer {
        alignas(64) std::atomic<std::uint64_t> head{0};
        std::atomic<std::uint64_t> writing{0};
        std::atomic<std::uint64_t> cleared{0};
        std::uint16_t index = 0;
        bool leased = false; // guarded by mutex_
        std::array<Slot, kCapacity> slots;
    };
    // Returns the buffer to the pool when its thread ends, so short-lived threads do not use up memory.
    struct Lease {
        Buffer *buffer = nullptr;
        Lease() : buffer(Recorder::instance().acquire()) {}
        ~Lease() {
            if (buffer) Recorder::instance().release(buffer);
        }
    };

    static Lease &thread_lease() {
        thread_local Lease lease;
        return lease;
    }
    Buffer *acquire();
    void release(Buffer *buffer);
    void keep_slow(const Event &event) noexcept;

    std::atomic<bool> enabled_{true};
    std::atomic<std::uint64_t> lost_{0};
    mutable std::mutex mutex_; // only for starting/ending threads, slow events and snapshots
    std::vector<std::unique_ptr<Buffer>> buffers_;
    std::array<Event, kSlowCapacity> slow_{};
    std::uint64_t slow_count_ = 0;
};

// Marks one operation: `perf::Zone zone(perf::Subsystem::Fillet, feature_id);`
class Zone {
public:
    explicit Zone(Subsystem subsystem, std::uint32_t feature = 0) noexcept
        : start_(Recorder::instance().enabled() ? now_ns() : 0), feature_(feature ? feature : current_), outer_(current_), subsystem_(subsystem) {
        current_ = feature_;
    }
    ~Zone() {
        current_ = outer_;
        if (start_) Recorder::instance().record(subsystem_, feature_, result_, start_, now_ns() - start_);
    }
    Zone(const Zone &) = delete;
    Zone &operator=(const Zone &) = delete;
    void set_result(Result result) noexcept { result_ = result; }

private:
    // Work inside a feature counts for that feature, without passing its number through every function.
    static inline thread_local std::uint32_t current_ = 0;
    std::uint64_t start_;
    std::uint32_t feature_, outer_;
    Subsystem subsystem_;
    Result result_ = Result::Done;
};

// Opens in Perfetto (ui.perfetto.dev) or any viewer of Chrome trace files.
std::string to_trace_json(const std::vector<Event> &events);

} // namespace cad::perf
