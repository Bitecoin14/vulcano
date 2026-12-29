// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Starting another program with limits, and what this program itself uses. Needed because STEP files are read in vulcano-worker.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cad {

struct Limits {
    double seconds = 300;
    std::uint64_t memory = 4ull << 30; // bytes
    double idle = 20;                  // seconds without using the processor
};

enum class Ended { Normally, Crashed, TooSlow, Stuck, NotStarted };

// Runs another program and waits for it. It is stopped if it takes too long or does nothing, or if this program ends. No window appears.
struct ProcessResult {
    Ended ended = Ended::NotStarted;
    int code = -1;
};
ProcessResult run_process(const std::filesystem::path &program, const std::vector<std::string> &arguments, const Limits &limits);

// For the other program: limits its own memory, and turns off crash reports and dialogs.
void be_a_worker(std::uint64_t memory);

std::filesystem::path program_folder(); // where the running program lies
std::uint64_t peak_memory();             // of this process so far, in bytes
double process_age();                    // seconds since this process was started
std::uint64_t used_memory();             // of this process now, in bytes. 0 if the system doesn't say

} // namespace cad
