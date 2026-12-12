# Pulse

Pulse is a C++20 terminal monitor for Linux CPU, memory, processes, storage, networking, and NVIDIA GPUs. It runs as an interactive dashboard or records metrics headlessly, with no root privileges required.

![Pulse dashboard showing live CPU, memory, NVIDIA GPU, disk, network, and process metrics](docs/screenshots/dashboard.png)

## Build

Use CMake 3.22 or newer, Ninja, and a C++20 toolchain such as GCC 12+ or Clang 16+ with a matching standard library.

**CachyOS and Arch Linux**

```sh
sudo pacman -S --needed gcc cmake ninja gtest ca-certificates
# Optional second compiler
sudo pacman -S --needed clang
```

**Debian and Ubuntu**

```sh
sudo apt update
sudo apt install build-essential cmake ninja-build libgtest-dev ca-certificates
# Optional second compiler
sudo apt install clang
```

The package names for GoogleTest are documented in both distributions. [Arch package](https://archlinux.org/packages/extra/x86_64/gtest/), [Debian package](https://packages.debian.org/stable/libgtest-dev)

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/pulse
```

The build uses FTXUI 6.1.9 and fetches it when a compatible installation is absent. CMake uses an installed `nvml.h` when available and can download the official header otherwise. Both downloads are pinned and hash-checked. The NVIDIA backend loads `libnvidia-ml.so.1` from the installed driver at runtime. On Arch, the library is supplied by `nvidia-utils`. With a supported driver already installed, a CUDA toolkit installation is optional. [FTXUI 6.1.9 documentation](https://arthursonzogni.github.io/FTXUI/en/v6.1.9/), [NVML reference](https://docs.nvidia.com/deploy/nvml-api/latest/nvml-api-reference.html)

Use `-DPULSE_TUI=OFF -DPULSE_NVML=OFF` for a headless build without those downloads. Use `-DBUILD_TESTING=OFF` to omit GoogleTest. Use `-DPULSE_BENCHMARKS=ON` to build the Google Benchmark executable. Select Clang in a fresh build directory with `-DCMAKE_CXX_COMPILER=clang++`.

## Run

```sh
./build/pulse --theme amber --interval 500
./build/pulse --headless --duration 30 --interval 500 --csv samples.csv --report report.md
./build/pulse --headless --quiet --duration 10 --csv - --record-processes > samples.csv
./build/pulse --help
```

| Option | Behavior |
| --- | --- |
| `--headless` | Print sample lines and a final summary. Pulse also chooses this mode when either standard input or standard output is redirected. |
| `--interval MS` | Set the sampling interval, 100–60,000 ms. Default 1,000 ms. |
| `--duration SECONDS` | Stop after the given number of whole seconds. Without a duration, Pulse runs until quit or interrupted. |
| `--history SAMPLES` | Keep 1–4,096 samples in the graph ring. Default 120. |
| `--theme NAME` | Select `aurora`, `amber`, or `mono`. |
| `--csv PATH` | Stream metric rows to a file. Use `-` for standard output, which enables headless mode. |
| `--record-processes` | Add CPU and GPU per-PID rows to the CSV. Requires `--csv`. |
| `--report PATH` | Write a Markdown report with valid reading counts, minima, means, and maxima on exit. |
| `--quiet` | Hide sample lines and the terminal summary in headless mode. |
| `--version` / `--help` | Show the version or usage. |

CSV records use `timestamp_unix_ms,sequence,category,entity,metric,value,unit`. The same sequence number ties metrics from one sampling pass together. Unavailable measurements are omitted. When CSV uses stdout, human-readable output goes to stderr. The Markdown report covers the entire session, including samples earlier than the retained graph history. CSV and report paths can replace existing files.

### Dashboard keys

| Key | Action |
| --- | --- |
| `Tab` / `Shift+Tab` | Switch between processes, storage, and GPU processes. |
| `↑` / `↓`, Page Up / Down, Home / End | Navigate the current table. |
| `/`, then Enter or Esc | Filter processes by PID or case-insensitive name. Press Ctrl+U while editing to clear. |
| `c` / `m` | Sort by process CPU / resident memory. |
| `0`–`5` | Show overview, CPU, memory, GPU, storage, or network. Use individual views in smaller terminals. |
| `[` / `]` and `n` | Select previous/next interface or return to automatic selection. |
| `g` / `k` | Cycle GPUs / logical CPU pages. |
| Space | Pause or resume. An in-flight sample may finish. The first sample after resume establishes fresh rate baselines. |
| `+` / `-` | Shorten or lengthen the interval by 250 ms. |
| `t` | Cycle themes. |
| `?` / Esc | Open / close keyboard help. |
| `q` / Ctrl+C | Quit and finish recording. |

The full overview fits terminals at least 116 columns wide and 34 rows high. A compact summary and individual meters fit smaller terminals. Use a UTF-8 terminal and a monospace font with box and block drawing glyphs.

![Amber theme with a live process filter and resident-memory sorting](docs/screenshots/process-search.png)

### Metric definitions

- System CPU busy time excludes idle and I/O wait. Per-process CPU uses a one-logical-CPU scale and can exceed 100%. CPU frequency is the current cpufreq policy reading in sysfs, where available. [Linux procfs reference](https://docs.kernel.org/filesystems/proc.html)
- RAM used is `MemTotal - MemAvailable`. Cache includes `Cached` and `SReclaimable`. Process resident memory comes from the RSS field in `/proc/PID/stat` and is approximate. [Linux process stat reference](https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html)
- Each disk rate refers to a whole block device from sysfs. Stacked devices may observe the same I/O. Filesystem usage covers mounts backed by `/dev` plus ZFS and overlay mounts, sampled every five seconds. [Linux disk statistics reference](https://docs.kernel.org/admin-guide/iostats.html)
- Interface and device rates use the elapsed monotonic time between counter reads. Network graphs track the selected interface and scale download and upload independently.
- GPU readings depend on the driver, hardware, and supported queries. Unsupported readings are displayed as a dash. GPU coverage is NVIDIA. Containers and restrictive procfs mounts can limit device and process visibility. The versioned NVML memory query reports allocated VRAM and exposes the reserved amount separately in CSV. With the legacy query, used VRAM can include driver reservations. [NVML device query reference](https://docs.nvidia.com/deploy/nvml-api/latest/api/group__nvmlDeviceQueries.html)

## Project guides

- [Architecture and data flow](docs/ARCHITECTURE.md)
- [Development milestones](docs/MILESTONES.md)
- [Benchmarks and comparison against system tools](docs/BENCHMARKS.md)
- [Learn C++ through the code](LEARNING.md)
- [Interview questions and debugging exercises](INTERVIEW.md)
- [CI configuration](.github/workflows/ci.yml)
