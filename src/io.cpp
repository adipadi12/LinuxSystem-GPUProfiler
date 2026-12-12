#include "pulse/io.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>
#include <sys/statvfs.h>
#include <utility>

namespace pulse {
namespace {

double elapsed(SampleClock::time_point now, std::optional<SampleClock::time_point> before) {
    return before ? std::chrono::duration<double>(now - *before).count() : 0.0;
}

std::vector<FilesystemUsage> mounted_filesystems(const LinuxPaths& paths) {
    std::ifstream input(paths.proc / "self/mountinfo");
    std::vector<FilesystemUsage> result;
    for (std::string line; std::getline(input, line);) {
        const auto separator = line.find(" - ");
        if (separator == std::string::npos) {
            continue;
        }
        std::istringstream mount_fields(line.substr(0, separator));
        std::istringstream fs_fields(line.substr(separator + 3));
        std::string id, parent, device, root, mount, type, source;
        if (!(mount_fields >> id >> parent >> device >> root >> mount) || !(fs_fields >> type >> source)) {
            continue;
        }
        source = decode_mount_field(source);
        if (!source.starts_with("/dev/") && type != "overlay" && type != "zfs") {
            continue;
        }
        mount = decode_mount_field(mount);
        struct statvfs stats {};
        if (statvfs(mount.c_str(), &stats) != 0 || stats.f_blocks == 0) {
            continue;
        }
        const std::uint64_t block_size = stats.f_frsize;
        result.push_back({std::move(mount), std::move(source), std::move(type), stats.f_blocks * block_size,
                          (stats.f_blocks - std::min(stats.f_bfree, stats.f_blocks)) * block_size,
                          stats.f_bavail * block_size});
    }
    return result;
}

} // namespace

std::string decode_mount_field(std::string_view field) {
    std::string result;
    for (std::size_t index = 0; index < field.size(); ++index) {
        if (field[index] == '\\' && index + 3 < field.size()) {
            const auto digits = field.substr(index + 1, 3);
            if (digits[0] >= '0' && digits[0] <= '3' &&
                std::ranges::all_of(digits, [](char digit) { return digit >= '0' && digit <= '7'; })) {
                const int value = (digits[0] - '0') * 64 + (digits[1] - '0') * 8 + digits[2] - '0';
                result += static_cast<char>(value);
                index += 3;
                continue;
            }
        }
        result += field[index];
    }
    return result;
}

DiskStat parse_diskstats(std::istream& input) {
    DiskStat result;
    for (std::string line; std::getline(input, line);) {
        std::istringstream fields(line);
        DiskCounters row{};
        std::string name;
        std::uint64_t merged{}, operation_ms{};
        if (fields >> row.major >> row.minor >> name >> row.reads >> merged >> row.read_sectors >> operation_ms
                   >> row.writes >> merged >> row.write_sectors >> operation_ms >> row.in_flight >> row.active_ms) {
            result.emplace(std::move(name), row);
        }
    }
    return result;
}

NetworkStat parse_netdev(std::istream& input) {
    NetworkStat result;
    for (std::string line; std::getline(input, line);) {
        const auto colon = line.rfind(':');
        if (colon == std::string::npos) {
            continue;
        }
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || first >= colon) {
            continue;
        }
        std::istringstream fields(line.substr(colon + 1));
        NetworkCounters row{};
        std::uint64_t packets, errors, drops, fifo, frame, compressed, multicast;
        if (fields >> row.received >> packets >> errors >> drops >> fifo >> frame >> compressed >> multicast
                   >> row.transmitted) {
            result.emplace(line.substr(first, colon - first), row);
        }
    }
    return result;
}

std::optional<DiskRate> disk_rate(const DiskCounters& before, const DiskCounters& after, double seconds) {
    if (seconds <= 0 || before.major != after.major || before.minor != after.minor ||
        after.read_sectors < before.read_sectors || after.write_sectors < before.write_sectors ||
        after.active_ms < before.active_ms) {
        return std::nullopt;
    }
    return DiskRate{512.0 * (after.read_sectors - before.read_sectors) / seconds,
                    512.0 * (after.write_sectors - before.write_sectors) / seconds,
                    std::min(100.0, (after.active_ms - before.active_ms) / (10.0 * seconds))};
}

std::optional<NetworkRate> network_rate(const NetworkCounters& before, const NetworkCounters& after, double seconds) {
    if (seconds <= 0 || before.ifindex != after.ifindex ||
        after.received < before.received || after.transmitted < before.transmitted) {
        return std::nullopt;
    }
    return NetworkRate{(after.received - before.received) / seconds,
                       (after.transmitted - before.transmitted) / seconds};
}

DiskCollector::DiskCollector(LinuxPaths paths) : paths_(std::move(paths)) {}

DiskSample DiskCollector::collect() {
    const auto now = SampleClock::now();
    std::ifstream input(paths_.proc / "diskstats");
    auto rows = parse_diskstats(input);
    DiskSample sample;
    for (const auto& [name, counters] : rows) {
        std::error_code error;
        if (!std::filesystem::exists(paths_.sys / "block" / name, error)) {
            continue;
        }
        std::optional<DiskRate> rate;
        if (const auto before = previous_.find(name); before != previous_.end()) {
            rate = disk_rate(before->second, counters, elapsed(now, previous_time_));
        }
        sample.devices.push_back({name, counters, rate});
    }
    if (now >= next_filesystem_scan_) {
        filesystems_ = mounted_filesystems(paths_);
        next_filesystem_scan_ = now + std::chrono::seconds(5);
    }
    sample.filesystems = filesystems_;
    previous_ = std::move(rows);
    previous_time_ = now;
    return sample;
}

NetworkCollector::NetworkCollector(LinuxPaths paths) : paths_(std::move(paths)) {}

std::vector<NetworkInterface> NetworkCollector::collect() {
    const auto now = SampleClock::now();
    std::ifstream input(paths_.proc / "net/dev");
    auto rows = parse_netdev(input);
    std::vector<NetworkInterface> sample;
    for (auto& [name, counters] : rows) {
        std::ifstream ifindex(paths_.sys / "class/net" / name / "ifindex");
        ifindex >> counters.ifindex;
        std::optional<NetworkRate> rate;
        if (const auto before = previous_.find(name); before != previous_.end()) {
            rate = network_rate(before->second, counters, elapsed(now, previous_time_));
        }
        sample.push_back({name, counters, rate});
    }
    previous_ = std::move(rows);
    previous_time_ = now;
    return sample;
}

} // namespace pulse
