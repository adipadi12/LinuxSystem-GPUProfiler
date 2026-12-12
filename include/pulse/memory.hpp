#pragma once

#include "pulse/collector.hpp"

#include <cstdint>
#include <istream>
#include <optional>

namespace pulse {

struct MemorySample {
    std::uint64_t total;
    std::uint64_t available;
    std::uint64_t used;
    std::uint64_t swap_total;
    std::uint64_t swap_used;
    std::uint64_t cache;
    std::uint64_t buffers;
};

std::optional<MemorySample> parse_meminfo(std::istream& input);

class MemoryCollector final : public Collector<std::optional<MemorySample>> {
public:
    explicit MemoryCollector(LinuxPaths paths = {});
    std::optional<MemorySample> collect() override;

private:
    LinuxPaths paths_;
};

} // namespace pulse
