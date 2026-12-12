#pragma once

#include "pulse/collector.hpp"

#include <array>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <vector>

namespace pulse {

using CpuCounters = std::array<std::uint64_t, 8>;
using CpuStat = std::map<int, CpuCounters>;
inline constexpr int all_cpus = -1;

struct CpuUsage {
    double busy;
    double user;
    double system;
    double idle;
    double io_wait;
    double steal;
};

struct CpuCore {
    int id;
    std::optional<CpuUsage> usage;
    std::optional<double> frequency_mhz;
};

struct CpuSample {
    std::optional<CpuUsage> total;
    std::optional<std::array<double, 3>> load;
    std::vector<CpuCore> cores;
};

CpuStat parse_cpu_stat(std::istream& input);
std::optional<std::array<double, 3>> parse_load(std::istream& input);
std::optional<CpuUsage> cpu_usage(const CpuCounters& before, const CpuCounters& after);

class CpuCollector final : public Collector<CpuSample> {
public:
    explicit CpuCollector(LinuxPaths paths = {});
    CpuSample collect() override;

private:
    LinuxPaths paths_;
    CpuStat previous_;
};

} // namespace pulse
