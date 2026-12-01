#pragma once

#include "core/models.hpp"

namespace salad {

/// Computes USD per TH/s per hour:
/// (daily_emission_prl * prl_price_usd) / (24.0 * network_hashrate_ths)
double compute_usd_per_ths_hr(double daily_emission_prl,
                              double prl_price_usd,
                              double network_hashrate_ths);

/// Evaluates a worker's revenue, net profit, status, and watchdog failure counter.
/// If `advance_watchdog_counter` is true (on each CHECK_INTERVAL_SEC tick), increments
/// `consecutive_fails` when failing or resets it to 0 when profitable.
/// Returns true if `consecutive_fails >= cfg.max_consecutive_fails` (reallocation triggered).
bool evaluate_worker(WorkerRecord& worker,
                     const PearlNetworkStats& net_stats,
                     const WatchdogConfig& cfg,
                     bool advance_watchdog_counter);

}  // namespace salad
