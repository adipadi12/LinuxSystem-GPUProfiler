#pragma once

#include "pulse/sampler.hpp"

#include <string_view>

namespace pulse {

enum class Theme { aurora, amber, mono };

std::optional<Theme> parse_theme(std::string_view name);
void run_terminal(SnapshotStore& store, SamplingOptions options, Theme theme, Scheduler::Observer observer = {},
                  std::function<bool()> stop_requested = {});
std::size_t render_dashboard_frame(const SnapshotView& view, int width, int height);

} // namespace pulse
