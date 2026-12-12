#pragma once

#include "pulse/sampler.hpp"

#include <array>
#include <iosfwd>

namespace pulse {

class CsvWriter {
public:
    explicit CsvWriter(std::ostream& output, bool per_process = false);
    void write(const Snapshot& sample);

private:
    std::ostream& output_;
    bool per_process_;
};

struct Statistics {
    std::uint64_t count{};
    double minimum{};
    double average{};
    double maximum{};
    void observe(double value);
};

class Summary {
public:
    void observe(const Snapshot& sample);
    void write_markdown(std::ostream& output) const;
    std::uint64_t size() const { return samples_; }

private:
    enum Metric {
        cpu_busy, ram_used, swap_used, process_count, collection_ms,
        gpu_busy, vram_used, gpu_temperature, gpu_power, gpu_clock,
        disk_read, disk_write, disk_busy, net_download, net_upload, metric_count
    };
    std::array<Statistics, metric_count> metrics_{};
    std::uint64_t samples_{};
    SampleClock::time_point first_, last_;
};

void write_headless_line(std::ostream& output, const Snapshot& sample);

} // namespace pulse
