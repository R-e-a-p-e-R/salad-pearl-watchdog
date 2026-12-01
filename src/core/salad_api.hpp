#pragma once

#include <optional>
#include <string>
#include <unordered_map>

#include "core/models.hpp"

namespace salad {

/// Fetches live Pearl (PRL) price, network hashrate, and daily emission from Kryptex Pool API.
std::optional<PearlNetworkStats> fetch_pearl_network_stats(std::string* out_error = nullptr);

/// Fetches SaladCloud GPU class prices for the given org and priority (e.g. "batch").
std::unordered_map<std::string, double> fetch_salad_gpu_prices(
    const std::string& org,
    const std::string& api_key,
    const std::string& priority = "batch",
    std::string* out_error = nullptr);

/// Fetches SaladCloud container group instances and maps machine_id -> instance_id.
/// Also indexes 12-char sanitized machine IDs for convenience.
std::unordered_map<std::string, std::string> fetch_salad_instances(
    const std::string& org,
    const std::string& project,
    const std::string& group,
    const std::string& api_key,
    std::string* out_error = nullptr);

struct KryptexWorkerInfo {
    std::string worker_name;
    std::string status;
    double hashrate_ths = 0.0;
    uint64_t valid_shares = 0;
    uint64_t stale_shares = 0;
    uint64_t invalid_shares = 0;
    uint64_t uptime_sec = 0;
};

/// Fetches live worker stats from Kryptex Pool API v3 for a wallet address.
/// Returns map keyed by 12-char machine suffix (or full worker name).
std::unordered_map<std::string, KryptexWorkerInfo> fetch_kryptex_workers(
    const std::string& wallet,
    std::string* out_error = nullptr);

/// Calls SaladCloud Reallocate API for a specific instance_id.
bool reallocate_salad_instance(
    const std::string& org,
    const std::string& project,
    const std::string& group,
    const std::string& instance_id,
    const std::string& api_key,
    std::string* out_error = nullptr);

}  // namespace salad
