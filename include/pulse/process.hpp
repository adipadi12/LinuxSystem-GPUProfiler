#pragma once

#include "pulse/collector.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pulse {

struct ProcessStat {
    int pid;
    std::string name;
    char state;
    std::uint64_t threads;
    std::uint64_t ticks;
    std::uint64_t start_ticks;
    std::uint64_t resident_pages;
};

struct ProcessSample {
    int pid;
    std::string name;
    char state;
    std::uint64_t threads;
    std::optional<std::uint64_t> resident_bytes;
    std::optional<double> cpu_percent;
    std::uint64_t start_ticks;
};

std::optional<ProcessStat> parse_process_stat(std::string_view text);
std::optional<double> process_cpu(int pid, std::uint64_t start, std::uint64_t ticks,
                                  const ProcessStat& current, double elapsed_seconds, long ticks_per_second);

class ProcessCollector final : public Collector<std::vector<ProcessSample>> {
public:
    explicit ProcessCollector(LinuxPaths paths = {});
    std::vector<ProcessSample> collect() override;

private:
    struct Baseline {
        std::uint64_t start;
        std::uint64_t ticks;
    };
    LinuxPaths paths_;
    std::unordered_map<int, Baseline> previous_;
    std::optional<std::chrono::steady_clock::time_point> previous_time_;
    long ticks_per_second_;
    long page_size_;
};

} // namespace pulse
