#include "pulse/sampler.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <latch>

using namespace std::chrono_literals;

TEST(History, WrapsAndReturnsChronologicalValues) {
    EXPECT_THROW(pulse::RingBuffer<int>(0), std::invalid_argument);
    pulse::RingBuffer<int> ring(2);
    EXPECT_TRUE(ring.ordered().empty());
    ring.push(1);
    ring.push(2);
    ring.push(3);
    ring.push(4);
    EXPECT_EQ(ring.ordered(), (std::vector<int>{3, 4}));
}

TEST(History, SupportsCapacityOfOne) {
    pulse::RingBuffer<std::string> ring(1);
    ring.push("first");
    ring.push("last");
    EXPECT_EQ(ring.ordered(), (std::vector<std::string>{"last"}));
}

TEST(SnapshotStore, PublishesConsistentViewsToConcurrentReaders) {
    pulse::SnapshotStore store(3);
    std::atomic<bool> inconsistent{};
    std::latch start(3);
    const auto read = [&] {
        start.arrive_and_wait();
        std::uint64_t sequence = 0;
        std::shared_ptr<const pulse::Snapshot> retained;
        do {
            if (const auto view = store.view_after(sequence)) {
                sequence = view->latest->sequence;
                retained = view->latest;
                if (view->history.size() > 3 || view->history.back().cpu_percent != double(sequence)) {
                    inconsistent = true;
                }
            }
        } while (sequence < 1000);
        if (!retained || retained->sequence != 1000) {
            inconsistent = true;
        }
    };
    std::jthread reader1(read), reader2(read);
    start.arrive_and_wait();
    for (std::uint64_t sequence = 1; sequence <= 1000; ++sequence) {
        pulse::Snapshot sample{};
        sample.sequence = sequence;
        sample.cpu.total = pulse::CpuUsage{double(sequence), 0, 0, 0, 0, 0};
        store.publish(std::move(sample));
    }
    reader1.join();
    reader2.join();
    EXPECT_FALSE(inconsistent);
}

TEST(Scheduler, PublishesThenStopsWhenRequested) {
    pulse::SnapshotStore store(5);
    pulse::Scheduler scheduler(store, {10s, {}}, {},
                               pulse::Sampler({"/dev/null/proc", "/dev/null/sys"}, nullptr));
    store.wait_for_update(0, 2s);
    const auto snapshot = store.latest();
    ASSERT_TRUE(snapshot);
    EXPECT_EQ(snapshot->sequence, 1);
    scheduler.set_paused(true);
    scheduler.stop();
    EXPECT_TRUE(store.wait_for_finish(0ms));
}

TEST(Scheduler, PropagatesObserverFailure) {
    pulse::SnapshotStore store(1);
    pulse::Scheduler scheduler(store, {10ms, 1s}, [](const auto&) { throw std::runtime_error("write failed"); },
                               pulse::Sampler({"/dev/null/proc", "/dev/null/sys"}, nullptr));
    ASSERT_TRUE(store.wait_for_finish(2s));
    EXPECT_THROW(store.rethrow_if_failed(), std::runtime_error);
}

TEST(Scheduler, PausesAndResumesWithoutWaitingForTheOldDeadline) {
    pulse::SnapshotStore store(3);
    pulse::Scheduler scheduler(store, {5s, 8s}, {},
                               pulse::Sampler({"/dev/null/proc", "/dev/null/sys"}, nullptr));
    store.wait_for_update(0, 1s);
    ASSERT_TRUE(store.latest());
    scheduler.set_paused(true);
    scheduler.set_interval(20ms);
    store.wait_for_update(1, 150ms);
    ASSERT_EQ(store.latest()->sequence, 1);
    scheduler.set_paused(false);
    store.wait_for_update(1, 1s);
    EXPECT_GE(store.latest()->sequence, 2);
    scheduler.stop();
}
