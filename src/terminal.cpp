#include "pulse/terminal.hpp"

#include <ftxui/component/component.hpp>
#include <ftxui/component/loop.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/terminal.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <tuple>
#include <utility>

namespace pulse {
namespace {

using namespace ftxui;
using namespace std::chrono_literals;

struct Palette {
    Color background, surface, ink, muted, frame, accent, secondary, selected;
};

Palette palette(Theme theme) {
    switch (theme) {
    case Theme::amber:
        return {Color::RGB(25, 20, 15), Color::RGB(37, 28, 21), Color::RGB(254, 233, 196),
                Color::RGB(188, 164, 134), Color::RGB(108, 84, 61), Color::RGB(255, 184, 87),
                Color::RGB(255, 135, 111), Color::RGB(82, 57, 31)};
    case Theme::mono:
        return {Color::Black, Color::Black, Color::White, Color::GrayLight, Color::GrayDark,
                Color::White, Color::GrayLight, Color::GrayDark};
    case Theme::aurora:
        return {Color::RGB(12, 18, 28), Color::RGB(19, 29, 43), Color::RGB(231, 240, 249),
                Color::RGB(155, 175, 195), Color::RGB(65, 89, 111), Color::RGB(91, 237, 203),
                Color::RGB(179, 153, 255), Color::RGB(35, 66, 76)};
    }
    return {};
}

std::string safe_text(std::string_view value) {
    std::string text(value);
    for (char& character : text) {
        if (const auto byte = static_cast<unsigned char>(character); byte < 32 || byte == 127) {
            character = '?';
        }
    }
    return text;
}

std::string fold_ascii(std::string value) {
    for (char& character : value) {
        if (character >= 'A' && character <= 'Z') {
            character += 'a' - 'A';
        }
    }
    return value;
}

std::string number(double value, int precision = 1) {
    std::ostringstream text;
    text << std::fixed << std::setprecision(precision) << value;
    return text.str();
}

template <typename Number>
std::string measured(std::optional<Number> value, std::string_view unit, int precision = 0) {
    return value ? number(double(*value), precision) + std::string(unit) : "—";
}

std::string bytes(double value, bool rate = false) {
    constexpr std::string_view units[]{"B", "KiB", "MiB", "GiB", "TiB", "PiB"};
    std::size_t index = 0;
    while (value >= 1024 && index + 1 < std::size(units)) {
        value /= 1024;
        ++index;
    }
    return number(value, index == 0 ? 0 : 1) + " " + std::string(units[index]) + (rate ? "/s" : "");
}

std::string time_label(const Snapshot& sample) {
    const auto time = std::chrono::system_clock::to_time_t(sample.timestamp);
    std::tm local{};
    localtime_r(&time, &local);
    char output[16]{};
    std::strftime(output, sizeof(output), "%H:%M:%S", &local);
    return output;
}

Element chart(std::vector<std::optional<double>> values, double ceiling, Color ink, int rows) {
    return graph([values = std::move(values), ceiling](int width, int height) {
        std::vector<int> levels(width, -1);
        if (values.empty()) {
            return levels;
        }
        for (int column = 0; column < width; ++column) {
            const auto value = values[static_cast<std::size_t>(column) * values.size() / width];
            if (value && *value > 0) {
                levels[column] = std::clamp(static_cast<int>(std::round(*value * height / ceiling)) - 1, 0, height);
            }
        }
        return levels;
    }) | color(ink) | size(HEIGHT, EQUAL, rows);
}

Element cell(std::string content, int width) {
    return text(std::move(content)) | size(WIDTH, EQUAL, width);
}

enum class Tab { processes, storage, gpu };

class Dashboard {
public:
    explicit Dashboard(Theme theme) : colors_(palette(theme)) {}

    SnapshotView view;
    std::chrono::milliseconds interval{1000};
    bool paused{};
    bool help{};
    bool searching{};
    bool memory_sort{};
    Tab tab = Tab::processes;
    std::string filter;
    std::string network_name;
    std::size_t gpu_index{};
    std::size_t core_page{};
    int expanded_meter{};

    void update(SnapshotView next) {
        view = std::move(next);
        update_processes();
    }

    void update_processes() {
        processes_.clear();
        if (!view.latest) {
            return;
        }
        const auto query = fold_ascii(filter);
        for (const auto& row : view.latest->processes) {
            if (query.empty() || fold_ascii(row.name).find(query) != std::string::npos ||
                std::to_string(row.pid).find(query) != std::string::npos) {
                processes_.push_back(&row);
            }
        }
        std::ranges::sort(processes_, [this](const auto* left, const auto* right) {
            if (memory_sort && left->resident_bytes != right->resident_bytes) {
                return left->resident_bytes > right->resident_bytes;
            }
            if (!memory_sort && left->cpu_percent != right->cpu_percent) {
                return left->cpu_percent > right->cpu_percent;
            }
            return left->pid < right->pid;
        });
    }

    void move(int offset) {
        const auto size = static_cast<int>(row_count());
        cursor_ = std::clamp(cursor_ + offset, 0, std::max(0, size - 1));
    }

    void change_tab(int direction) {
        tab = static_cast<Tab>((static_cast<int>(tab) + direction + 3) % 3);
        cursor_ = 0;
    }

    void cycle_network(int direction) {
        if (!view.latest || view.latest->network.empty()) {
            return;
        }
        const auto& devices = view.latest->network;
        const auto* current = network();
        const auto index = current ? current - devices.data() : 0;
        const auto count = static_cast<std::ptrdiff_t>(devices.size());
        network_name = devices[(index + direction + count) % count].name;
    }

    void cycle_gpu() {
        if (view.latest && !view.latest->gpu.devices.empty()) {
            gpu_index = (gpu_index + 1) % view.latest->gpu.devices.size();
            if (tab == Tab::gpu) {
                cursor_ = 0;
            }
        }
    }

    int page_size() const { return visible_rows_; }

    void jump(bool last) {
        cursor_ = last ? std::max(0, static_cast<int>(row_count()) - 1) : 0;
    }

    Element render(int width, int height, const Component& input = {}) {
        Element status = text(paused ? " PAUSED " : " LIVE ") | color(colors_.background) |
                         bgcolor(paused ? colors_.secondary : colors_.accent) | bold;
        auto top = hbox({text(" PULSE ") | color(colors_.accent) | bold,
                         text(" / System Monitor") | color(colors_.muted), filler(),
                         text(std::to_string(interval.count()) + " ms  ") | color(colors_.muted),
                         text(view.latest ? time_label(*view.latest) + "  " : ""), status, text(" ")});
        auto footer = hbox({text(" Tab") | color(colors_.accent), text(" panels   "),
                            text("0–5") | color(colors_.accent), text(" meters   "),
                            text("/") | color(colors_.accent), text(" search   "),
                            text("Space") | color(colors_.accent), text(" pause   "),
                            text("?") | color(colors_.accent), text(" help"), filler(),
                            text("q") | color(colors_.accent), text(" quit ")}) | bgcolor(colors_.surface);
        Elements body{top, separator() | color(colors_.frame)};
        if (help) {
            body.push_back(help_panel() | flex);
        } else if (width < 60 || height < 16) {
            body.push_back(text(" Resize to at least 60 × 16 for the dashboard.") | color(colors_.muted));
            body.push_back(filler());
        } else if (!view.latest) {
            body.push_back(text(" Waiting for the first sample…") | color(colors_.muted));
            body.push_back(filler());
        } else {
            const bool overview = width >= 116 && height >= 34 && expanded_meter == 0;
            if (overview) {
                body.push_back(hbox({cpu_panel(true) | xflex, memory_panel() | xflex}));
                body.push_back(hbox({gpu_panel() | xflex, disk_panel() | xflex, network_panel() | xflex}));
                visible_rows_ = height - 32;
            } else {
                const bool show_meter = expanded_meter != 0 && height >= 23;
                body.push_back(show_meter ? selected_meter(width) : compact_metrics());
                visible_rows_ = height - (show_meter ? 22 : 10);
            }
            body.push_back(details(width, input) | flex);
        }
        body.push_back(footer);
        return vbox(std::move(body)) | color(colors_.ink) | bgcolor(colors_.background);
    }

private:
    Element compact_metrics() const {
        const auto& sample = *view.latest;
        const auto* interface = network();
        return text(" CPU " + measured(cpu_percent(), "%", 1) + "  RAM " +
                    (sample.memory ? bytes(sample.memory->used) : "—") + "  GPU " +
                    (gpu() ? measured(gpu()->utilization, "%") : "—") + "  NET " +
                    (interface && interface->rate ? bytes(interface->rate->download_bytes_s, true) : "—"))
               | color(colors_.accent);
    }

    Element selected_meter(int width) const {
        switch (expanded_meter) {
        case 1: return cpu_panel(width >= 70);
        case 2: return memory_panel();
        case 3: return gpu_panel();
        case 4: return disk_panel();
        case 5: return network_panel();
        default: return compact_metrics();
        }
    }

    const NetworkInterface* network() const {
        if (!view.latest || view.latest->network.empty()) {
            return nullptr;
        }
        const NetworkInterface* active = nullptr;
        double peak = -1;
        for (const auto& device : view.latest->network) {
            if (device.name == network_name) {
                return &device;
            }
            const double rate = device.rate ? device.rate->download_bytes_s + device.rate->upload_bytes_s : 0;
            if (device.name != "lo" && rate > peak) {
                active = &device;
                peak = rate;
            }
        }
        return active ? active : &view.latest->network.front();
    }

    const GpuDevice* gpu() const {
        if (!view.latest || view.latest->gpu.devices.empty()) {
            return nullptr;
        }
        const auto& devices = view.latest->gpu.devices;
        return &devices[gpu_index % devices.size()];
    }

    std::optional<double> cpu_percent() const {
        return view.latest->cpu.total ? std::optional{view.latest->cpu.total->busy} : std::nullopt;
    }

    Element panel(std::string heading, Element content, std::string secondary = {}) const {
        auto title = hbox({text(" " + heading) | color(colors_.accent) | bold, filler(),
                           text(std::move(secondary) + " ") | color(colors_.muted)});
        return vbox({std::move(title), separator() | color(colors_.frame), std::move(content) | flex})
               | borderStyled(ROUNDED, colors_.frame) | bgcolor(colors_.surface);
    }

    Element metric(std::string label, std::string value) const {
        return hbox({text(" " + label) | color(colors_.muted), filler(), text(std::move(value) + " ") | bold});
    }

    Element cpu_panel(bool wide) const {
        const auto& cpu = view.latest->cpu;
        std::vector<std::optional<double>> history;
        for (const auto& point : view.history) {
            history.push_back(point.cpu_percent);
        }
        const std::size_t per_page = wide ? 16 : 8;
        const auto pages = std::max<std::size_t>(1, (cpu.cores.size() + per_page - 1) / per_page);
        const auto first = (core_page % pages) * per_page;
        const auto end = std::min(cpu.cores.size(), first + per_page);
        Elements rows{chart(std::move(history), 100, colors_.accent, 3)};
        const std::string load = cpu.load ? number((*cpu.load)[0], 2) + "  " + number((*cpu.load)[1], 2) +
                                                "  " + number((*cpu.load)[2], 2) : "—";
        rows.push_back(metric("Load 1 / 5 / 15m", load));
        if (cpu.total) {
            const auto& total = *cpu.total;
            rows.push_back(text(" usr " + number(total.user) + "%  sys " + number(total.system) + "%  idle " +
                                number(total.idle) + "%  wait " + number(total.io_wait) + "%") | color(colors_.muted));
        }
        const std::size_t columns = wide ? 4 : 2;
        for (std::size_t start = first; start < end; start += columns) {
            Elements cores;
            for (std::size_t index = start; index < std::min(start + columns, end); ++index) {
                const auto& core = cpu.cores[index];
                const std::string usage = core.usage ? number(core.usage->busy, 0) + "%" : "—";
                const std::string frequency = core.frequency_mhz ? number(*core.frequency_mhz / 1000.0, 1) + "G" : "—";
                cores.push_back(text(" " + std::to_string(core.id) + " " + usage + " " + frequency) | xflex);
            }
            rows.push_back(hbox(std::move(cores)));
        }
        std::string page = pages > 1 ? "  " + std::to_string(core_page % pages + 1) + "/" + std::to_string(pages) : "";
        return panel("CPU", vbox(std::move(rows)), measured(cpu_percent(), "%", 1) + page);
    }

    Element memory_panel() const {
        const auto& memory = view.latest->memory;
        if (!memory) {
            return panel("MEMORY", text(" Memory metrics unavailable") | color(colors_.muted));
        }
        std::vector<std::optional<double>> ram, swap;
        for (const auto& point : view.history) {
            ram.push_back(point.memory_percent);
            swap.push_back(point.swap_percent);
        }
        return panel("MEMORY", vbox({
            metric("RAM", bytes(memory->used) + " / " + bytes(memory->total)),
            chart(std::move(ram), 100, colors_.secondary, 2),
            metric("Swap", memory->swap_total ? bytes(memory->swap_used) + " / " + bytes(memory->swap_total) : "disabled"),
            chart(std::move(swap), 100, colors_.accent, 2),
            metric("Available", bytes(memory->available)),
            metric("Cache / Buffers", bytes(memory->cache) + " / " + bytes(memory->buffers)),
        }), measured(memory->total ? std::optional<double>(100.0 * memory->used / memory->total) : std::nullopt, "%", 1));
    }

    Element gpu_panel() const {
        const auto* device = gpu();
        if (!device) {
            return panel("GPU", text(" " + safe_text(view.latest->gpu.status)) | color(colors_.muted));
        }
        const auto usage = device->utilization;
        return panel("GPU", vbox({
            text(" " + safe_text(device->name)) | bold,
            metric("VRAM", device->memory ? bytes(device->memory->used) + " / " + bytes(device->memory->total) : "—"),
            metric("Temp / Fan", measured(device->temperature_c, " °C") + "  /  " + measured(device->fan_percent, "%")),
            metric("Power", measured(device->power_watts, " W", 1)),
            metric("Clock / Mem", measured(device->graphics_mhz, "") + "/" + measured(device->memory_mhz, " MHz")),
            metric("GPU processes", device->processes ? std::to_string(device->processes->size()) : "—"),
        }), "#" + std::to_string(device->index) + "  " + measured(usage, "%"));
    }

    Element disk_panel() const {
        const auto& disk = view.latest->disk;
        Elements rows;
        rows.push_back(hbox({cell(" DEVICE", 12), cell("READ", 13), cell("WRITE", 13), text("BUSY")}) |
                       color(colors_.muted));
        const auto shown = std::min<std::size_t>(disk.devices.size(), 3);
        for (std::size_t index = 0; index < shown; ++index) {
            const auto& device = disk.devices[index];
            const auto& rate = device.rate;
            rows.push_back(hbox({cell(" " + safe_text(device.name), 12),
                                 cell(rate ? bytes(rate->read_bytes_s, true) : "—", 13),
                                 cell(rate ? bytes(rate->write_bytes_s, true) : "—", 13),
                                 text(rate ? number(rate->active_percent, 0) + "%" : "—")}));
        }
        rows.push_back(text(" " + std::to_string(disk.filesystems.size()) + " local mounts · Tab for details") |
                       color(colors_.muted));
        return panel("STORAGE", vbox(std::move(rows)), std::to_string(disk.devices.size()) + " devices");
    }

    Element network_panel() const {
        const auto* interface = network();
        if (!interface) {
            return panel("NETWORK", text(" No visible interfaces") | color(colors_.muted));
        }
        std::vector<std::optional<double>> down, up;
        double down_max = 1, up_max = 1;
        for (const auto& point : view.history) {
            const auto found = point.network.find(interface->name);
            if (found == point.network.end()) {
                down.push_back(std::nullopt);
                up.push_back(std::nullopt);
                continue;
            }
            down.push_back(found->second.download_bytes_s);
            up.push_back(found->second.upload_bytes_s);
            down_max = std::max(down_max, *down.back());
            up_max = std::max(up_max, *up.back());
        }
        const auto& rate = interface->rate;
        return panel("NETWORK", vbox({
            metric("↓ Download", rate ? bytes(rate->download_bytes_s, true) : "—"),
            chart(std::move(down), down_max, colors_.accent, 2),
            metric("↑ Upload", rate ? bytes(rate->upload_bytes_s, true) : "—"),
            chart(std::move(up), up_max, colors_.secondary, 2),
        }), safe_text(interface->name) + " [ ]");
    }

    std::size_t row_count() const {
        if (!view.latest) {
            return 0;
        }
        switch (tab) {
        case Tab::processes:
            return processes_.size();
        case Tab::storage:
            return view.latest->disk.devices.size() + view.latest->disk.filesystems.size();
        case Tab::gpu: {
            const auto* device = gpu();
            return device && device->processes ? device->processes->size() : 0;
        }
        }
        return 0;
    }

    Element row(std::size_t index, int width) const {
        switch (tab) {
        case Tab::processes: {
            const auto& process = *processes_[index];
            return hbox({cell(" " + std::to_string(process.pid), 10), cell(std::string(1, process.state), 6),
                         cell(measured(process.cpu_percent, "%", 1), 11),
                         cell(process.resident_bytes ? bytes(*process.resident_bytes) : "—", 13),
                         cell(std::to_string(process.threads), 9), text(safe_text(process.name)) | xflex});
        }
        case Tab::storage: {
            const auto& disk = view.latest->disk;
            if (index < disk.devices.size()) {
                const auto& device = disk.devices[index];
                const auto& rate = device.rate;
                return hbox({cell(" Device", 9), cell(safe_text(device.name), 18),
                             cell(rate ? bytes(rate->read_bytes_s, true) : "—", 14),
                             cell(rate ? bytes(rate->write_bytes_s, true) : "—", 14),
                             text((rate ? number(rate->active_percent, 1) + "% busy" : "—") +
                                  "  ·  " + std::to_string(device.counters.in_flight) + " in flight") | xflex});
            }
            const auto& fs = disk.filesystems[index - disk.devices.size()];
            return hbox({cell(" Mount", 9), cell(safe_text(fs.mount), width >= 100 ? 28 : 18),
                         cell(bytes(fs.used) + " used", 14), cell(bytes(fs.available) + " avail", 14),
                         text(bytes(fs.total) + " total  ·  " + safe_text(fs.type) + "  " + safe_text(fs.source)) | xflex});
        }
        case Tab::gpu: {
            const auto& process = (*gpu()->processes)[index];
            std::string kind = process.graphics && process.compute ? "Graphics + compute" :
                               process.graphics ? "Graphics" : "Compute";
            const auto& processes = view.latest->processes;
            const auto local = std::ranges::find_if(processes, [&process](const auto& row) {
                return static_cast<unsigned>(row.pid) == process.pid;
            });
            return hbox({cell(" " + std::to_string(process.pid), 10), cell(std::move(kind), 22),
                         cell(process.memory_bytes ? bytes(*process.memory_bytes) : "—", 13),
                         text(local == processes.end() ? "—" : safe_text(local->name)) | xflex});
        }
        }
        return text("");
    }

    Element details(int width, const Component& input) {
        Elements tabs;
        constexpr std::string_view names[]{"Processes", "Storage", "GPU processes"};
        for (int index = 0; index < 3; ++index) {
            const bool active = index == static_cast<int>(tab);
            auto label = text(" " + std::string(names[index]) + " ") | color(active ? colors_.accent : colors_.muted);
            tabs.push_back(active ? label | bold | bgcolor(colors_.selected) : label);
        }
        const auto count = row_count();
        tabs.push_back(filler());
        tabs.push_back(text(" " + std::to_string(count) + " rows ") | color(colors_.muted));
        Elements lines{hbox(std::move(tabs)), separator() | color(colors_.frame)};
        if (tab == Tab::processes) {
            Element search = searching && input ? input->Render() : text(filter.empty() ? "PID or name" : safe_text(filter));
            lines.push_back(hbox({text(" / ") | color(colors_.accent), std::move(search) | xflex,
                                  text(memory_sort ? " m RAM ↓  c CPU " : " c CPU ↓  m RAM ") | color(colors_.muted)}));
            lines.push_back(hbox({cell(" PID", 10), cell("STATE", 6), cell("CPU", 11),
                                  cell("RESIDENT", 13), cell("THREADS", 9), text("COMMAND")})
                            | color(colors_.muted) | bold);
        } else if (tab == Tab::gpu) {
            lines.push_back(hbox({cell(" PID", 10), cell("CONTEXT", 22), cell("VRAM", 13), text("COMMAND")})
                            | color(colors_.muted) | bold);
        } else {
            lines.push_back(text(" TYPE     DEVICE / MOUNT       READ / USED   WRITE / AVAIL   ACTIVITY / CAPACITY") |
                            color(colors_.muted));
        }
        if (count == 0) {
            lines.push_back(text(tab == Tab::gpu ? " No GPU processes reported" :
                                 tab == Tab::storage ? " No storage devices or local mounts" : " No matching processes")
                            | color(colors_.muted));
        }
        move(0);
        const int first = std::max(0, cursor_ - visible_rows_ + 1);
        for (int index = first; index < first + visible_rows_ && index < static_cast<int>(count); ++index) {
            auto line = row(index, width);
            if (index == cursor_) {
                line = line | bgcolor(colors_.selected) | bold;
            }
            lines.push_back(std::move(line));
        }
        lines.push_back(filler());
        return vbox(std::move(lines)) | borderStyled(ROUNDED, colors_.frame) | bgcolor(colors_.surface);
    }

    Element help_panel() const {
        return panel("KEYBOARD SHORTCUTS", vbox({
            metric("Tab / Shift+Tab", "Switch detail panel"),
            metric("↑ / ↓ · PgUp / PgDn · Home / End", "Navigate rows"),
            metric("/ · Enter / Esc", "Filter process names or PIDs · finish editing"),
            metric("Ctrl+U", "Clear the active filter"),
            metric("c / m", "Sort processes by CPU / resident memory"),
            metric("0–5", "Overview / CPU / memory / GPU / storage / network"),
            metric("[ / ] · n", "Select network interface · automatic"),
            metric("g · k", "Next GPU · next logical CPU page"),
            metric("Space", "Pause / resume sampling"),
            metric("+ / −", "Speed up / slow down sampling"),
            metric("t", "Cycle color themes"),
            metric("? / Esc · q", "Close help · quit Pulse"),
        }));
    }

    Palette colors_;
    std::vector<const ProcessSample*> processes_;
    int cursor_{};
    int visible_rows_{5};

public:
    void set_theme(Theme theme) { colors_ = palette(theme); }
};

} // namespace

std::optional<Theme> parse_theme(std::string_view name) {
    if (name == "aurora") return Theme::aurora;
    if (name == "amber") return Theme::amber;
    if (name == "mono") return Theme::mono;
    return std::nullopt;
}

std::size_t render_dashboard_frame(const SnapshotView& view, int width, int height) {
    Dashboard dashboard(Theme::aurora);
    dashboard.update(view);
    auto screen = Screen::Create(Dimension::Fixed(width), Dimension::Fixed(height));
    Render(screen, dashboard.render(width, height));
    return screen.ToString().size();
}

void run_terminal(SnapshotStore& store, SamplingOptions options, Theme theme, Scheduler::Observer observer,
                  std::function<bool()> stop_requested) {
    auto screen = ScreenInteractive::FullscreenAlternateScreen();
    screen.TrackMouse(false);
    screen.ForceHandleCtrlC(false);
    Dashboard dashboard(theme);
    dashboard.interval = options.interval;
    InputOption input_options;
    input_options.multiline = false;
    input_options.on_change = [&] { dashboard.update_processes(); };
    auto input = Input(&dashboard.filter, "PID or name", input_options);
    auto component = Renderer(input, [&] {
        const auto terminal = Terminal::Size();
        return dashboard.render(terminal.dimx, terminal.dimy, input);
    });
    Scheduler scheduler(store, options, std::move(observer));
    component = CatchEvent(component, [&](Event event) {
        if (event == Event::CtrlC) {
            screen.Exit();
            return true;
        }
        if (event == Event::Custom) {
            return true;
        }
        if (dashboard.searching) {
            if (event == Event::Escape || event == Event::Return) {
                dashboard.searching = false;
                return true;
            }
            if (event == Event::CtrlU) {
                dashboard.filter.clear();
                dashboard.update_processes();
                return true;
            }
            return false;
        }
        if (event == Event::Character('q')) {
            screen.Exit();
            return true;
        }
        if (event == Event::Character('?') || (dashboard.help && event == Event::Escape)) {
            dashboard.help = !dashboard.help;
            return true;
        }
        if (dashboard.help) {
            return false;
        }
        if (event == Event::ArrowDown) dashboard.move(1);
        else if (event == Event::ArrowUp) dashboard.move(-1);
        else if (event == Event::PageDown) dashboard.move(dashboard.page_size());
        else if (event == Event::PageUp) dashboard.move(-dashboard.page_size());
        else if (event == Event::Home) dashboard.jump(false);
        else if (event == Event::End) dashboard.jump(true);
        else if (event == Event::Tab) dashboard.change_tab(1);
        else if (event == Event::TabReverse) dashboard.change_tab(-1);
        else if (event == Event::Character('/')) {
            dashboard.tab = Tab::processes;
            dashboard.searching = true;
            input->TakeFocus();
        } else if (event == Event::Character('c') || event == Event::Character('m')) {
            dashboard.memory_sort = event == Event::Character('m');
            dashboard.tab = Tab::processes;
            dashboard.update_processes();
            dashboard.jump(false);
        } else if (event == Event::Character('[')) dashboard.cycle_network(-1);
        else if (event == Event::Character(']')) dashboard.cycle_network(1);
        else if (event == Event::Character('n')) dashboard.network_name.clear();
        else if (event == Event::Character('g')) dashboard.cycle_gpu();
        else if (event == Event::Character('k')) ++dashboard.core_page;
        else if (event == Event::Character(' ')) {
            dashboard.paused = !dashboard.paused;
            scheduler.set_paused(dashboard.paused);
        } else if (event == Event::Character('+') || event == Event::Character('-')) {
            const auto next = event == Event::Character('+') ? dashboard.interval - 250ms : dashboard.interval + 250ms;
            dashboard.interval = std::clamp(next, 100ms, 60000ms);
            scheduler.set_interval(dashboard.interval);
        } else if (event == Event::Character('t')) {
            theme = static_cast<Theme>((static_cast<int>(theme) + 1) % 3);
            dashboard.set_theme(theme);
        } else if (event.is_character() && event.character().size() == 1 &&
                   event.character()[0] >= '0' && event.character()[0] <= '5') {
            dashboard.expanded_meter = event.character()[0] - '0';
        } else {
            return true;
        }
        return true;
    });
    {
        Loop loop(&screen, component);
        auto dimensions = Terminal::Size();
        while (!loop.HasQuitted()) {
            if (auto next = store.view_after(dashboard.view.latest ? dashboard.view.latest->sequence : 0)) {
                dashboard.update(std::move(*next));
                screen.PostEvent(Event::Custom);
            }
            const auto size = Terminal::Size();
            if (size.dimx != dimensions.dimx || size.dimy != dimensions.dimy) {
                dimensions = size;
                screen.PostEvent(Event::Custom);
            }
            if ((stop_requested && stop_requested()) || store.wait_for_finish(0ms)) {
                screen.Exit();
            }
            loop.RunOnce();
            if (!loop.HasQuitted()) {
                store.wait_for_update(dashboard.view.latest ? dashboard.view.latest->sequence : 0, 25ms);
            }
        }
    }
    scheduler.stop();
    store.rethrow_if_failed();
}

} // namespace pulse
