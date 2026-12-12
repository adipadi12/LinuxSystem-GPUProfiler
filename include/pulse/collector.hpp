#pragma once

#include <filesystem>

namespace pulse {

struct LinuxPaths {
    std::filesystem::path proc = "/proc";
    std::filesystem::path sys = "/sys";
};

template <typename Sample>
class Collector {
public:
    virtual ~Collector() = default;
    virtual Sample collect() = 0;
};

} // namespace pulse
