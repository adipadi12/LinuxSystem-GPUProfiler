#pragma once

#include "pulse/cpu.hpp"
#include "pulse/gpu.hpp"
#include "pulse/io.hpp"
#include "pulse/memory.hpp"
#include "pulse/process.hpp"
#include "pulse/ring.hpp"

#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>

namespace pulse {

struct Snapshot {
    std::uint64_t sequence{};
    std::chrono::system_clock::time_point timestamp;
    SampleClock::time_point sampled_at;
    std::chrono::microseconds collection_time;
    CpuSample cpu;
    std::optional<MemorySample> memory;
    std::vector<ProcessSample> processes;
    DiskSample disk;
    std::vector<NetworkInterface> network;
    GpuSample gpu;
};

struct HistoryPoint {
    std::optional<double> cpu_percent, memory_percent, swap_percent;
    std::map<std::string, NetworkRate, std::less<>> network;
};

struct SnapshotView {
    std::shared_ptr<const Snapshot> latest;
    std::vector<HistoryPoint> history;
};

class SnapshotStore {
public:
    explicit SnapshotStore(std::size_t history_capacity);
    void publish(Snapshot sample);
    std::shared_ptr<const Snapshot> latest() const;
    std::optional<SnapshotView> view_after(std::uint64_t sequence) const;
    void wait_for_update(std::uint64_t sequence, std::chrono::milliseconds timeout) const;
    void finish(std::exception_ptr error);
    bool wait_for_finish(std::chrono::milliseconds timeout) const;
    void rethrow_if_failed() const;

private:
    mutable std::mutex mutex_;
    mutable std::condition_variable updated_;
    std::shared_ptr<const Snapshot> latest_;
    RingBuffer<HistoryPoint> history_;
    bool finished_ = false;
    std::exception_ptr error_;
};

class Sampler {
public:
    explicit Sampler(LinuxPaths paths = {}, std::unique_ptr<GpuCollector> gpu = make_nvml_collector());
    Snapshot collect();
    void reset_baselines();

private:
    LinuxPaths paths_;
    CpuCollector cpu_;
    MemoryCollector memory_;
    ProcessCollector processes_;
    DiskCollector disk_;
    NetworkCollector network_;
    std::unique_ptr<GpuCollector> gpu_;
    std::uint64_t sequence_{};
};

struct SamplingOptions {
    std::chrono::milliseconds interval{1000};
    std::optional<std::chrono::milliseconds> duration;
};

class Scheduler {
public:
    using Observer = std::function<void(const Snapshot&)>;

    Scheduler(SnapshotStore& store, SamplingOptions options, Observer observer = {},
              Sampler sampler = Sampler{});
    ~Scheduler();

    void set_paused(bool paused);
    void set_interval(std::chrono::milliseconds interval);
    void stop();

private:
    void run(std::stop_token stop);

    SnapshotStore& store_;
    SamplingOptions options_;
    Observer observer_;
    Sampler sampler_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    bool paused_ = false;
    bool reset_ = false;
    std::uint64_t revision_{};
    std::jthread worker_;
};

} // namespace pulse
