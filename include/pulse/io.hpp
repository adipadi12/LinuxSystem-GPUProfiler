#pragma once

#include "pulse/collector.hpp"

#include <chrono>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pulse {

using SampleClock = std::chrono::steady_clock;

struct DiskCounters {
    unsigned major, minor;
    std::uint64_t reads, read_sectors, writes, write_sectors, in_flight, active_ms;
};

struct NetworkCounters {
    std::uint64_t received, transmitted;
    unsigned ifindex{};
};

struct DiskRate {
    double read_bytes_s, write_bytes_s, active_percent;
};

struct NetworkRate {
    double download_bytes_s, upload_bytes_s;
};

struct DiskDevice {
    std::string name;
    DiskCounters counters;
    std::optional<DiskRate> rate;
};

struct FilesystemUsage {
    std::string mount, source, type;
    std::uint64_t total, used, available;
};

struct DiskSample {
    std::vector<DiskDevice> devices;
    std::vector<FilesystemUsage> filesystems;
};

struct NetworkInterface {
    std::string name;
    NetworkCounters counters;
    std::optional<NetworkRate> rate;
};

using DiskStat = std::map<std::string, DiskCounters>;
using NetworkStat = std::map<std::string, NetworkCounters>;

DiskStat parse_diskstats(std::istream& input);
NetworkStat parse_netdev(std::istream& input);
std::optional<DiskRate> disk_rate(const DiskCounters& before, const DiskCounters& after, double seconds);
std::optional<NetworkRate> network_rate(const NetworkCounters& before, const NetworkCounters& after, double seconds);
std::string decode_mount_field(std::string_view field);

class DiskCollector final : public Collector<DiskSample> {
public:
    explicit DiskCollector(LinuxPaths paths = {});
    DiskSample collect() override;

private:
    LinuxPaths paths_;
    DiskStat previous_;
    std::optional<SampleClock::time_point> previous_time_;
    SampleClock::time_point next_filesystem_scan_{};
    std::vector<FilesystemUsage> filesystems_;
};

class NetworkCollector final : public Collector<std::vector<NetworkInterface>> {
public:
    explicit NetworkCollector(LinuxPaths paths = {});
    std::vector<NetworkInterface> collect() override;

private:
    LinuxPaths paths_;
    NetworkStat previous_;
    std::optional<SampleClock::time_point> previous_time_;
};

} // namespace pulse
