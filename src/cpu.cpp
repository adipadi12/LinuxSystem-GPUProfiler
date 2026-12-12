#include "pulse/cpu.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <numeric>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace pulse {

CpuStat parse_cpu_stat(std::istream& input) {
    CpuStat result;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.starts_with("cpu")) {
            break;
        }
        std::istringstream fields(line);
        std::string label;
        fields >> label;
        int id = all_cpus;
        if (label != "cpu") {
            const std::string_view suffix(label.data() + 3, label.size() - 3);
            const auto [end, error] = std::from_chars(suffix.data(), suffix.data() + suffix.size(), id);
            if (error != std::errc{} || end != suffix.data() + suffix.size() || id < 0) {
                continue;
            }
        }
        CpuCounters counters{};
        std::size_t index = 0;
        for (std::string field; index < counters.size() && fields >> field; ++index) {
            const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), counters[index]);
            if (error != std::errc{} || end != field.data() + field.size()) {
                index = 0;
                break;
            }
        }
        if (index >= 4) {
            result.emplace(id, counters);
        }
    }
    return result;
}

std::optional<std::array<double, 3>> parse_load(std::istream& input) {
    std::array<double, 3> averages{};
    if (input >> averages[0] >> averages[1] >> averages[2]) {
        return averages;
    }
    return std::nullopt;
}

std::optional<CpuUsage> cpu_usage(const CpuCounters& before, const CpuCounters& after) {
    CpuCounters delta{};
    for (std::size_t index = 0; index < delta.size(); ++index) {
        if (after[index] < before[index]) {
            return std::nullopt;
        }
        delta[index] = after[index] - before[index];
    }
    const double total = std::accumulate(delta.begin(), delta.end(), 0.0);
    if (total == 0.0) {
        return std::nullopt;
    }
    const double scale = 100.0 / total;
    const double idle = static_cast<double>(delta[3]);
    const double wait = static_cast<double>(delta[4]);
    return CpuUsage{(total - idle - wait) * scale, (double(delta[0]) + delta[1]) * scale,
                    (double(delta[2]) + delta[5] + delta[6]) * scale, idle * scale, wait * scale,
                    delta[7] * scale};
}

CpuCollector::CpuCollector(LinuxPaths paths) : paths_(std::move(paths)) {}

CpuSample CpuCollector::collect() {
    std::ifstream stat(paths_.proc / "stat");
    auto current = parse_cpu_stat(stat);
    std::ifstream load(paths_.proc / "loadavg");
    CpuSample sample;
    sample.load = parse_load(load);
    const bool same_topology = std::ranges::equal(previous_, current, [](const auto& old_cpu, const auto& new_cpu) {
        return old_cpu.first == new_cpu.first;
    });
    for (const auto& [id, counters] : current) {
        std::optional<CpuUsage> usage;
        if (const auto before = previous_.find(id); before != previous_.end() && (id != all_cpus || same_topology)) {
            usage = cpu_usage(before->second, counters);
        }
        if (id == all_cpus) {
            sample.total = usage;
            continue;
        }
        std::ifstream frequency(paths_.sys / "devices/system/cpu" / ("cpu" + std::to_string(id))
                                / "cpufreq/scaling_cur_freq");
        std::optional<double> mhz;
        if (std::uint64_t khz{}; frequency >> khz && khz > 0) {
            mhz = double(khz) / 1000.0;
        }
        sample.cores.push_back({id, usage, mhz});
    }
    previous_ = std::move(current);
    return sample;
}

} // namespace pulse
