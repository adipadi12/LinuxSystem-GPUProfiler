#include "pulse/gpu.hpp"

#ifdef PULSE_NVML_ENABLED
#include <dlfcn.h>
#include <nvml.h>

#include <array>
#include <map>
#include <type_traits>
#include <utility>
#endif

namespace pulse {
namespace {

class UnavailableGpu final : public GpuCollector {
public:
    explicit UnavailableGpu(std::string status) : status_(std::move(status)) {}
    GpuSample collect() override { return {status_, {}}; }

private:
    std::string status_;
};

#ifdef PULSE_NVML_ENABLED
static_assert(std::is_pointer_v<nvmlDevice_t>, "Pulse requires the native NVML C header");

struct CloseLibrary {
    void operator()(void* handle) const { dlclose(handle); }
};
using Library = std::unique_ptr<void, CloseLibrary>;

template <typename Function>
Function symbol(const Library& library, const char* name) {
    return reinterpret_cast<Function>(dlsym(library.get(), name));
}

template <typename Value, typename Function, typename... Args>
std::optional<Value> query(Function function, Args... args) {
    Value value{};
    if (function && function(args..., &value) == NVML_SUCCESS) {
        return value;
    }
    return std::nullopt;
}

using ProcessQuery = decltype(&nvmlDeviceGetComputeRunningProcesses_v3);
using LegacyTemperatureQuery = nvmlReturn_t (*)(nvmlDevice_t, nvmlTemperatureSensors_t, unsigned*);

class NvmlCollector final : public GpuCollector {
public:
    explicit NvmlCollector(Library library) : library_(std::move(library)) {
        const auto init = symbol<decltype(&nvmlInit_v2)>(library_, "nvmlInit_v2");
        shutdown_ = symbol<decltype(shutdown_)>(library_, "nvmlShutdown");
        count_ = symbol<decltype(count_)>(library_, "nvmlDeviceGetCount_v2");
        handle_ = symbol<decltype(handle_)>(library_, "nvmlDeviceGetHandleByIndex_v2");
        const auto error = symbol<decltype(&nvmlErrorString)>(library_, "nvmlErrorString");
        if (!init || !shutdown_ || !count_ || !handle_) {
            status_ = "NVML library is missing required symbols";
            return;
        }
        const auto code = init();
        if (code != NVML_SUCCESS) {
            status_ = std::string("NVML initialization failed: ") + (error ? error(code) : std::to_string(code));
            return;
        }
        initialized_ = true;
        name_ = symbol<decltype(name_)>(library_, "nvmlDeviceGetName");
        utilization_ = symbol<decltype(utilization_)>(library_, "nvmlDeviceGetUtilizationRates");
        temperature_ = symbol<LegacyTemperatureQuery>(library_, "nvmlDeviceGetTemperature");
        power_ = symbol<decltype(power_)>(library_, "nvmlDeviceGetPowerUsage");
        clock_ = symbol<decltype(clock_)>(library_, "nvmlDeviceGetClockInfo");
        fan_ = symbol<decltype(fan_)>(library_, "nvmlDeviceGetFanSpeed");
        memory_ = symbol<decltype(memory_)>(library_, "nvmlDeviceGetMemoryInfo");
        memory_v2_ = symbol<decltype(memory_v2_)>(library_, "nvmlDeviceGetMemoryInfo_v2");
        compute_ = symbol<ProcessQuery>(library_, "nvmlDeviceGetComputeRunningProcesses_v3");
        graphics_ = symbol<ProcessQuery>(library_, "nvmlDeviceGetGraphicsRunningProcesses_v3");
    }

    ~NvmlCollector() override {
        if (initialized_) {
            shutdown_();
        }
    }

    GpuSample collect() override {
        if (!initialized_) {
            return {status_, {}};
        }
        const auto count = query<unsigned>(count_);
        if (!count) {
            return {"NVML could not enumerate GPUs", {}};
        }
        GpuSample sample;
        for (unsigned index = 0; index < *count; ++index) {
            if (const auto handle = query<nvmlDevice_t>(handle_, index)) {
                sample.devices.push_back(device(index, *handle));
            }
        }
        sample.status = sample.devices.empty() ? "No accessible NVIDIA GPU" : "NVIDIA NVML";
        return sample;
    }

private:
    static bool processes(ProcessQuery function, nvmlDevice_t handle, bool compute,
                          std::map<unsigned, GpuProcess>& rows) {
        if (!function) {
            return false;
        }
        unsigned count = 0;
        auto status = function(handle, &count, nullptr);
        std::vector<nvmlProcessInfo_t> buffer;
        for (int attempt = 0; status == NVML_ERROR_INSUFFICIENT_SIZE && count <= 65536 && attempt < 3; ++attempt) {
            if (count == 0) {
                return false;
            }
            buffer.resize(count);
            status = function(handle, &count, buffer.data());
        }
        if (status != NVML_SUCCESS || count > buffer.size()) {
            return false;
        }
        for (unsigned index = 0; index < count; ++index) {
            const auto& process = buffer[index];
            auto& row = rows.try_emplace(process.pid, GpuProcess{process.pid, {}, false, false}).first->second;
            row.compute |= compute;
            row.graphics |= !compute;
            if (process.usedGpuMemory != static_cast<unsigned long long>(NVML_VALUE_NOT_AVAILABLE) &&
                (!row.memory_bytes || process.usedGpuMemory > *row.memory_bytes)) {
                row.memory_bytes = process.usedGpuMemory;
            }
        }
        return true;
    }

    GpuDevice device(unsigned index, nvmlDevice_t handle) const {
        GpuDevice result{};
        result.index = index;
        std::array<char, 128> name{};
        result.name = name_ && name_(handle, name.data(), name.size()) == NVML_SUCCESS
                          ? name.data() : "NVIDIA GPU " + std::to_string(index);
        if (const auto utilization = query<nvmlUtilization_t>(utilization_, handle)) {
            result.utilization = utilization->gpu;
        }
        nvmlMemory_v2_t memory{};
        memory.version = nvmlMemory_v2;
        if (memory_v2_ && memory_v2_(handle, &memory) == NVML_SUCCESS) {
            result.memory = GpuMemory{memory.used, memory.total, memory.reserved};
        } else if (const auto legacy = query<nvmlMemory_t>(memory_, handle)) {
            result.memory = GpuMemory{legacy->used, legacy->total, std::nullopt};
        }
        if (const auto power = query<unsigned>(power_, handle)) {
            result.power_watts = *power / 1000.0;
        }
        result.temperature_c = query<unsigned>(temperature_, handle, NVML_TEMPERATURE_GPU);
        result.graphics_mhz = query<unsigned>(clock_, handle, NVML_CLOCK_GRAPHICS);
        result.memory_mhz = query<unsigned>(clock_, handle, NVML_CLOCK_MEM);
        result.fan_percent = query<unsigned>(fan_, handle);
        std::map<unsigned, GpuProcess> rows;
        const bool compute = processes(compute_, handle, true, rows);
        const bool graphics = processes(graphics_, handle, false, rows);
        if (compute || graphics) {
            result.processes.emplace();
            result.processes->reserve(rows.size());
            for (auto& [pid, process] : rows) {
                result.processes->push_back(std::move(process));
            }
        }
        return result;
    }

    Library library_;
    bool initialized_ = false;
    std::string status_;
    decltype(&nvmlShutdown) shutdown_{};
    decltype(&nvmlDeviceGetCount_v2) count_{};
    decltype(&nvmlDeviceGetHandleByIndex_v2) handle_{};
    decltype(&nvmlDeviceGetName) name_{};
    decltype(&nvmlDeviceGetUtilizationRates) utilization_{};
    LegacyTemperatureQuery temperature_{};
    decltype(&nvmlDeviceGetPowerUsage) power_{};
    decltype(&nvmlDeviceGetClockInfo) clock_{};
    decltype(&nvmlDeviceGetFanSpeed) fan_{};
    decltype(&nvmlDeviceGetMemoryInfo) memory_{};
    decltype(&nvmlDeviceGetMemoryInfo_v2) memory_v2_{};
    ProcessQuery compute_{}, graphics_{};
};
#endif

} // namespace

std::unique_ptr<GpuCollector> make_nvml_collector(const char* library) {
#ifdef PULSE_NVML_ENABLED
    Library module(dlopen(library, RTLD_NOW | RTLD_LOCAL));
    if (module) {
        return std::make_unique<NvmlCollector>(std::move(module));
    }
    return std::make_unique<UnavailableGpu>("NVML library unavailable");
#else
    static_cast<void>(library);
    return std::make_unique<UnavailableGpu>("NVML support disabled at build time");
#endif
}

} // namespace pulse
