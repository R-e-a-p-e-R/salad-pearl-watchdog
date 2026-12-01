#pragma once

#include <cstdint>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace salad {

struct WorkerTelemetry {
    std::string machine_id;
    std::string worker_name;
    std::string gpu_name;
    double hashrate_ths = 0.0;
    uint64_t shares_accepted = 0;
    uint64_t shares_stale = 0;
    uint64_t shares_rejected = 0;
    double power_w = 0.0;
    double temp_c = 0.0;
    uint64_t uptime_sec = 0;
    std::string last_error;
};

inline void to_json(nlohmann::json& j, const WorkerTelemetry& t) {
    j = nlohmann::json{
        {"machine_id", t.machine_id},
        {"worker_name", t.worker_name},
        {"gpu_name", t.gpu_name},
        {"hashrate_ths", t.hashrate_ths},
        {"shares_accepted", t.shares_accepted},
        {"shares_stale", t.shares_stale},
        {"shares_rejected", t.shares_rejected},
        {"power_w", t.power_w},
        {"temp_c", t.temp_c},
        {"uptime_sec", t.uptime_sec},
        {"last_error", t.last_error},
    };
}

inline void from_json(const nlohmann::json& j, WorkerTelemetry& t) {
    t.machine_id = j.value("machine_id", "");
    t.worker_name = j.value("worker_name", "");
    t.gpu_name = j.value("gpu_name", "");
    t.hashrate_ths = j.value("hashrate_ths", 0.0);
    t.shares_accepted = j.value("shares_accepted", uint64_t{0});
    t.shares_stale = j.value("shares_stale", uint64_t{0});
    t.shares_rejected = j.value("shares_rejected", uint64_t{0});
    t.power_w = j.value("power_w", 0.0);
    t.temp_c = j.value("temp_c", 0.0);
    t.uptime_sec = j.value("uptime_sec", uint64_t{0});
    t.last_error = j.value("last_error", "");
}

enum class WorkerStatus {
    Warmup,
    Profitable,
    LowHash,
    ZeroHash,
    Reallocating
};

inline const char* status_to_string(WorkerStatus s) {
    switch (s) {
        case WorkerStatus::Warmup: return "WARMUP";
        case WorkerStatus::Profitable: return "PROFITABLE";
        case WorkerStatus::LowHash: return "LOW HASH";
        case WorkerStatus::ZeroHash: return "0 H/S";
        case WorkerStatus::Reallocating: return "REALLOCATING";
    }
    return "UNKNOWN";
}

struct WorkerRecord {
    WorkerTelemetry telemetry;
    std::string instance_id;
    double hourly_cost_usd = 0.0;
    double hourly_rev_usd = 0.0;
    double net_hourly_usd = 0.0;
    WorkerStatus status = WorkerStatus::Warmup;
    int consecutive_fails = 0;
    int64_t last_seen_epoch = 0;
    int64_t last_check_epoch = 0;
    int64_t reallocate_started_epoch = 0;
};

struct WatchdogConfig {
    std::string salad_api_key;
    std::string salad_org = "miner-ops";
    std::string salad_project = "default";
    std::string salad_group;
    std::string salad_priority = "batch";
    std::string kryptex_wallet = "krxXWQJQPQ";
    double min_margin = 1.00;
    uint64_t warmup_sec = 90;
    uint64_t check_interval_sec = 60;
    int max_consecutive_fails = 2;
    int listen_port = 8080;
    bool auto_reallocate_enabled = false;
    bool dry_run_mode = true;
    bool enable_tunnel = false;

    bool load_from_file(const std::string& path) {
        std::ifstream ifs(path);
        if (!ifs.is_open()) return false;
        try {
            nlohmann::json j;
            ifs >> j;
            salad_api_key = j.value("SALAD_API_KEY", salad_api_key);
            salad_org = j.value("SALAD_ORG", salad_org);
            salad_project = j.value("SALAD_PROJECT", salad_project);
            salad_group = j.value("SALAD_GROUP", salad_group);
            salad_priority = j.value("SALAD_PRIORITY", salad_priority);
            kryptex_wallet = j.value("KRYPTEX_WALLET", kryptex_wallet);
            min_margin = j.value("MIN_MARGIN", min_margin);
            warmup_sec = j.value("WARMUP_SEC", warmup_sec);
            check_interval_sec = j.value("CHECK_INTERVAL_SEC", check_interval_sec);
            max_consecutive_fails = j.value("MAX_CONSECUTIVE_FAILS", max_consecutive_fails);
            listen_port = j.value("LISTEN_PORT", listen_port);
            auto_reallocate_enabled = j.value("AUTO_REALLOCATE", auto_reallocate_enabled);
            dry_run_mode = j.value("DRY_RUN", dry_run_mode);
            enable_tunnel = j.value("ENABLE_TUNNEL", enable_tunnel);
            return true;
        } catch (...) {
            return false;
        }
    }

    bool save_to_file(const std::string& path) const {
        std::ofstream ofs(path);
        if (!ofs.is_open()) return false;
        nlohmann::json j = {
            {"SALAD_API_KEY", salad_api_key},
            {"SALAD_ORG", salad_org},
            {"SALAD_PROJECT", salad_project},
            {"SALAD_GROUP", salad_group},
            {"SALAD_PRIORITY", salad_priority},
            {"KRYPTEX_WALLET", kryptex_wallet},
            {"MIN_MARGIN", min_margin},
            {"WARMUP_SEC", warmup_sec},
            {"CHECK_INTERVAL_SEC", check_interval_sec},
            {"MAX_CONSECUTIVE_FAILS", max_consecutive_fails},
            {"LISTEN_PORT", listen_port},
            {"AUTO_REALLOCATE", auto_reallocate_enabled},
            {"DRY_RUN", dry_run_mode},
            {"ENABLE_TUNNEL", enable_tunnel},
        };
        ofs << j.dump(2) << '\n';
        return ofs.good();
    }
};

struct PearlNetworkStats {
    double prl_price_usd = 1.642;
    double network_hashrate_ths = 107761768.94;
    double daily_emission_prl = 947166.9;
    double usd_per_ths_hr = 0.0;
    int64_t last_updated_epoch = 0;
    bool is_live = false;
};

enum class LogLevel {
    Info,
    Warn,
    Error,
    Watchdog
};

struct LogEntry {
    std::string timestamp;
    LogLevel level = LogLevel::Info;
    std::string message;
};

}  // namespace salad
