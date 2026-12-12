#include "pulse/process.hpp"

#include <array>
#include <cerrno>
#include <charconv>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <unistd.h>
#include <utility>

namespace pulse {
namespace {

std::optional<int> parse_pid(std::string_view text) {
    int pid{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), pid);
    if (error != std::errc{} || end != text.data() + text.size() || pid <= 0) {
        return std::nullopt;
    }
    return pid;
}

std::string_view next_field(std::string_view& input) {
    const auto start = input.find_first_not_of(" \t\r\n");
    if (start == input.npos) {
        return {};
    }
    input.remove_prefix(start);
    const auto end = input.find_first_of(" \t\r\n");
    const auto result = input.substr(0, end);
    input.remove_prefix(result.size());
    return result;
}

class StatFile {
public:
    StatFile(int proc_fd, const char* path) {
        do {
            fd_ = openat(proc_fd, path, O_RDONLY | O_CLOEXEC);
        } while (fd_ < 0 && errno == EINTR);
    }
    ~StatFile() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }
    StatFile(const StatFile&) = delete;
    StatFile& operator=(const StatFile&) = delete;

    std::optional<ProcessStat> read() const {
        if (fd_ < 0) {
            return std::nullopt;
        }
        // Linux emits a bounded comm field and 52 scalar fields per stat row.
        std::array<char, 4096> buffer;
        std::size_t used = 0;
        while (used < buffer.size()) {
            const auto size = ::read(fd_, buffer.data() + used, buffer.size() - used);
            if (size == 0) {
                return parse_process_stat({buffer.data(), used});
            }
            if (size > 0) {
                used += static_cast<std::size_t>(size);
            } else if (errno != EINTR) {
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

private:
    int fd_;
};

struct CloseDirectory {
    void operator()(DIR* directory) const { closedir(directory); }
};

} // namespace

std::optional<ProcessStat> parse_process_stat(std::string_view text) {
    const auto open = text.find(" (");
    const auto close = text.rfind(')');
    if (open == text.npos || close == text.npos || close < open + 2) {
        return std::nullopt;
    }
    const auto pid = parse_pid(text.substr(0, open));
    if (!pid) {
        return std::nullopt;
    }
    ProcessStat result{};
    result.pid = *pid;
    result.name = text.substr(open + 2, close - open - 2);
    auto fields = text.substr(close + 1);
    const auto state = next_field(fields);
    if (state.size() != 1) {
        return std::nullopt;
    }
    result.state = state.front();
    for (int field = 4; field <= 24; ++field) {
        const auto value = next_field(fields);
        if (value.empty()) {
            return std::nullopt;
        }
        if (field != 14 && field != 15 && field != 20 && field != 22 && field != 24) {
            continue;
        }
        std::uint64_t number{};
        if (field == 24 && value.starts_with('-')) {
            std::int64_t pages = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), pages);
            if (error != std::errc{} || end != value.data() + value.size()) {
                return std::nullopt;
            }
        } else {
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
            if (error != std::errc{} || end != value.data() + value.size()) {
                return std::nullopt;
            }
        }
        switch (field) {
        case 14:
            result.ticks = number;
            break;
        case 15:
            if (number > std::numeric_limits<std::uint64_t>::max() - result.ticks) {
                return std::nullopt;
            }
            result.ticks += number;
            break;
        case 20:
            result.threads = number;
            break;
        case 22:
            result.start_ticks = number;
            break;
        case 24:
            result.resident_pages = number;
            break;
        }
    }
    return result;
}

std::optional<double> process_cpu(int pid, std::uint64_t start, std::uint64_t ticks,
                                  const ProcessStat& current, double elapsed_seconds, long ticks_per_second) {
    if (pid != current.pid || start != current.start_ticks || current.ticks < ticks ||
        elapsed_seconds <= 0 || ticks_per_second <= 0) {
        return std::nullopt;
    }
    return 100.0 * (current.ticks - ticks) / (elapsed_seconds * ticks_per_second);
}

ProcessCollector::ProcessCollector(LinuxPaths paths)
    : paths_(std::move(paths)), ticks_per_second_(sysconf(_SC_CLK_TCK)), page_size_(sysconf(_SC_PAGESIZE)) {}

std::vector<ProcessSample> ProcessCollector::collect() {
    const auto now = std::chrono::steady_clock::now();
    const double elapsed = previous_time_ ? std::chrono::duration<double>(now - *previous_time_).count() : 0.0;
    std::unordered_map<int, Baseline> current;
    current.reserve(previous_.size());
    std::vector<ProcessSample> result;
    result.reserve(previous_.size());
    const std::unique_ptr<DIR, CloseDirectory> directory(opendir(paths_.proc.c_str()));
    if (!directory) {
        previous_.clear();
        previous_time_.reset();
        return result;
    }
    const auto proc_fd = dirfd(directory.get());
    while (const auto* entry = readdir(directory.get())) {
        const auto pid = parse_pid(entry->d_name);
        if (!pid) {
            continue;
        }
        const auto path = std::string(entry->d_name) + "/stat";
        auto stat = StatFile(proc_fd, path.c_str()).read();
        if (!stat || stat->pid != *pid) {
            continue;
        }
        std::optional<double> cpu;
        if (const auto before = previous_.find(*pid); before != previous_.end()) {
            cpu = process_cpu(*pid, before->second.start, before->second.ticks, *stat, elapsed, ticks_per_second_);
        }
        std::optional<std::uint64_t> rss;
        if (page_size_ > 0 && stat->resident_pages <= std::numeric_limits<std::uint64_t>::max() / page_size_) {
            rss = stat->resident_pages * page_size_;
        }
        result.push_back({*pid, std::move(stat->name), stat->state, stat->threads, rss, cpu, stat->start_ticks});
        current.emplace(*pid, Baseline{stat->start_ticks, stat->ticks});
    }
    previous_ = std::move(current);
    previous_time_ = now;
    return result;
}

} // namespace pulse
