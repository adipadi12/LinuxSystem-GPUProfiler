#include "pulse/export.hpp"

#include <algorithm>
#include <iomanip>
#include <locale>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace pulse {
namespace {

constexpr double mib = 1024.0 * 1024;

void csv_field(std::ostream& output, std::string_view text) {
    if (text.find_first_of(",\"\r\n") == std::string_view::npos) {
        output << text;
        return;
    }
    output.put('"');
    for (const char character : text) {
        if (character == '"') {
            output.put('"');
        }
        output.put(character);
    }
    output.put('"');
}

class SampleRows {
public:
    SampleRows(std::ostream& output, const Snapshot& sample) : output_(output) {
        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(sample.timestamp.time_since_epoch());
        prefix_ = std::to_string(time.count()) + ',' + std::to_string(sample.sequence) + ',';
        output_.imbue(std::locale::classic());
        output_ << std::setprecision(12);
    }

    template <typename Value>
    void add(std::string_view category, std::string_view entity, std::string_view metric,
             const Value& value, std::string_view unit) {
        output_ << prefix_ << category << ',';
        csv_field(output_, entity);
        output_ << ',' << metric << ',';
        output_ << value << ',' << unit << '\n';
    }

    template <typename Value>
    void add(std::string_view category, std::string_view entity, std::string_view metric,
             const std::optional<Value>& value, std::string_view unit) {
        if (value) {
            add(category, entity, metric, *value, unit);
        }
    }

private:
    std::ostream& output_;
    std::string prefix_;
};

void cpu_rows(SampleRows& rows, std::string_view id, const std::optional<CpuUsage>& cpu) {
    if (!cpu) {
        return;
    }
    rows.add("cpu", id, "busy", cpu->busy, "percent");
    rows.add("cpu", id, "user", cpu->user, "percent");
    rows.add("cpu", id, "system", cpu->system, "percent");
    rows.add("cpu", id, "idle", cpu->idle, "percent");
    rows.add("cpu", id, "iowait", cpu->io_wait, "percent");
    rows.add("cpu", id, "steal", cpu->steal, "percent");
}

void ensure_written(std::ostream& output) {
    output.flush();
    if (!output) {
        throw std::runtime_error("Could not write performance output");
    }
}

} // namespace

CsvWriter::CsvWriter(std::ostream& output, bool per_process) : output_(output), per_process_(per_process) {
    output_ << "timestamp_unix_ms,sequence,category,entity,metric,value,unit\n";
    ensure_written(output_);
}

void CsvWriter::write(const Snapshot& sample) {
    SampleRows rows(output_, sample);
    rows.add("system", "all", "collection_time", sample.collection_time.count(), "us");
    rows.add("system", "all", "visible_processes", sample.processes.size(), "count");
    cpu_rows(rows, "all", sample.cpu.total);
    if (sample.cpu.load) {
        rows.add("cpu", "all", "load_1m", (*sample.cpu.load)[0], "load");
        rows.add("cpu", "all", "load_5m", (*sample.cpu.load)[1], "load");
        rows.add("cpu", "all", "load_15m", (*sample.cpu.load)[2], "load");
    }
    for (const auto& core : sample.cpu.cores) {
        const auto id = std::to_string(core.id);
        cpu_rows(rows, id, core.usage);
        rows.add("cpu", id, "frequency", core.frequency_mhz, "MHz");
    }
    if (const auto& memory = sample.memory) {
        rows.add("memory", "ram", "total", memory->total, "bytes");
        rows.add("memory", "ram", "used", memory->used, "bytes");
        rows.add("memory", "ram", "available", memory->available, "bytes");
        rows.add("memory", "ram", "cache", memory->cache, "bytes");
        rows.add("memory", "ram", "buffers", memory->buffers, "bytes");
        rows.add("memory", "swap", "total", memory->swap_total, "bytes");
        rows.add("memory", "swap", "used", memory->swap_used, "bytes");
    }
    for (const auto& disk : sample.disk.devices) {
        rows.add("disk", disk.name, "reads_completed", disk.counters.reads, "count");
        rows.add("disk", disk.name, "writes_completed", disk.counters.writes, "count");
        rows.add("disk", disk.name, "in_flight", disk.counters.in_flight, "count");
        if (disk.rate) {
            rows.add("disk", disk.name, "read_rate", disk.rate->read_bytes_s, "bytes/s");
            rows.add("disk", disk.name, "write_rate", disk.rate->write_bytes_s, "bytes/s");
            rows.add("disk", disk.name, "busy", disk.rate->active_percent, "percent");
        }
    }
    for (const auto& fs : sample.disk.filesystems) {
        rows.add("filesystem", fs.mount, "total", fs.total, "bytes");
        rows.add("filesystem", fs.mount, "used", fs.used, "bytes");
        rows.add("filesystem", fs.mount, "available", fs.available, "bytes");
    }
    for (const auto& network : sample.network) {
        rows.add("network", network.name, "received", network.counters.received, "bytes");
        rows.add("network", network.name, "transmitted", network.counters.transmitted, "bytes");
        if (network.rate) {
            rows.add("network", network.name, "download_rate", network.rate->download_bytes_s, "bytes/s");
            rows.add("network", network.name, "upload_rate", network.rate->upload_bytes_s, "bytes/s");
        }
    }
    for (const auto& gpu : sample.gpu.devices) {
        const auto id = std::to_string(gpu.index) + ':' + gpu.name;
        rows.add("gpu", id, "busy", gpu.utilization, "percent");
        rows.add("gpu", id, "temperature", gpu.temperature_c, "C");
        rows.add("gpu", id, "power", gpu.power_watts, "W");
        rows.add("gpu", id, "fan", gpu.fan_percent, "percent");
        rows.add("gpu", id, "graphics_clock", gpu.graphics_mhz, "MHz");
        rows.add("gpu", id, "memory_clock", gpu.memory_mhz, "MHz");
        if (gpu.memory) {
            rows.add("gpu", id, "vram_used", gpu.memory->used, "bytes");
            rows.add("gpu", id, "vram_total", gpu.memory->total, "bytes");
            rows.add("gpu", id, "vram_reserved", gpu.memory->reserved, "bytes");
        }
        if (gpu.processes) {
            rows.add("gpu", id, "processes", gpu.processes->size(), "count");
            if (per_process_) {
                for (const auto& process : *gpu.processes) {
                    const auto entity = id + ':' + std::to_string(process.pid);
                    rows.add("gpu_process", entity, "vram_used", process.memory_bytes, "bytes");
                    rows.add("gpu_process", entity, "compute", process.compute, "bool");
                    rows.add("gpu_process", entity, "graphics", process.graphics, "bool");
                }
            }
        }
    }
    if (per_process_) {
        for (const auto& process : sample.processes) {
            const auto id = std::to_string(process.pid) + ':' + std::to_string(process.start_ticks) + ':' + process.name;
            rows.add("process", id, "cpu", process.cpu_percent, "percent");
            rows.add("process", id, "resident", process.resident_bytes, "bytes");
            rows.add("process", id, "threads", process.threads, "count");
            rows.add("process", id, "state", process.state, "code");
        }
    }
    ensure_written(output_);
}

void Statistics::observe(double value) {
    if (count == 0) {
        minimum = maximum = value;
    }
    ++count;
    minimum = std::min(minimum, value);
    maximum = std::max(maximum, value);
    average += (value - average) / count;
}

void Summary::observe(const Snapshot& sample) {
    if (samples_ == 0) {
        first_ = sample.sampled_at;
    }
    ++samples_;
    last_ = sample.sampled_at;
    if (sample.cpu.total) {
        metrics_[cpu_busy].observe(sample.cpu.total->busy);
    }
    if (sample.memory) {
        metrics_[ram_used].observe(sample.memory->used / mib);
        if (sample.memory->swap_total != 0) {
            metrics_[swap_used].observe(sample.memory->swap_used / mib);
        }
    }
    metrics_[process_count].observe(static_cast<double>(sample.processes.size()));
    metrics_[collection_ms].observe(sample.collection_time.count() / 1000.0);
    if (!sample.gpu.devices.empty()) {
        const auto& gpu = sample.gpu.devices.front();
        if (gpu.utilization) metrics_[gpu_busy].observe(*gpu.utilization);
        if (gpu.memory) metrics_[vram_used].observe(gpu.memory->used / mib);
        if (gpu.temperature_c) metrics_[gpu_temperature].observe(*gpu.temperature_c);
        if (gpu.power_watts) metrics_[gpu_power].observe(*gpu.power_watts);
        if (gpu.graphics_mhz) metrics_[gpu_clock].observe(*gpu.graphics_mhz);
    }
    std::optional<DiskRate> disk;
    for (const auto& device : sample.disk.devices) {
        if (device.rate) {
            const auto before = disk.value_or(DiskRate{});
            disk = DiskRate{std::max(before.read_bytes_s, device.rate->read_bytes_s),
                            std::max(before.write_bytes_s, device.rate->write_bytes_s),
                            std::max(before.active_percent, device.rate->active_percent)};
        }
    }
    if (disk) {
        metrics_[disk_read].observe(disk->read_bytes_s / mib);
        metrics_[disk_write].observe(disk->write_bytes_s / mib);
        metrics_[disk_busy].observe(disk->active_percent);
    }
    std::optional<NetworkRate> network;
    for (const auto& interface : sample.network) {
        if (interface.name != "lo" && interface.rate) {
            const auto before = network.value_or(NetworkRate{});
            network = NetworkRate{std::max(before.download_bytes_s, interface.rate->download_bytes_s),
                                  std::max(before.upload_bytes_s, interface.rate->upload_bytes_s)};
        }
    }
    if (network) {
        metrics_[net_download].observe(network->download_bytes_s / mib);
        metrics_[net_upload].observe(network->upload_bytes_s / mib);
    }
}

void Summary::write_markdown(std::ostream& output) const {
    constexpr std::string_view labels[]{
        "CPU busy (%)", "RAM used (MiB)", "Swap used (MiB)", "Visible processes", "Collection latency (ms)",
        "First GPU busy (%)", "First GPU VRAM used (MiB)", "First GPU temperature (°C)",
        "First GPU power (W)", "First GPU graphics clock (MHz)", "Fastest disk read (MiB/s)",
        "Fastest disk write (MiB/s)", "Busiest disk (%)", "Fastest interface download (MiB/s)",
        "Fastest interface upload (MiB/s)",
    };
    static_assert(std::size(labels) == metric_count);
    const auto span = samples_ ? std::chrono::duration<double>(last_ - first_).count() : 0.0;
    std::ostringstream report;
    report.imbue(std::locale::classic());
    report << "# Pulse performance report\n\n"
           << samples_ << " samples spanning " << std::fixed << std::setprecision(3) << span << " s.\n\n"
           << "| Metric | Readings | Min | Mean | Max |\n| --- | ---: | ---: | ---: | ---: |\n";
    for (std::size_t index = 0; index < metrics_.size(); ++index) {
        const auto& stats = metrics_[index];
        report << "| " << labels[index] << " | " << stats.count << " | ";
        if (stats.count) {
            report << stats.minimum << " | " << stats.average << " | " << stats.maximum << " |\n";
        } else {
            report << "— | — | — |\n";
        }
    }
    report << "\nAverages are per valid reading. Disk and network rows use each sample's highest device or interface "
              "value. Network summary rows exclude loopback.\n";
    output << report.str();
    ensure_written(output);
}

void write_headless_line(std::ostream& output, const Snapshot& sample) {
    std::ostringstream line;
    line.imbue(std::locale::classic());
    line << std::fixed << std::setprecision(1) << '#' << sample.sequence << " CPU ";
    if (sample.cpu.total) line << sample.cpu.total->busy << '%';
    else line << "—";
    line << "  RAM ";
    if (sample.memory) line << sample.memory->used / mib << '/' << sample.memory->total / mib << " MiB";
    else line << "—";
    line << "  GPU ";
    if (!sample.gpu.devices.empty() && sample.gpu.devices.front().utilization) {
        line << *sample.gpu.devices.front().utilization << '%';
    } else {
        line << "—";
    }
    line << "  processes " << sample.processes.size() << "  collect " << sample.collection_time.count() / 1000.0
         << " ms\n";
    output << line.str();
    ensure_written(output);
}

} // namespace pulse
