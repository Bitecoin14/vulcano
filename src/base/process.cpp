// SPDX-License-Identifier: LGPL-2.1-or-later
#include "process.hpp"

#include "files.hpp"

#ifdef _WIN32
#include <windows.h>
// after windows.h
#include <psapi.h>
#else
#include <chrono>
#include <csignal>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <time.h>
#include <unistd.h>
extern char **environ;
#endif

namespace cad {

#ifdef _WIN32
namespace {
struct Handle {
    HANDLE h = nullptr;
    ~Handle() {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};

// Windows passes one line of text, and every program splits it again. These are the rules of CommandLineToArgvW.
std::wstring quoted(const std::wstring &argument) {
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(2 * slashes, L'\\');
    return out + L"\"";
}
} // namespace

ProcessResult run_process(const std::filesystem::path &program, const std::vector<std::string> &arguments, const Limits &limits) {
    std::wstring line = quoted(program.wstring());
    for (const std::string &a : arguments) line += L" " + quoted(from_utf8(a).wstring());
    Handle job{CreateJobObjectW(nullptr, nullptr)};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    info.ProcessMemoryLimit = static_cast<SIZE_T>(limits.memory);
    if (!job.h || !SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &info, sizeof info)) return {};
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION made{};
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &start, &made)) return {};
    const Handle process{made.hProcess}, thread{made.hThread};
    if (!AssignProcessToJobObject(job.h, process.h)) {
        TerminateProcess(process.h, 1);
        return {};
    }
    ResumeThread(thread.h);
    // Waiting is counted in steps and not by the clock, so that a computer that sleeps meanwhile makes no difference.
    constexpr double step = 0.1;
    double waited = 0, idle = 0;
    for (std::uint64_t used = 0; WaitForSingleObject(process.h, static_cast<DWORD>(step * 1000)) != WAIT_OBJECT_0;) {
        FILETIME begin, end, kernel{}, user{};
        GetProcessTimes(process.h, &begin, &end, &kernel, &user);
        const auto number = [](const FILETIME &t) { return static_cast<std::uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
        const std::uint64_t now = number(kernel) + number(user);
        waited += step, idle = now == used ? idle + step : 0, used = now;
        if (waited < limits.seconds && idle < limits.idle) continue;
        TerminateJobObject(job.h, 1);
        WaitForSingleObject(process.h, 5000); // so that its files are free again
        return {waited < limits.seconds ? Ended::Stuck : Ended::TooSlow, -1};
    }
    DWORD code = 0;
    GetExitCodeProcess(process.h, &code);
    return {code < 256 ? Ended::Normally : Ended::Crashed, static_cast<int>(code)}; // crashes end with codes such as 0xC0000005
}

void be_a_worker(std::uint64_t) { SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX); } // the job limits the memory

std::filesystem::path program_folder() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return std::filesystem::path(path).parent_path();
}

std::uint64_t peak_memory() {
    PROCESS_MEMORY_COUNTERS m{};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) ? m.PeakWorkingSetSize : 0;
}

#else

ProcessResult run_process(const std::filesystem::path &program, const std::vector<std::string> &arguments, const Limits &limits) {
    std::vector<std::string> all{program.string()};
    all.insert(all.end(), arguments.begin(), arguments.end());
    std::vector<char *> argv;
    for (std::string &a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawn(&pid, program.c_str(), nullptr, nullptr, argv.data(), environ) != 0) return {};
    clockid_t clock{};
    const bool measured = clock_getcpuclockid(pid, &clock) == 0;
    // Waiting is counted in steps and not by the clock, so that a computer that sleeps meanwhile makes no difference.
    double waited = 0, idle = 0;
    timespec used{};
    for (auto pause = std::chrono::microseconds(500);; pause = std::min(pause * 2, std::chrono::microseconds(20000))) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) return {WIFEXITED(status) ? Ended::Normally : Ended::Crashed, WIFEXITED(status) ? WEXITSTATUS(status) : -1};
        timespec now{};
        const bool busy = !measured || clock_gettime(clock, &now) != 0 || now.tv_sec != used.tv_sec || now.tv_nsec != used.tv_nsec;
        const double step = std::chrono::duration<double>(pause).count();
        waited += step, idle = busy ? 0 : idle + step, used = now;
        if (waited >= limits.seconds || idle >= limits.idle) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return {waited < limits.seconds ? Ended::Stuck : Ended::TooSlow, -1};
        }
        std::this_thread::sleep_for(pause);
    }
}

void be_a_worker(std::uint64_t memory) {
    prctl(PR_SET_PDEATHSIG, SIGKILL); // ends with the program that started it
    const rlimit size{memory, memory}, none{0, 0};
    setrlimit(RLIMIT_AS, &size);
    setrlimit(RLIMIT_CORE, &none);
}

std::filesystem::path program_folder() {
    std::error_code error;
    return std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
}

std::uint64_t peak_memory() {
    rusage usage{};
    return getrusage(RUSAGE_SELF, &usage) == 0 ? static_cast<std::uint64_t>(usage.ru_maxrss) * 1024 : 0;
}

#endif

} // namespace cad
