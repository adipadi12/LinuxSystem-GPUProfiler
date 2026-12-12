#include "pulse/export.hpp"
#ifdef PULSE_TUI_ENABLED
#include "pulse/terminal.hpp"
#endif

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <pthread.h>
#include <signal.h>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <unistd.h>

namespace {

using namespace std::chrono_literals;

constexpr std::string_view help = R"(Usage: pulse [OPTIONS]

Monitor Linux CPU, RAM, processes, storage, network, and NVIDIA GPUs.
The dashboard opens when stdin and stdout are terminals. Otherwise Pulse
runs headless. Stop with Ctrl+C or use --duration.

  --headless           Sample without a dashboard.
  --interval MS        Sample interval from 100 to 60000 ms (default 1000).
  --duration SECONDS   Stop after this many whole seconds.
  --history SAMPLES    Keep 1 to 4096 graph samples (default 120).
  --theme NAME         Dashboard theme: aurora, amber, or mono.
  --csv PATH           Stream metric rows to PATH. Use - for headless stdout.
  --record-processes   Include per-PID rows in the CSV.
  --report PATH        Write a Markdown performance report on exit.
  --quiet              Hide headless live output and its printed summary.
  -h, --help           Show this help.
  --version            Print the application version.
)";

struct Options {
    pulse::SamplingOptions sampling;
    std::size_t history = 120;
    std::string theme = "aurora";
    std::string csv, report;
    bool headless = false;
    bool quiet = false;
    bool record_processes = false;
};

class StopSignals {
public:
    StopSignals() {
        sigemptyset(&signals_);
        sigaddset(&signals_, SIGINT);
        sigaddset(&signals_, SIGTERM);
        if (const auto error = pthread_sigmask(SIG_BLOCK, &signals_, &previous_)) {
            throw std::system_error(error, std::generic_category(), "Could not block stop signals");
        }
    }

    ~StopSignals() { pthread_sigmask(SIG_SETMASK, &previous_, nullptr); }
    StopSignals(const StopSignals&) = delete;
    StopSignals& operator=(const StopSignals&) = delete;

    bool requested() const {
        const timespec immediate{};
        return sigtimedwait(&signals_, nullptr, &immediate) >= 0;
    }

private:
    sigset_t signals_{}, previous_{};
};

long long integer(std::string_view value, std::string_view flag, long long minimum, long long maximum) {
    long long result{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size() || result < minimum || result > maximum) {
        throw std::invalid_argument("Invalid value for " + std::string(flag));
    }
    return result;
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string_view flag = argv[index];
        const auto argument = [&]() -> std::string_view {
            if (++index >= argc || std::string_view(argv[index]).empty()) {
                throw std::invalid_argument("Missing value for " + std::string(flag));
            }
            return argv[index];
        };
        if (flag == "--headless") options.headless = true;
        else if (flag == "--quiet") options.quiet = true;
        else if (flag == "--record-processes") options.record_processes = true;
        else if (flag == "--interval") options.sampling.interval = std::chrono::milliseconds(integer(argument(), flag, 100, 60000));
        else if (flag == "--duration") {
            constexpr auto max = std::chrono::duration_cast<std::chrono::seconds>(pulse::SampleClock::duration::max() / 2).count();
            options.sampling.duration = std::chrono::seconds(integer(argument(), flag, 1, max));
        } else if (flag == "--history") options.history = integer(argument(), flag, 1, 4096);
        else if (flag == "--theme") options.theme = argument();
        else if (flag == "--csv") options.csv = argument();
        else if (flag == "--report") options.report = argument();
        else throw std::invalid_argument("Unknown option " + std::string(flag));
    }
    if (options.record_processes && options.csv.empty()) {
        throw std::invalid_argument("--record-processes requires --csv");
    }
    if (!options.csv.empty() && options.csv != "-" && !options.report.empty()) {
        std::error_code error;
        if (std::filesystem::equivalent(options.csv, options.report, error) ||
            std::filesystem::weakly_canonical(options.csv) == std::filesystem::weakly_canonical(options.report)) {
            throw std::invalid_argument("--csv and --report need different output paths");
        }
    }
    if (options.theme != "aurora" && options.theme != "amber" && options.theme != "mono") {
        throw std::invalid_argument("Unknown theme " + options.theme);
    }
    return options;
}

int monitor(Options options) {
    StopSignals signals;
    const bool csv_stdout = options.csv == "-";
    bool headless = true;
#ifdef PULSE_TUI_ENABLED
    const std::string_view term = std::getenv("TERM") ? std::getenv("TERM") : "";
    headless = options.headless || csv_stdout || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
               term.empty() || term == "dumb";
#endif
    std::ofstream csv_file;
    std::optional<pulse::CsvWriter> csv;
    if (!options.csv.empty()) {
        if (csv_stdout) {
            csv.emplace(std::cout, options.record_processes);
        } else {
            csv_file.open(options.csv);
            if (!csv_file) {
                throw std::runtime_error("Could not open CSV file " + options.csv);
            }
            csv.emplace(csv_file, options.record_processes);
        }
    }
    pulse::Summary summary;
    pulse::SnapshotStore store(options.history);
    auto& console = csv_stdout ? std::cerr : std::cout;
    const auto observe = [&](const pulse::Snapshot& snapshot) {
        summary.observe(snapshot);
        if (csv) {
            csv->write(snapshot);
        }
        if (headless && !options.quiet) {
            pulse::write_headless_line(console, snapshot);
        }
    };
#ifdef PULSE_TUI_ENABLED
    if (!headless) {
        pulse::run_terminal(store, options.sampling, *pulse::parse_theme(options.theme), observe,
                            [&] { return signals.requested(); });
    } else
#endif
    {
        pulse::Scheduler scheduler(store, options.sampling, observe);
        while (!store.wait_for_finish(100ms) && !signals.requested()) {}
        scheduler.stop();
        store.rethrow_if_failed();
    }
    if (!options.report.empty()) {
        std::ofstream report(options.report);
        if (!report) {
            throw std::runtime_error("Could not open report " + options.report);
        }
        summary.write_markdown(report);
    }
    if (headless && !options.quiet) {
        console << '\n';
        summary.write_markdown(console);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2) {
            const std::string_view flag = argv[1];
            if (flag == "--help" || flag == "-h") {
                std::cout << help;
                return 0;
            }
            if (flag == "--version") {
                std::cout << "Pulse " PULSE_VERSION "\n";
                return 0;
            }
        }
        return monitor(parse_options(argc, argv));
    } catch (const std::invalid_argument& error) {
        std::cerr << "pulse: " << error.what() << ". See pulse --help.\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "pulse: " << error.what() << '\n';
        return 1;
    }
}
