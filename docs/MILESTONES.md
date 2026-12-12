# Development milestones

## 1. CMake and CPU

The first CLI took two samples one second apart on its calling thread. The CPU collector stores the preceding `/proc/stat` counters by logical CPU ID and calculates percentages from tick differences. Guest ticks are already included in the user and nice counters. I/O wait is presented separately from busy and idle. Load averages are scheduler queue averages, and frequency is an optional sysfs reading in MHz.

The GCC release build passed all four initial GoogleTest cases. A live run on the Ryzen 7 7700X showed 0.6% aggregate busy time and 16 logical CPU frequency readings.

## 2. Memory and processes

Memory uses `MemTotal - MemAvailable` for used RAM. The process collector reads each PID's state, CPU time, resident pages, and thread count from one stat file, then compares ticks only when PID and start time match. One logical CPU running for the full window is 100%.

The release suite passed eight tests. The CLI sampled 457 visible processes and reported 9,784 MiB used of 31,178 MiB RAM.

## 3. Disk and network

Device and interface counters are divided by actual monotonic elapsed time. Disk rates use Linux's 512-byte accounting sectors, even on drives with 4 KiB physical sectors. Network baselines include the Linux interface index. Filesystem capacity comes from `statvfs` on local storage mounts identified through `/proc/self/mountinfo`.

The release suite passed 11 tests. A live sample reported roughly 42 kB/s down and 67 kB/s up on `wlan0`. [Linux kernel I/O statistics documentation](https://docs.kernel.org/admin-guide/iostats.html)

## 4. NVIDIA GPU

The generic collector interface supports a vendor-specific implementation. The NVIDIA backend loads the installed driver library through `dlopen`, resolves correctly typed NVML functions, and reports unsupported metrics individually. Its RAII destructor shuts down the NVML session before unloading the library.

The release suite passed 12 tests, including an intentionally missing NVML library. The single-threaded CLI measured 40% GPU utilization, 1,767 MiB VRAM, and 47 °C on the RTX 3060. [NVML API reference](https://docs.nvidia.com/deploy/nvml-api/latest/api/group__nvmlDeviceQueries.html)

## 5. Sampling and snapshots

A single `std::jthread` samples on monotonic deadlines and skips missed ticks. The scheduler owns mutable baselines. Readers share immutable snapshots, and a mutex publishes each snapshot with its matching history point. A fixed-capacity ring retains only the data used in graphs.

All 17 tests passed, including concurrent snapshot reads and cooperative shutdown. One live sample took 9.7 ms to collect 480 process rows and the other metrics.

## 6. Terminal dashboard

FTXUI renders CPU, RAM, swap, GPU, storage, network, and process data. The terminal thread owns keyboard events, rendering, and search state. The sampling worker never calls FTXUI.

All 17 tests passed after linking the dashboard. A 140 × 40 tmux session showed live charts and GPU metrics. Searching for `brave` narrowed 507 process rows to 20, and Tab, help, and quit responded in the same session.

## 7. Recording and export

Headless and interactive sessions use the same scheduler. A sampling observer streams CSV before publishing each snapshot. The report uses online min, mean, max and sample counts, so long sessions need no additional sample storage. Missing measurements are skipped by both exporters.

All 20 tests passed. A two-second headless session at 250 ms exported eight samples and seven CPU usage readings, with the initial sample establishing the CPU baseline.

## 8. Testing and profiling

The test suite now covers procfs permission errors, end-to-end PID reuse, pause and resume, and CSV and Markdown recording. NVML tests load an absent library and a test driver that exercises both generations of memory queries. The live RTX 3060 comparison prompted the switch to the versioned VRAM counter.

The synthetic 10,000-entry scan improved from 42.2 ms to 29.5 ms median after replacing streamed parsing with POSIX file access and string views. The offscreen 10,000-row dashboard render took 0.83 ms. The [benchmark report](BENCHMARKS.md) records CPU and memory overhead by interval, the measurement setup, and discrepancies against Linux tools.

All 25 cases passed in the GCC release build, Clang AddressSanitizer and UndefinedBehaviorSanitizer build, and Clang ThreadSanitizer headless build. Live terminal checks covered process filtering, pause and resume, the GPU process table, a compact memory meter, and report creation on Ctrl+C. The two README screenshots were rasterized from live tmux captures.
