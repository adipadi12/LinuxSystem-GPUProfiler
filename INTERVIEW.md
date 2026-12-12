# Pulse interview practice

Each question has a corresponding function or test. Try explaining the behavior before reading the suggested investigation.

## C++ ownership and concurrency

1. In [process.cpp](src/process.cpp), which objects own the bytes returned by `read` and the eventual process name? Draw their lifetimes. Explain what would happen if `ProcessStat::name` were a `string_view` into `StatFile::read`'s buffer.
2. Why is `StatFile` noncopyable? Write the invariants a move constructor would have to maintain if file handles needed to be transferable.
3. Compare `unique_ptr<GpuCollector>` and `shared_ptr<const Snapshot>` in [sampler.hpp](include/pulse/sampler.hpp). Which relationship needs polymorphism, and which needs shared lifetime?
4. Explain how the store publishes a consistent snapshot and history. Would an atomic raw pointer alone preserve both consistency and lifetime? Walk through publication while the UI is still drawing the preceding sample.
5. In [sampler.cpp](src/sampler.cpp), when is the scheduler mutex unlocked? Describe what the controls would feel like if collector and export calls held it.
6. Why does `Scheduler::stop` wake promptly from an interval wait? How does behavior differ if a driver query is already inside NVML?
7. In [gpu.cpp](src/gpu.cpp), which members remain alive during the destructor body? Trace the sequence from shutdown to `dlclose` and explain why the order matters.

## Linux accounting

1. In [cpu.cpp](src/cpu.cpp), calculate the busy percentage when user grows by 15 ticks, system by 5, idle by 65, and I/O wait by 15. Explain how including guest ticks twice changes the denominator.
2. Which identity fields prevent a process's CPU baseline from being inherited by a new task? How could a kernel counter reset appear in the same calculation?
3. Why does `parse_process_stat` locate the final closing parenthesis? Write a name with spaces, an embedded closing parenthesis, and a newline, and reason about how the parser reads the state.
4. Why is a single-threaded process usually bounded by 100% on the Pulse scale? How could a multithreaded process reach 240%, and why can quantized ticks make very short measurements noisy?
5. Given 2,048 more disk sectors over 0.5 seconds, compute throughput in MiB/s. Why does the fixed sector size differ from the drive's physical block size?
6. Explain the difference between filesystem free space and available space in `mounted_filesystems` in [io.cpp](src/io.cpp). Why could logical devices and their physical backing devices both record the same write?
7. Design an AMD implementation against [gpu.hpp](include/pulse/gpu.hpp). Which conversions belong in the backend? Which report and display code could remain shared?

## Debugging exercises

1. Run CTest with `-R 'Process|Cpu'`. Add a temporary proc fixture with a valid PID entry, a missing stat file, and a stat file with mode 000. Trace the scanner with `strace -e openat,read,close` and compare the observations to the tests in [memory_process_test.cpp](tests/memory_process_test.cpp).
2. Add a malformed CPU counter and a regressing disk counter to local test inputs. Check which samples should be absent and which can recover as soon as two good reads arrive.
3. Run [the concurrent reader test](tests/sampler_test.cpp) under TSan. In a scratch branch, remove the store's publication lock and predict which accesses will race. Re-run the instrumented test, then put the lock back and verify the fix.
4. Add a 200 ms sleep to a sampling observer in a scratch test with a 100 ms interval. Use sequence numbers and monotonic timestamps to verify the scheduler skips missed ticks and does not start concurrent sampling jobs.
5. Run the process benchmarks with 500 and 10,000 entries. Compare the time spent scanning with the time spent sorting and rendering. Repeat under the same machine load before attributing a change to an optimization. [Benchmark methodology](docs/BENCHMARKS.md)
6. Export CSV to `/dev/full` in a short headless run. Explain which call detects the failed write, what the main thread reports, and where cooperative shutdown occurs. See [export.cpp](src/export.cpp) and [main.cpp](src/main.cpp).
