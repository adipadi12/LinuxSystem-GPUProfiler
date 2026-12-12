#include "pulse/cpu.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

TEST(Cpu, ReadsCapturedProcfs) {
    std::ifstream stat(PULSE_FIXTURES "/stat.txt");
    const auto cpus = pulse::parse_cpu_stat(stat);
    ASSERT_EQ(cpus.size(), 5);
    EXPECT_GT(cpus.at(pulse::all_cpus)[3], 0);
    EXPECT_GT(cpus.at(3)[3], 0);
    std::ifstream load(PULSE_FIXTURES "/loadavg.txt");
    EXPECT_TRUE(pulse::parse_load(load).has_value());
}

TEST(Cpu, ExcludesGuestTimeAndReportsWaitSeparately) {
    std::istringstream input("cpu 20 10 10 50 5 3 1 1 9 1\n");
    const auto cpus = pulse::parse_cpu_stat(input);
    const auto usage = pulse::cpu_usage({}, cpus.at(pulse::all_cpus));
    ASSERT_TRUE(usage);
    EXPECT_DOUBLE_EQ(usage->busy, 45);
    EXPECT_DOUBLE_EQ(usage->user, 30);
    EXPECT_DOUBLE_EQ(usage->system, 14);
    EXPECT_DOUBLE_EQ(usage->idle, 50);
    EXPECT_DOUBLE_EQ(usage->io_wait, 5);
    EXPECT_DOUBLE_EQ(usage->steal, 1);
}

TEST(Cpu, RejectsCounterRegressionAndUnchangedRows) {
    EXPECT_FALSE(pulse::cpu_usage({}, {}));
    EXPECT_FALSE(pulse::cpu_usage({10, 0, 0, 10}, {20, 0, 0, 9}));
    std::istringstream input("cpu0 1 2 3 4 -1\ncpu1 1 2 3 4\n");
    EXPECT_EQ(pulse::parse_cpu_stat(input).size(), 1);
}

TEST(Cpu, MissingFilesAreUnavailable) {
    pulse::CpuCollector collector({"/dev/null/missing", "/dev/null/missing"});
    const auto sample = collector.collect();
    EXPECT_FALSE(sample.total);
    EXPECT_FALSE(sample.load);
    EXPECT_TRUE(sample.cores.empty());
}
