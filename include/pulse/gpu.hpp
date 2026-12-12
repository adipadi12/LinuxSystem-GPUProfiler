#pragma once

#include "pulse/collector.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pulse {

struct GpuMemory {
    std::uint64_t used, total;
    std::optional<std::uint64_t> reserved;
};

struct GpuProcess {
    unsigned pid;
    std::optional<std::uint64_t> memory_bytes;
    bool compute, graphics;
};

struct GpuDevice {
    unsigned index;
    std::string name;
    std::optional<unsigned> utilization, temperature_c, graphics_mhz, memory_mhz, fan_percent;
    std::optional<double> power_watts;
    std::optional<GpuMemory> memory;
    std::optional<std::vector<GpuProcess>> processes;
};

struct GpuSample {
    std::string status;
    std::vector<GpuDevice> devices;
};

using GpuCollector = Collector<GpuSample>;
std::unique_ptr<GpuCollector> make_nvml_collector(const char* library = "libnvidia-ml.so.1");

} // namespace pulse
