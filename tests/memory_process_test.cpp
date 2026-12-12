#include "pulse/memory.hpp"
#include "pulse/process.hpp"

#include <gtest/gtest.h>

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

TEST(Memory, ReadsCapturedProcfs) {
    std::ifstream file(PULSE_FIXTURES "/meminfo.txt");
    const auto memory = pulse::parse_meminfo(file);
    ASSERT_TRUE(memory);
    EXPECT_GT(memory->total, 0);
    EXPECT_EQ(memory->used + memory->available, memory->total);
}

TEST(Memory, CalculatesBytesAndHandlesMissingFiles) {
    std::istringstream input("MemTotal: 100 kB\nMemAvailable: 60 kB\nSwapTotal: 50 kB\n"
                             "SwapFree: 25 kB\nBuffers: 3 kB\nCached: 4 kB\nSReclaimable: 2 kB\n");
    const auto memory = pulse::parse_meminfo(input);
    ASSERT_TRUE(memory);
    EXPECT_EQ(memory->used, 40 * 1024);
    EXPECT_EQ(memory->swap_used, 25 * 1024);
    EXPECT_EQ(memory->cache, 6 * 1024);
    EXPECT_EQ(memory->buffers, 3 * 1024);
    EXPECT_FALSE(pulse::MemoryCollector({"/dev/null/missing", {}}).collect());
}

TEST(Process, ReadsCapturedStat) {
    std::ifstream file(PULSE_FIXTURES "/process-stat.txt");
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const auto process = pulse::parse_process_stat(text);
    ASSERT_TRUE(process);
    EXPECT_EQ(process->name, "cat");
    EXPECT_EQ(process->threads, 1);
}

TEST(Process, HandlesEmbeddedParenthesesAndPidReuse) {
    const auto process = pulse::parse_process_stat(
        "15 (a ) strange\n(name) R 1 1 1 1 1 1 1 1 1 1 25 15 0 0 20 0 4 0 123 0 512\n");
    ASSERT_TRUE(process);
    EXPECT_EQ(process->name, "a ) strange\n(name");
    EXPECT_EQ(process->ticks, 40);
    EXPECT_EQ(process->threads, 4);
    EXPECT_EQ(process->resident_pages, 512);
    EXPECT_EQ(pulse::process_cpu(15, 123, 10, *process, 0.2, 100), 150.0);
    EXPECT_FALSE(pulse::process_cpu(15, 124, 10, *process, 0.2, 100));
    EXPECT_FALSE(pulse::process_cpu(15, 123, 41, *process, 0.2, 100));
    EXPECT_FALSE(pulse::parse_process_stat("15 (short)"));
    EXPECT_TRUE(pulse::ProcessCollector({"/dev/null/missing", {}}).collect().empty());
}

namespace {

class ProcFixture {
public:
    ProcFixture() {
        auto path = (std::filesystem::temp_directory_path() / "pulse-test-XXXXXX").string();
        if (!mkdtemp(path.data())) {
            throw std::runtime_error("Could not create procfs fixture");
        }
        root = std::move(path);
    }

    ~ProcFixture() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
};

void write_stat(const std::filesystem::path& file, int pid, unsigned ticks, unsigned start) {
    std::ofstream(file) << pid << " (fixture) S 1 1 1 1 1 1 1 1 1 1 " << ticks
                        << " 15 0 0 20 0 4 0 " << start << " 4096 32\n";
}

} // namespace

TEST(Process, SkipsMissingAndUnreadableEntries) {
    if (geteuid() == 0) {
        GTEST_SKIP() << "An unprivileged account is required for this permission test";
    }
    ProcFixture fixture;
    std::filesystem::create_directory(fixture.root / "11");
    std::filesystem::create_directory(fixture.root / "12");
    std::filesystem::create_directory(fixture.root / "13");
    write_stat(fixture.root / "11/stat", 11, 10, 100);
    write_stat(fixture.root / "12/stat", 12, 10, 110);
    ASSERT_EQ(chmod((fixture.root / "12/stat").c_str(), 0000), 0);
    errno = 0;
    ASSERT_EQ(access((fixture.root / "12/stat").c_str(), R_OK), -1);
    ASSERT_EQ(errno, EACCES);
    pulse::ProcessCollector collector({fixture.root, {}});
    const auto rows = collector.collect();
    ASSERT_EQ(rows.size(), 1);
    EXPECT_EQ(rows.front().pid, 11);
}

TEST(Process, ReuseAndDisappearanceDropThePreviousBaseline) {
    ProcFixture fixture;
    std::filesystem::create_directory(fixture.root / "11");
    const auto stat = fixture.root / "11/stat";
    pulse::ProcessCollector collector({fixture.root, {}});
    write_stat(stat, 11, 10, 100);
    ASSERT_EQ(collector.collect().size(), 1);
    write_stat(stat, 11, 20, 100);
    const auto same = collector.collect();
    ASSERT_EQ(same.size(), 1);
    EXPECT_TRUE(same.front().cpu_percent.has_value());
    write_stat(stat, 11, 30, 110);
    const auto reused = collector.collect();
    ASSERT_EQ(reused.size(), 1);
    EXPECT_FALSE(reused.front().cpu_percent);
    ASSERT_TRUE(std::filesystem::remove(stat));
    EXPECT_TRUE(collector.collect().empty());
    write_stat(stat, 11, 40, 110);
    const auto restored = collector.collect();
    ASSERT_EQ(restored.size(), 1);
    EXPECT_FALSE(restored.front().cpu_percent);
}
