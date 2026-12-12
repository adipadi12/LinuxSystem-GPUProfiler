# Learn modern C++ through Pulse

Start with [cpu.cpp](src/cpu.cpp), then follow [sampler.cpp](src/sampler.cpp) from `Sampler::collect` to `SnapshotStore::publish`. The [milestone log](docs/MILESTONES.md) follows the same progression.

## Stack, heap, and object lifetime

In `StatFile::read`, `std::array<char, 4096>` owns its bytes inline. The array has automatic storage duration and typically occupies the stack frame. It lives until the function returns. A `std::vector<ProcessSample>` can itself be a local variable while its elements live in storage it allocates dynamically. The vector destroys those elements and releases that storage when its lifetime ends. A fixed read buffer is appropriate here because Linux generates a bounded record per process stat file. See [process.cpp](src/process.cpp).

`next_field` takes a reference to a `std::string_view` and advances the caller's cursor. Each returned view points into existing bytes. The parser copies the process name into an owning `std::string` before the read buffer goes out of scope. Returning a view of that name directly from the stack buffer would leave a dangling reference. In the dashboard, a vector of raw pointers provides a sortable view of process entries. The `shared_ptr` in the dashboard's snapshot keeps those entries alive. See [process.cpp](src/process.cpp) and [terminal.cpp](src/terminal.cpp).

## RAII and smart pointers

Resource Acquisition Is Initialization ties resource release to object destruction. `StatFile` closes its file descriptor in the destructor. A `unique_ptr<DIR, CloseDirectory>` calls `closedir`. Those destructors still run when parsing returns early or an allocation throws. The stat handle forbids copying because two copied handles would attempt to close the same descriptor. In the GPU backend the library handle has another custom deleter. The collector shuts down the NVML session in its destructor body, then member destruction unloads the library. See [process.cpp](src/process.cpp) and [gpu.cpp](src/gpu.cpp).

The sampler owns the GPU collector through a `std::unique_ptr`. That fits the one-owner design and supports polymorphism through the collector interface. A `std::shared_ptr<const Snapshot>` has a different job. The store and terminal can concurrently hold ownership of the same sample. Replacing the store's pointer leaves the older sample alive for a reader that still holds it. The `const` snapshot type prevents callers from mutating it. See [collector.hpp](include/pulse/collector.hpp) and [sampler.cpp](src/sampler.cpp).

## Move semantics

A move lets an owning type transfer resources. In the process loop the result takes ownership of the parsed name with `std::move(stat->name)`. Publication moves a completed snapshot into a shared allocation, transferring large members such as its process vector. `std::move` is a cast that enables a move overload. The receiving type determines what gets transferred. Keep a moved-from standard container valid for destruction or reassignment and avoid assuming it is empty. See [process.cpp](src/process.cpp) and [sampler.cpp](src/sampler.cpp).

## Threads, mutexes, and data races

A data race occurs when threads access the same memory concurrently, one access writes, and the accesses lack appropriate ordering. This is undefined behavior in C++. The store mutex protects the current pointer and its corresponding history. A thread copies a view under the lock and reads the immutable snapshot afterward. Reference counting manages lifetime, while the mutex synchronizes publication and keeps the graph history paired with the snapshot.

The scheduler protects interval and pause changes with its own mutex. It releases that mutex during collection so controls can update state without waiting on procfs or a driver call. `std::jthread` supplies a stop token. The stop-aware wait responds to a request, and joining before export makes all worker updates visible to the reporting thread. The condition-variable predicates recheck shared state under the lock. See [sampler.cpp](src/sampler.cpp) and [sampler_test.cpp](tests/sampler_test.cpp).

## Linux virtual filesystems and processes

The kernel generates procfs and sysfs content on demand. `/proc/stat` and `/proc/meminfo` expose system accounting. Each `/proc/PID/stat` reports a task's PID, scheduler state, thread count, start time, CPU ticks, and resident pages. `sysconf` gets the system's clock tick rate and page size. `opendir`, `readdir`, and `openat` scan PID entries relative to the same directory handle. A process can exit between enumeration and open, and access can fail with `EACCES`. Pulse skips such rows. If the PID is reused, its start tick guards the previous CPU baseline. [Kernel procfs documentation](https://docs.kernel.org/filesystems/proc.html), [Process stat manual](https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html)

`/sys/devices/system/cpu` exposes optional frequency information. `/proc/diskstats` counts reads, writes, and active time. `/proc/net/dev` supplies interface bytes while sysfs supplies interface IDs. Capacity for local mounts comes from `statvfs`, which exposes both total free space and space available to an unprivileged caller. [Linux I/O statistics](https://docs.kernel.org/admin-guide/iostats.html), [statvfs manual](https://man7.org/linux/man-pages/man3/statvfs.3.html)

## Sampling and timing

The first reading establishes a baseline. For CPU, total tick change is the denominator, and the busy tick change is the numerator. Guest ticks are already part of user and nice. For process and I/O rates the denominator is elapsed monotonic time. For example, 40 CPU ticks gained in half a second at 100 ticks per second is 80% of one logical CPU.

`steady_clock` is appropriate for elapsed intervals and deadlines because moving the system clock cannot move it backward. `system_clock` places a CSV sample at a real-world time. Pulse skips missed deadlines to keep slow work from triggering a backlog. The ring overwrites old chart samples when full. The export report updates statistics as samples arrive. See [cpu.cpp](src/cpu.cpp), [io.cpp](src/io.cpp), [ring.hpp](include/pulse/ring.hpp), and [export.cpp](src/export.cpp).

## Dynamic libraries and optional values

`dlopen` tries to load the driver's NVML library, and `dlsym` resolves its C functions by symbol name. The NVIDIA header supplies exact parameter and structure types. This ABI matters when a function fills a caller-owned struct. The backend checks the required symbols before initialization, and individual optional queries may fail independently. `std::optional` keeps a missing measurement distinct from a valid zero, such as a stopped GPU fan. See [gpu.cpp](src/gpu.cpp). [NVML API reference](https://docs.nvidia.com/deploy/nvml-api/latest/nvml-api-reference.html)

## Profiling and optimization

Collection time uses a monotonic timer around a sampling pass. Google Benchmark can compare process scanning, live collection, and offscreen rendering. For the process scan, changing from stream-backed parsing to direct reads and advancing a view removed intermediate strings and stream buffering and reduced measured wall time. Compare benchmark cases at the same process counts and separate wall time from CPU time. A faster scanner matters most at short sample intervals or with many PIDs. Read [the benchmark report](docs/BENCHMARKS.md), then try the [debugging exercises](INTERVIEW.md).
