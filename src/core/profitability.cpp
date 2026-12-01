#include "core/profitability.hpp"

namespace salad {

double compute_usd_per_ths_hr(double daily_emission_prl,
                              double prl_price_usd,
                              double network_hashrate_ths) {
    if (network_hashrate_ths <= 0.0 || daily_emission_prl < 0.0 || prl_price_usd < 0.0) {
        return 0.0;
    }
    return (daily_emission_prl * prl_price_usd) / (24.0 * network_hashrate_ths);
}

bool evaluate_worker(WorkerRecord& worker,
                     const PearlNetworkStats& net_stats,
                     const WatchdogConfig& cfg,
                     bool advance_watchdog_counter) {
    worker.hourly_rev_usd = worker.telemetry.hashrate_ths * net_stats.usd_per_ths_hr;
    worker.net_hourly_usd = worker.hourly_rev_usd - worker.hourly_cost_usd;

    if (worker.status == WorkerStatus::Reallocating) {
        return false;
    }

    if (worker.telemetry.uptime_sec < cfg.warmup_sec) {
        worker.status = WorkerStatus::Warmup;
        if (advance_watchdog_counter) {
            worker.consecutive_fails = 0;
        }
        return false;
    }

    const double required_rev = worker.hourly_cost_usd * cfg.min_margin;
    const bool is_zero = (worker.telemetry.hashrate_ths <= 0.0);
    const bool is_low = (!is_zero && worker.hourly_cost_usd > 0.0 && worker.hourly_rev_usd < required_rev);

    if (is_zero || is_low) {
        worker.status = is_zero ? WorkerStatus::ZeroHash : WorkerStatus::LowHash;
        if (advance_watchdog_counter) {
            worker.consecutive_fails += 1;
        }
    } else {
        worker.status = WorkerStatus::Profitable;
        if (advance_watchdog_counter) {
            worker.consecutive_fails = 0;
        }
    }

    return worker.consecutive_fails >= cfg.max_consecutive_fails;
}

}  // namespace salad
