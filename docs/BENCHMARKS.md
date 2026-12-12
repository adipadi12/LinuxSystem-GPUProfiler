# Pulse benchmark report

Measurements were taken on December 11, 2026 on CachyOS Linux 7.3.1-1-cachyos, with a Ryzen 7 7700X (16 logical CPUs), RTX 3060 12 GB, 32 GB RAM, NVIDIA driver 615.78.08, and a GCC 16.2.1 release build. CPU frequency scaling and normal desktop workloads were active. These measurements describe this host and workload.

## CPU and memory overhead

Each row is the median of three seven-second sessions. CPU is `100 × (user + system CPU time) / elapsed wall time`, using Linux child resource usage, so 100% corresponds to one fully occupied logical CPU. Peak RSS is the highest live `VmHWM` observed in `/proc/PID/status`. The dashboard ran in a 140 × 42 pseudo-terminal with output drained. Both modes wrote one small summary on exit, with CSV and per-PID recording disabled. This run preceded the final NVML VRAM accounting correction.

| Mode | Interval | CPU, one-logical-CPU scale | Peak RSS |
| --- | ---: | ---: | ---: |
| Headless | 1,000 ms | 1.01% | 30.81 MiB |
| Headless | 250 ms | 3.36% | 30.84 MiB |
| Headless | 100 ms | 8.38% | 30.87 MiB |
| Dashboard | 1,000 ms | 1.31% | 31.58 MiB |
| Dashboard | 250 ms | 3.76% | 31.75 MiB |

The dashboard adds about 0.3 percentage points of one logical CPU at the default cadence. The 100 ms headless cadence shows the CPU cost of scanning processes and querying devices ten times each second. Seven-second sessions capture startup and fill only part of the default history ring at the slower cadences. Live RSS includes the mapped NVIDIA library.

For a one-shot reproduction with GNU Time installed, use the command below and change the interval for each trial. GNU Time reports the kernel's final resource-usage peak RSS, which can differ slightly from polling live `VmHWM`.

```sh
/usr/bin/time -f 'elapsed=%es user=%Us sys=%Ss peak_rss=%MkB' \
  ./build/pulse --headless --quiet --duration 7 --interval 1000 --report /tmp/pulse-report.md
```

## Collection and rendering latency

Google Benchmark ran three repetitions per case for a minimum of 0.15 s per repetition. The table gives median wall time per operation, rounded to the displayed precision. The process case creates synthetic `stat` files under tmpfs and warms the filesystem before timing. It exercises directory traversal, open/read/close, parsing, and baseline updates. It excludes creating the fixtures and does not simulate process churn. Rendering includes process ordering, view construction, FTXUI layout, and ANSI serialization at 140 × 42 with a full 120-point history. It excludes terminal emulator drawing and PTY transport.

| Process entries | Process scan before POSIX reads | Process scan after | Render frame |
| ---: | ---: | ---: | ---: |
| 500 | 1.83 ms | 1.12 ms | 0.375 ms |
| 2,000 | 8.24 ms | 4.92 ms | 0.405 ms |
| 10,000 | 42.2 ms | 29.5 ms | 0.827 ms |

The 10,000-entry scan improved by about 30%. The change uses `opendir` and `openat`, reads into a fixed stack buffer per stat call, and parses fields through string views. The live collection benchmark had a median of 5.27 ms. A separate timed recording with 601–608 visible processes had a mean of 8.86 ms, ranging from 6.79 to 15.36 ms. The microbenchmark samples back to back. The spaced recording includes ordinary host load and periodic mount refreshes.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPULSE_BENCHMARKS=ON
cmake --build build
./build/pulse_bench --benchmark_min_time=0.15s --benchmark_repetitions=3 --benchmark_report_aggregates_only=true
```

## Comparison against Linux tools

Pulse ran at 1,000 ms alongside `top`, `vmstat`, `free`, and `nvidia-smi`. Comparisons use CPU busy as `100 - idle - iowait`. The first CPU window is excluded for each reference tool, and Pulse's first sample supplies a baseline. RAM readings from `free -b` were paired to the nearest timestamp and converted to MiB. Use the same locale and procfs scope when repeating the comparison. [free manual](https://man7.org/linux/man-pages/man1/free.1.html), [vmstat manual](https://man7.org/linux/man-pages/man8/vmstat.8.html)

| Metric | Pulse | Reference |
| --- | ---: | ---: |
| CPU busy, mean over 10 windows | 10.07% | `top` 10.04%, `vmstat` 10.20% |
| Total RAM | 32,693,219,328 bytes | `free -b` 32,693,219,328 bytes |
| Used RAM, mean over 11 samples | 14,199.45 MiB | `free -b` 14,200.49 MiB |
| GPU utilization, mean over 11 samples | 7.91% | `nvidia-smi` 7.91% |
| GPU temperature, mean over 11 samples | 51.45 °C | `nvidia-smi` 51.45 °C |
| GPU power, mean over 11 samples | 56.70 W | `nvidia-smi` 56.70 W |

The median absolute RAM difference was 0.75 MiB. Accounting advanced between reads, and `vmstat` rounded CPU shares to whole percentages. The initial VRAM check averaged 1,721.74 MiB in Pulse and 1,389.91 MiB in `nvidia-smi`. A direct dual-query check found 333.75 MiB of driver-reserved memory included by the legacy query on this driver. Pulse now uses versioned NVML memory info when available and exports reserved bytes separately. In a repeat run of eight paired samples, utilization, temperature, clocks, and fan readings matched. Reserved memory was 333.75 MiB versus `nvidia-smi`'s rounded 334 MiB. Used VRAM had a median absolute difference of 61.69 MiB and a maximum of 84.81 MiB. The tools sampled 14–106 ms apart while GPU memory was fluctuating. A 10,564.75 MiB allocation spike matched the reference's rounded 10,565 MiB. [NVML memory and device queries](https://docs.nvidia.com/deploy/nvml-api/latest/api/group__nvmlDeviceQueries.html)

Reference commands used during validation

```sh
top -b -d 1 -n 11
vmstat -w 1 11
free -b
nvidia-smi --query-gpu=timestamp,utilization.gpu,memory.used,memory.reserved,temperature.gpu,power.draw --format=csv -lms 250
./build/pulse --headless --quiet --duration 11 --csv samples.csv --report report.md
```
