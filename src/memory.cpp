#include "pulse/memory.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <utility>

namespace pulse {

std::optional<MemorySample> parse_meminfo(std::istream& input) {
    std::map<std::string, std::uint64_t, std::less<>> values;
    for (std::string line; std::getline(input, line);) {
        std::istringstream fields(line);
        std::string key, unit;
        std::uint64_t value{};
        if (fields >> key >> value >> unit && unit == "kB" &&
            value <= std::numeric_limits<std::uint64_t>::max() / 1024) {
            values.emplace(std::move(key), value * 1024);
        }
    }
    if (!values.contains("MemTotal:") || !values.contains("MemAvailable:")) {
        return std::nullopt;
    }
    const auto total = values["MemTotal:"];
    const auto available = std::min(total, values["MemAvailable:"]);
    const auto swap = values["SwapTotal:"];
    return MemorySample{total, available, total - available, swap,
                        swap - std::min(swap, values["SwapFree:"]),
                        values["Cached:"] + values["SReclaimable:"], values["Buffers:"]};
}

MemoryCollector::MemoryCollector(LinuxPaths paths) : paths_(std::move(paths)) {}

std::optional<MemorySample> MemoryCollector::collect() {
    std::ifstream input(paths_.proc / "meminfo");
    return parse_meminfo(input);
}

} // namespace pulse
