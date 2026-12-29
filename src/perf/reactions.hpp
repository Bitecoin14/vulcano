// SPDX-License-Identifier: LGPL-2.1-or-later
//
// How long the window takes to answer (feature PF-09): a table that counts, for each kind of action, how often the answer took how long.
// It has a fixed size, so it can count every movement of the mouse without growing.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cad::perf {

// From the mouse or the keyboard to the finished picture.
enum class Action : std::uint8_t {
    LightUp, Select, TurnView, MoveView, Zoom, OpenTool, Preview, Confirm, Cancel, UndoRedo, Change, NewPart, OpenFile, Save, Export, OpenHeatmaps, Count
};
inline constexpr std::array<std::string_view, static_cast<std::size_t>(Action::Count)> kActionNames{
    "Light up under the mouse", "Select", "Turn the view", "Move the view", "Zoom", "Open a tool", "Preview", "OK in a tool", "Cancel a tool", "Undo and redo", "Delete and other changes",
    "New part", "Open a file", "Save", "Export", "Open the heatmaps"};

// The columns of the table: below 1 ms, below 2 ms, ... and everything longer.
inline constexpr std::array<int, 9> kReactionLimits{1, 2, 5, 10, 16, 33, 50, 100, 200};
inline constexpr std::size_t kReactionColumns = kReactionLimits.size() + 1;

class Reactions {
public:
    static Reactions &instance() {
        static Reactions all;
        return all;
    }
    void count(Action action, std::uint64_t duration_ns) noexcept {
        std::size_t column = 0;
        while (column < kReactionLimits.size() && duration_ns >= static_cast<std::uint64_t>(kReactionLimits[column]) * 1'000'000) ++column;
        table_[static_cast<std::size_t>(action)][column].fetch_add(1, std::memory_order_relaxed);
    }
    std::uint32_t at(Action action, std::size_t column) const noexcept { return table_[static_cast<std::size_t>(action)][column].load(std::memory_order_relaxed); }
    std::uint32_t total(Action action) const noexcept {
        std::uint32_t sum = 0;
        for (std::size_t c = 0; c < kReactionColumns; ++c) sum += at(action, c);
        return sum;
    }
    void clear() noexcept {
        for (auto &row : table_)
            for (auto &cell : row) cell.store(0, std::memory_order_relaxed);
    }

private:
    std::array<std::array<std::atomic<std::uint32_t>, kReactionColumns>, static_cast<std::size_t>(Action::Count)> table_{};
};

} // namespace cad::perf
