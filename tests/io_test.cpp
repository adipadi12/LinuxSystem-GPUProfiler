#include "pulse/io.hpp"

#include <gtest/gtest.h>

#include <fstream>

TEST(Io, ReadsCapturedDeviceFiles) {
    std::ifstream disk(PULSE_FIXTURES "/diskstats.txt");
    std::ifstream net(PULSE_FIXTURES "/netdev.txt");
    EXPECT_FALSE(pulse::parse_diskstats(disk).empty());
    EXPECT_TRUE(pulse::parse_netdev(net).contains("lo"));
    EXPECT_EQ(pulse::decode_mount_field(R"(/drive\040one\134test)"), "/drive one\\test");
}

TEST(Io, DiskDeltaUsesFixedSectorSizeAndChecksIdentity) {
    const pulse::DiskCounters before{8, 0, 10, 100, 20, 200, 0, 50};
    auto after = before;
    after.read_sectors += 4;
    after.write_sectors += 8;
    after.active_ms += 500;
    const auto rate = pulse::disk_rate(before, after, 2);
    ASSERT_TRUE(rate);
    EXPECT_DOUBLE_EQ(rate->read_bytes_s, 1024);
    EXPECT_DOUBLE_EQ(rate->write_bytes_s, 2048);
    EXPECT_DOUBLE_EQ(rate->active_percent, 25);
    EXPECT_FALSE(pulse::disk_rate(after, before, 2));
    EXPECT_FALSE(pulse::disk_rate(before, after, 0));
    ++after.minor;
    EXPECT_FALSE(pulse::disk_rate(before, after, 2));
}

TEST(Io, NetworkDeltaHandlesCounterResetAndReplacement) {
    const pulse::NetworkCounters before{100, 200, 1};
    auto after = before;
    after.received += 2000;
    after.transmitted += 1000;
    const auto rate = pulse::network_rate(before, after, 0.5);
    ASSERT_TRUE(rate);
    EXPECT_DOUBLE_EQ(rate->download_bytes_s, 4000);
    EXPECT_DOUBLE_EQ(rate->upload_bytes_s, 2000);
    EXPECT_FALSE(pulse::network_rate(after, before, 1));
    ++after.ifindex;
    EXPECT_FALSE(pulse::network_rate(before, after, 1));
}
