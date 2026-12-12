#include "pulse/sampler.hpp"

#include <algorithm>
#include <utility>

namespace pulse {
namespace {

HistoryPoint summarize(const Snapshot& sample) {
    HistoryPoint point;
    if (sample.cpu.total) {
        point.cpu_percent = sample.cpu.total->busy;
    }
    if (const auto& memory = sample.memory) {
        if (memory->total) {
            point.memory_percent = 100.0 * memory->used / memory->total;
        }
        if (memory->swap_total) {
            point.swap_percent = 100.0 * memory->swap_used / memory->swap_total;
        }
    }
    for (const auto& interface : sample.network) {
        if (interface.rate) {
            point.network.emplace(interface.name, *interface.rate);
        }
    }
    return point;
}

} // namespace

SnapshotStore::SnapshotStore(std::size_t history_capacity) : history_(history_capacity) {}

void SnapshotStore::publish(Snapshot sample) {
    auto next = std::make_shared<const Snapshot>(std::move(sample));
    auto point = summarize(*next);
    {
        std::scoped_lock lock(mutex_);
        history_.push(std::move(point));
        next.swap(latest_);
    }
    updated_.notify_all();
}

std::shared_ptr<const Snapshot> SnapshotStore::latest() const {
    std::scoped_lock lock(mutex_);
    return latest_;
}

std::optional<SnapshotView> SnapshotStore::view_after(std::uint64_t sequence) const {
    std::scoped_lock lock(mutex_);
    if (!latest_ || latest_->sequence <= sequence) {
        return std::nullopt;
    }
    return SnapshotView{latest_, history_.ordered()};
}

void SnapshotStore::wait_for_update(std::uint64_t sequence, std::chrono::milliseconds timeout) const {
    std::unique_lock lock(mutex_);
    updated_.wait_for(lock, timeout, [this, sequence] {
        return finished_ || (latest_ && latest_->sequence > sequence);
    });
}

void SnapshotStore::finish(std::exception_ptr error) {
    {
        std::scoped_lock lock(mutex_);
        finished_ = true;
        error_ = std::move(error);
    }
    updated_.notify_all();
}

bool SnapshotStore::wait_for_finish(std::chrono::milliseconds timeout) const {
    std::unique_lock lock(mutex_);
    return updated_.wait_for(lock, timeout, [this] { return finished_; });
}

void SnapshotStore::rethrow_if_failed() const {
    std::scoped_lock lock(mutex_);
    if (error_) {
        std::rethrow_exception(error_);
    }
}

Sampler::Sampler(LinuxPaths paths, std::unique_ptr<GpuCollector> gpu)
    : paths_(std::move(paths)), cpu_(paths_), memory_(paths_), processes_(paths_),
      disk_(paths_), network_(paths_), gpu_(std::move(gpu)) {}

Snapshot Sampler::collect() {
    Snapshot snapshot{};
    snapshot.sampled_at = SampleClock::now();
    snapshot.timestamp = std::chrono::system_clock::now();
    snapshot.sequence = ++sequence_;
    snapshot.cpu = cpu_.collect();
    snapshot.memory = memory_.collect();
    snapshot.processes = processes_.collect();
    snapshot.disk = disk_.collect();
    snapshot.network = network_.collect();
    if (gpu_) {
        snapshot.gpu = gpu_->collect();
    }
    snapshot.collection_time = std::chrono::duration_cast<std::chrono::microseconds>(SampleClock::now() - snapshot.sampled_at);
    return snapshot;
}

void Sampler::reset_baselines() {
    cpu_ = CpuCollector(paths_);
    processes_ = ProcessCollector(paths_);
    disk_ = DiskCollector(paths_);
    network_ = NetworkCollector(paths_);
}

Scheduler::Scheduler(SnapshotStore& store, SamplingOptions options, Observer observer, Sampler sampler)
    : store_(store), options_(options), observer_(std::move(observer)),
      sampler_(std::move(sampler)), worker_([this](std::stop_token token) { run(token); }) {}

Scheduler::~Scheduler() {
    stop();
}

void Scheduler::set_paused(bool paused) {
    {
        std::scoped_lock lock(mutex_);
        if (paused_ == paused) {
            return;
        }
        paused_ = paused;
        reset_ = true;
        ++revision_;
    }
    changed_.notify_all();
}

void Scheduler::set_interval(std::chrono::milliseconds interval) {
    {
        std::scoped_lock lock(mutex_);
        options_.interval = std::max(interval, std::chrono::milliseconds(1));
        ++revision_;
    }
    changed_.notify_all();
}

void Scheduler::stop() {
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
}

void Scheduler::run(std::stop_token stop) {
    std::exception_ptr failure;
    try {
        auto next = SampleClock::now();
        const auto deadline = options_.duration ? next + *options_.duration : SampleClock::time_point::max();
        std::unique_lock lock(mutex_);
        while (!stop.stop_requested() && SampleClock::now() < deadline) {
            const auto revision = revision_;
            const auto wait_until = paused_ ? deadline : std::min(deadline, next);
            if (changed_.wait_until(lock, stop, wait_until, [this, revision] { return revision_ != revision; })) {
                next = SampleClock::now();
                continue;
            }
            if (stop.stop_requested() || SampleClock::now() >= deadline) {
                break;
            }
            if (paused_) {
                continue;
            }
            if (std::exchange(reset_, false)) {
                sampler_.reset_baselines();
            }
            const auto interval = std::max(options_.interval, std::chrono::milliseconds(1));
            lock.unlock();
            auto sample = sampler_.collect();
            if (observer_) {
                observer_(sample);
            }
            store_.publish(std::move(sample));
            lock.lock();
            next += interval;
            const auto now = SampleClock::now();
            if (revision_ != revision) {
                next = now;
            } else if (next <= now) {
                next = now + interval;
            }
        }
    } catch (...) {
        failure = std::current_exception();
    }
    store_.finish(failure);
}

} // namespace pulse
