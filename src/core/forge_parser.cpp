#include "core/forge_parser.hpp"

#include <algorithm>
#include <cctype>
#include <regex>

namespace salad {

std::string strip_ansi(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '\x1b') {
            if (i + 1 < input.size() && input[i + 1] == '[') {
                i += 2;
                while (i < input.size()) {
                    unsigned char c = static_cast<unsigned char>(input[i]);
                    ++i;
                    if (c >= 0x40 && c <= 0x7E) {
                        break;
                    }
                }
                continue;
            }
            // Other ESC sequence: skip ESC + next char if any
            i += (i + 1 < input.size()) ? 2 : 1;
            continue;
        }
        if (input[i] != '\r') {
            out.push_back(input[i]);
        }
        ++i;
    }
    return out;
}

double normalize_hashrate_to_ths(double value, std::string_view unit) {
    std::string u;
    u.reserve(unit.size());
    for (char c : unit) {
        u.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (u == "h/s") return value * 1e-12;
    if (u == "kh/s") return value * 1e-9;
    if (u == "mh/s") return value * 1e-6;
    if (u == "gh/s") return value * 1e-3;
    if (u == "th/s") return value;
    if (u == "ph/s") return value * 1e3;
    return value;
}

static std::string trim_copy(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) ++start;
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) --end;
    return std::string(sv.substr(start, end - start));
}

ForgeParseResult parse_forge_line(std::string_view raw_line) {
    ForgeParseResult res;
    std::string line = trim_copy(strip_ansi(raw_line));
    if (line.empty()) return res;

    // Check for error / warning lines first
    if (line.find("[!!]") != std::string::npos ||
        line.find("TLS handshake") != std::string::npos ||
        line.find("no answer over plain TCP") != std::string::npos ||
        line.find("failed:") != std::string::npos ||
        line.find("connection refused") != std::string::npos) {
        res.has_error = true;
        res.error_message = line;
        return res;
    }

    // Parse ForgeMiner GPU status table row:
    // | 0 01:0 5080 16G 231.4 TH/s -- 12 / 0 / 0 1.2 TH/W 190 W 62 45% 2655 / 14801 |
    if (line.front() == '|') {
        // Ignore header row
        if (line.find("Hashrate") != std::string::npos && line.find("PCI") != std::string::npos) {
            return res;
        }

        static const std::regex hashrate_re(
            R"(([0-9]+(?:\.[0-9]+)?)\s*(H/s|kH/s|KH/s|MH/s|GH/s|TH/s|PH/s))",
            std::regex::icase);
        static const std::regex shares_re(R"((\d+)\s*/\s*(\d+)\s*/\s*(\d+))");
        static const std::regex power_temp_re(R"(([0-9]+(?:\.[0-9]+)?)\s*W\s+([0-9]+(?:\.[0-9]+)?)\s*(?:C|°C)?\b)");
        static const std::regex power_only_re(R"(([0-9]+(?:\.[0-9]+)?)\s*W\b)");

        std::smatch hm;
        if (std::regex_search(line, hm, hashrate_re)) {
            res.has_stats = true;
            double val = std::stod(hm[1].str());
            res.hashrate_ths = normalize_hashrate_to_ths(val, hm[2].str());
        }

        std::smatch sm;
        if (std::regex_search(line, sm, shares_re)) {
            res.shares_accepted = std::stoull(sm[1].str());
            res.shares_stale = std::stoull(sm[2].str());
            res.shares_rejected = std::stoull(sm[3].str());
        }

        std::smatch ptm;
        if (std::regex_search(line, ptm, power_temp_re)) {
            res.power_w = std::stod(ptm[1].str());
            res.temp_c = std::stod(ptm[2].str());
        } else {
            std::smatch pm;
            if (std::regex_search(line, pm, power_only_re)) {
                res.power_w = std::stod(pm[1].str());
            }
        }
    }

    return res;
}

void apply_forge_parse(const ForgeParseResult& parsed, WorkerTelemetry& telemetry) {
    if (parsed.has_stats) {
        telemetry.hashrate_ths = parsed.hashrate_ths;
        telemetry.shares_accepted = parsed.shares_accepted;
        telemetry.shares_stale = parsed.shares_stale;
        telemetry.shares_rejected = parsed.shares_rejected;
        telemetry.power_w = parsed.power_w;
        telemetry.temp_c = parsed.temp_c;
        if (parsed.hashrate_ths > 0.0) {
            telemetry.last_error.clear();
        }
    }
    if (parsed.has_error) {
        telemetry.last_error = parsed.error_message;
    }
}

}  // namespace salad
