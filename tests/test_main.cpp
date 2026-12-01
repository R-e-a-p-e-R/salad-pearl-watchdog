#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "core/forge_parser.hpp"
#include "core/gpu_utils.hpp"
#include "core/models.hpp"
#include "core/profitability.hpp"

using Catch::Approx;

TEST_CASE("ForgeMiner log parser handles ANSI, units, shares, power, temp, and errors", "[forge_parser]") {
    SECTION("ANSI escape code stripping") {
        std::string raw = "\x1b[32m| 0 01:0 5080 16G \x1b[1;36m231.4 TH/s\x1b[0m -- 12 / 0 / 0 1.2 TH/W 190 W 62 45% 2655 / 14801 |";
        std::string clean = salad::strip_ansi(raw);
        REQUIRE(clean == "| 0 01:0 5080 16G 231.4 TH/s -- 12 / 0 / 0 1.2 TH/W 190 W 62 45% 2655 / 14801 |");
    }

    SECTION("0 H/s row") {
        auto res = salad::parse_forge_line("| 0 01:0 5080 16G 0 H/s -- 0 / 0 / 0 0 H/W 45 W 54 0% 2655 / 14801 |");
        REQUIRE(res.has_stats);
        REQUIRE(res.hashrate_ths == Approx(0.0));
        REQUIRE(res.shares_accepted == 0);
        REQUIRE(res.shares_stale == 0);
        REQUIRE(res.shares_rejected == 0);
        REQUIRE(res.power_w == Approx(45.0));
        REQUIRE(res.temp_c == Approx(54.0));
    }

    SECTION("450.2 GH/s normalization to TH/s") {
        auto res = salad::parse_forge_line("| 0 01:0 4070 12G 450.2 GH/s -- 3 / 1 / 0 3.1 GH/W 145 W 59 40% 2400 / 12000 |");
        REQUIRE(res.has_stats);
        REQUIRE(res.hashrate_ths == Approx(0.4502).epsilon(1e-6));
        REQUIRE(res.shares_accepted == 3);
        REQUIRE(res.shares_stale == 1);
        REQUIRE(res.shares_rejected == 0);
        REQUIRE(res.power_w == Approx(145.0));
        REQUIRE(res.temp_c == Approx(59.0));
    }

    SECTION("231.4 TH/s row with ANSI codes") {
        auto res = salad::parse_forge_line(
            "\x1b[32m| 0 01:0 5080 16G 231.4 TH/s -- 12 / 0 / 0 1.2 TH/W 190 W 62 45% 2655 / 14801 |\x1b[0m");
        REQUIRE(res.has_stats);
        REQUIRE(res.hashrate_ths == Approx(231.4));
        REQUIRE(res.shares_accepted == 12);
        REQUIRE(res.shares_stale == 0);
        REQUIRE(res.shares_rejected == 0);
        REQUIRE(res.power_w == Approx(190.0));
        REQUIRE(res.temp_c == Approx(62.0));
    }

    SECTION("Header row is ignored") {
        auto res = salad::parse_forge_line("| # PCI Name Hashrate Pool A / S / R Efficiency Power Temp Fan Clocks |");
        REQUIRE_FALSE(res.has_stats);
        REQUIRE_FALSE(res.has_error);
    }

    SECTION("Pool error lines are captured") {
        auto err1 = salad::parse_forge_line("[!!] TLS handshake with prl.kryptex.network failed: unexpected end of file");
        REQUIRE(err1.has_error);
        REQUIRE(err1.error_message.find("TLS handshake") != std::string::npos);

        auto err2 = salad::parse_forge_line("[..] prl.kryptex.network:7048: no answer over plain TCP - trying TLS");
        REQUIRE(err2.has_error);
        REQUIRE(err2.error_message.find("no answer over plain TCP") != std::string::npos);
    }
}

TEST_CASE("GPU name sanitization, worker naming, and Salad gpu-classes matching", "[gpu_utils]") {
    SECTION("Sanitization") {
        REQUIRE(salad::sanitize_gpu_name("NVIDIA GeForce RTX 5080") == "RTX5080");
        REQUIRE(salad::sanitize_gpu_name("NVIDIA GeForce RTX 4070 Ti Super") == "RTX4070TiSuper");
        REQUIRE(salad::sanitize_gpu_name("RTX 5090 D") == "RTX5090D");
    }

    SECTION("Worker name formatting") {
        REQUIRE(salad::build_worker_name("NVIDIA GeForce RTX 5080", "a1b2c3d4-e5f6-7890-abcd-ef1234567890") ==
                "RTX5080_a1b2c3d4e5f6");
    }

    SECTION("Salad gpu-classes JSON parsing for batch priority") {
        auto j = nlohmann::json::parse(R"({
            "items": [
                {
                    "id": "gpu-1",
                    "name": "RTX 5080",
                    "prices": [
                        {"priority": "high", "price": "0.35"},
                        {"priority": "batch", "price": "0.14"}
                    ]
                },
                {
                    "id": "gpu-2",
                    "name": "NVIDIA GeForce RTX 4090",
                    "prices": [
                        {"priority": "batch", "price": 0.165}
                    ]
                }
            ]
        })");

        auto prices = salad::parse_salad_gpu_classes_prices(j, "batch");
        REQUIRE(prices.size() == 2);
        REQUIRE(prices["RTX5080"] == Approx(0.14));
        REQUIRE(prices["RTX4090"] == Approx(0.165));

        REQUIRE(salad::lookup_gpu_hourly_cost("NVIDIA GeForce RTX 5080", prices) == Approx(0.14));
        // Fallback map lookup when not present in live prices
        REQUIRE(salad::lookup_gpu_hourly_cost("NVIDIA GeForce RTX 4080", prices) == Approx(0.11));
        REQUIRE(salad::lookup_gpu_hourly_cost("RTX 5090", prices) == Approx(0.25));
    }
}

TEST_CASE("Profitability formula and Watchdog state machine", "[profitability]") {
    salad::PearlNetworkStats net;
    net.daily_emission_prl = 960000.0;
    net.prl_price_usd = 1.50;
    net.network_hashrate_ths = 100000000.0;
    net.usd_per_ths_hr = salad::compute_usd_per_ths_hr(
        net.daily_emission_prl, net.prl_price_usd, net.network_hashrate_ths);

    // (960000 * 1.5) / (24 * 100000000) = 1440000 / 2400000000 = 0.0006 $/TH/s/hr
    REQUIRE(net.usd_per_ths_hr == Approx(0.0006));

    salad::WatchdogConfig cfg;
    cfg.warmup_sec = 90;
    cfg.min_margin = 1.00;
    cfg.max_consecutive_fails = 2;

    salad::WorkerRecord w;
    w.telemetry.worker_name = "RTX5080_a1b2c3d4e5f6";
    w.hourly_cost_usd = 0.15;

    SECTION("Warmup grace period protects 0 H/s node") {
        w.telemetry.uptime_sec = 45;
        w.telemetry.hashrate_ths = 0.0;
        REQUIRE_FALSE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.status == salad::WorkerStatus::Warmup);
        REQUIRE(w.consecutive_fails == 0);
    }

    SECTION("MIN_MARGIN boundary checks") {
        w.telemetry.uptime_sec = 120;
        // At 0.0006 $/TH/hr, 255 TH/s = $0.153/hr (> $0.15 cost)
        w.telemetry.hashrate_ths = 255.0;

        cfg.min_margin = 1.00;
        REQUIRE_FALSE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.status == salad::WorkerStatus::Profitable);
        REQUIRE(w.hourly_rev_usd == Approx(0.153));
        REQUIRE(w.net_hourly_usd == Approx(0.003));
        REQUIRE(w.consecutive_fails == 0);

        // With 5% profit floor (1.05 * 0.15 = $0.1575), $0.153 is LOW HASH
        cfg.min_margin = 1.05;
        REQUIRE_FALSE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.status == salad::WorkerStatus::LowHash);
        REQUIRE(w.consecutive_fails == 1);
    }

    SECTION("Consecutive fail counter triggers at MAX_CONSECUTIVE_FAILS and resets on recovery") {
        w.telemetry.uptime_sec = 150;
        w.telemetry.hashrate_ths = 0.0;

        // Fail 1
        REQUIRE_FALSE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.status == salad::WorkerStatus::ZeroHash);
        REQUIRE(w.consecutive_fails == 1);

        // Recovery before fail 2 resets counter
        w.telemetry.hashrate_ths = 270.0;  // $0.162/hr > $0.15
        REQUIRE_FALSE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.status == salad::WorkerStatus::Profitable);
        REQUIRE(w.consecutive_fails == 0);

        // Two consecutive fails trigger reallocation
        w.telemetry.hashrate_ths = 100.0;  // $0.06/hr < $0.15
        REQUIRE_FALSE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.status == salad::WorkerStatus::LowHash);
        REQUIRE(w.consecutive_fails == 1);

        REQUIRE(salad::evaluate_worker(w, net, cfg, true));
        REQUIRE(w.consecutive_fails == 2);
    }
}
