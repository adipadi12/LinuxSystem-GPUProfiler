#include "pulse/sampler.hpp"
#ifdef PULSE_TUI_ENABLED
#include "pulse/terminal.hpp"
#endif

#include <benchmark/benchmark.h>

#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace {

class FakeProc {
public:
    explicit FakeProc(int count) {
        auto pattern = (std::filesystem::temp_directory_path() / "pulse-bench-XXXXXX").string();
        if (!mkdtemp(pattern.data())) {
            throw std::runtime_error("Could not create fake procfs directory");
        }
        root_ = std::move(pattern);
        try {
            for (int pid = 1; pid <= count; ++pid) {
                const auto directory = root_ / std::to_string(pid);
                std::filesystem::create_directory(directory);
                std::ofstream stat(directory / "stat");
                stat << pid << " (fixture) S 1 1 1 0 -1 0 1 0 0 0 13 5 0 0 20 0 1 0 100 4096 32\n";
                stat.close();
                if (!stat) {
                    throw std::runtime_error("Could not write synthetic process");
                }
            }
        } catch (...) {
            remove();
            throw;
        }
    }
    ~FakeProc() { remove(); }
    FakeProc(const FakeProc&) = delete;
    FakeProc& operator=(const FakeProc&) = delete;
    const auto& root() const { return root_; }

private:
    void remove() const {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }

    std::filesystem::path root_;
};

void BM_ProcessScan(benchmark::State& state) {
    const FakeProc proc(static_cast<int>(state.range()));
    pulse::ProcessCollector collector({proc.root(), "/sys"});
    collector.collect();
    for (auto _ : state) {
        const auto processes = collector.collect();
        benchmark::DoNotOptimize(processes.data());
        if (processes.size() != static_cast<std::size_t>(state.range())) {
            state.SkipWithError("Incomplete procfs scan");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range());
}

void BM_LiveCollection(benchmark::State& state) {
    pulse::Sampler sampler;
    sampler.collect();
    for (auto _ : state) {
        const auto snapshot = sampler.collect();
        benchmark::DoNotOptimize(snapshot.processes.data());
    }
}

#ifdef PULSE_TUI_ENABLED
void BM_Render(benchmark::State& state) {
    pulse::Sampler sampler;
    sampler.collect();
    auto snapshot = sampler.collect();
    const int count = static_cast<int>(state.range());
    snapshot.processes.reserve(count);
    while (snapshot.processes.size() < static_cast<std::size_t>(count)) {
        const auto pid = static_cast<int>(snapshot.processes.size()) + 100000;
        snapshot.processes.push_back({pid, "fixture", 'S', 1, 4096, pid % 97 / 2.0, 1});
    }
    snapshot.processes.resize(count);
    pulse::SnapshotStore store(120);
    for (std::uint64_t sequence = 1; sequence <= 120; ++sequence) {
        snapshot.sequence = sequence;
        store.publish(snapshot);
    }
    const auto view = *store.view_after(0);
    for (auto _ : state) {
        auto output_size = pulse::render_dashboard_frame(view, 140, 42);
        benchmark::DoNotOptimize(output_size);
    }
}

BENCHMARK(BM_Render)->Arg(500)->Arg(2000)->Arg(10000)->Unit(benchmark::kMillisecond)->UseRealTime();
#endif

BENCHMARK(BM_ProcessScan)->Arg(500)->Arg(2000)->Arg(10000)->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK(BM_LiveCollection)->Unit(benchmark::kMillisecond)->UseRealTime();

} // namespace
