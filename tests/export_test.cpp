#include "pulse/export.hpp"

#include <gtest/gtest.h>

#include <sstream>

TEST(Export, WritesMeasurementsAndEscapesProcessNames) {
    pulse::Snapshot sample{};
    sample.sequence = 2;
    sample.collection_time = std::chrono::microseconds(100);
    sample.processes.push_back({42, "worker,\"one\"\n", 'S', 2, 10000, {}, 1});
    std::ostringstream output;
    pulse::CsvWriter writer(output, true);
    writer.write(sample);
    const auto text = output.str();
    EXPECT_NE(text.find("0,2,system,all,collection_time,100,us\n"), std::string::npos);
    EXPECT_NE(text.find("0,2,process,\"42:1:worker,\"\"one\"\"\n\",threads,2,count\n"), std::string::npos);
    EXPECT_EQ(text.find(",cpu,"), std::string::npos);
}

TEST(Export, SummarySkipsMissingValuesAndKeepsAllSamples) {
    pulse::Summary summary;
    pulse::Snapshot sample{};
    summary.observe(sample);
    sample.cpu.total = pulse::CpuUsage{20, 0, 0, 0, 0, 0};
    summary.observe(sample);
    sample.cpu.total->busy = 40;
    summary.observe(sample);
    EXPECT_EQ(summary.size(), 3);
    std::ostringstream output;
    summary.write_markdown(output);
    EXPECT_NE(output.str().find("| CPU busy (%) | 2 | 20.000 | 30.000 | 40.000 |"), std::string::npos);
    EXPECT_NE(output.str().find("| RAM used (MiB) | 0 |"), std::string::npos);
}

TEST(Export, FailedOutputIsReported) {
    std::ostringstream output;
    output.setstate(std::ios::badbit);
    EXPECT_THROW(pulse::CsvWriter{output}, std::runtime_error);
}
