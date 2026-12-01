#pragma once

#include <string>
#include <string_view>

#include "core/models.hpp"

namespace salad {

/// Strips ANSI CSI/escape sequences from a log line.
std::string strip_ansi(std::string_view input);

/// Converts a hashrate value + unit (H/s, kH/s, MH/s, GH/s, TH/s, PH/s) to TH/s.
double normalize_hashrate_to_ths(double value, std::string_view unit);

/// Result of parsing a single ForgeMiner stdout/stderr line.
struct ForgeParseResult {
    bool has_stats = false;
    double hashrate_ths = 0.0;
    uint64_t shares_accepted = 0;
    uint64_t shares_stale = 0;
    uint64_t shares_rejected = 0;
    double power_w = 0.0;
    double temp_c = 0.0;

    bool has_error = false;
    std::string error_message;
};

/// Parses a single ForgeMiner output line (handles ANSI codes).
ForgeParseResult parse_forge_line(std::string_view raw_line);

/// Applies a parsed line result onto an existing WorkerTelemetry struct.
void apply_forge_parse(const ForgeParseResult& parsed, WorkerTelemetry& telemetry);

}  // namespace salad
