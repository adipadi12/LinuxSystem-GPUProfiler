# Pulse architecture

```mermaid
flowchart LR
    proc["procfs and sysfs"] --> cpu["CPU and memory"]
    proc --> processes["Process collector"]
    proc --> io["Disk and network"]
    vfs["statvfs"] --> io
    nvml["NVIDIA driver library"] --> gpu["GPU collector"]

    cpu --> sampler["Sampler"]
    processes --> sampler
    io --> sampler
    gpu --> sampler

    subgraph Sampling worker
        scheduler["Deadline scheduler"] --> sampler
        sampler --> observer["Recording observer"]
        sampler --> publish["Snapshot publication"]
    end

    observer --> csv["CSV stream"]
    observer --> report["Online statistics"]
    publish --> store["Snapshot store and bounded history"]
    store --> tui["FTXUI on the main thread"]
    tui -->|Pause and interval| scheduler
    report --> markdown["Markdown report after join"]
```

## Collection

Each collector returns a value object and owns any previous counters needed for deltas. `LinuxPaths` provides configurable roots, which gives tests real file-open paths backed by fixtures. The sampler calls the collectors sequentially. A snapshot is a sampling pass over several independent kernel and driver sources. Individual readings can come from slightly different times.

The GPU interface returns vendor-neutral values in `GpuSample`. An AMD implementation would supply another `Collector<GpuSample>` and add a backend selection path. The NVML implementation keeps driver structures and error codes private.

## Timing and ownership

`Scheduler` uses a single stoppable worker thread. It schedules with `steady_clock` and skips overdue deadlines. Deltas use actual elapsed time inside their collectors. The snapshot carries a separate wall-clock timestamp for exports. Pause stops future work and resume resets collector baselines. Duration measures elapsed session time, including pauses.

`SnapshotStore::publish` moves each finished snapshot into a `shared_ptr<const Snapshot>`. The store publishes that pointer and its history point within the same mutex critical section. UI readers copy a consistent view of the history and share the large snapshot. They render outside the lock. A condition variable wakes waiters when a sample is published or the worker finishes.

The ring holds the most recent configured number of CPU, memory, swap, and network graph points. Full process and device tables live in the latest snapshot and any reader-owned snapshot still in use. The scheduler and sampler own mutable baselines. The UI owns its component tree, input, sort order, and chart selection.

## Export and shutdown

The worker runs the recording observer once per sample. CSV rows stream as they arrive, and the report updates running statistics for a fixed set of metrics. The main thread consumes stop signals or terminal quit events, requests stop, joins the scheduler, and writes the report. Exceptions from sampling or writing propagate to the main thread. Filesystem calls and NVML calls that are already in progress can delay cooperative shutdown.
