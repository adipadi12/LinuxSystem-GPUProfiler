#include "pulse/gpu.hpp"

#include <gtest/gtest.h>

TEST(Gpu, MissingLibraryUsesFallback) {
    const auto collector = pulse::make_nvml_collector("/dev/null/libnvidia-ml.so.1");
    const auto sample = collector->collect();
    EXPECT_TRUE(sample.devices.empty());
    EXPECT_FALSE(sample.status.empty());
}

#ifdef PULSE_FAKE_NVML
TEST(Gpu, PrefersVersionedVramAndKeepsLegacyFallback) {
    const auto gpu = pulse::make_nvml_collector(PULSE_FAKE_NVML);
    const auto snapshot = gpu->collect();
    ASSERT_EQ(snapshot.devices.size(), 2);
    const auto& first = snapshot.devices.front();
    const auto& second = snapshot.devices.back();
    ASSERT_TRUE(first.memory);
    EXPECT_EQ(first.memory->used, 384);
    EXPECT_EQ(first.memory->reserved, 128);
    EXPECT_EQ(first.memory->total, 1024);
    EXPECT_FALSE(first.temperature_c);
    ASSERT_TRUE(second.memory);
    EXPECT_EQ(second.memory->used, 512);
    EXPECT_FALSE(second.memory->reserved);
    ASSERT_TRUE(first.processes);
    ASSERT_EQ(first.processes->size(), 1);
    EXPECT_EQ(first.processes->front().pid, 41);
    EXPECT_TRUE(first.processes->front().graphics);
    EXPECT_FALSE(first.processes->front().compute);
}
#endif
