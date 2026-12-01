#include "core/salad_api.hpp"

#include <ctime>
#include <nlohmann/json.hpp>

#include "core/gpu_utils.hpp"
#include "core/http_client.hpp"
#include "core/profitability.hpp"

namespace salad {

std::optional<PearlNetworkStats> fetch_pearl_network_stats(std::string* out_error) {
    auto rates_resp = http_get("https://pool.kryptex.com/api/v1/rates",
                               {{"accept", "application/json"}});
    if (!rates_resp.ok()) {
        if (out_error) {
            *out_error = "Kryptex rates HTTP " + std::to_string(rates_resp.status_code) +
                         (rates_resp.error.empty() ? "" : (": " + rates_resp.error));
        }
        return std::nullopt;
    }

    auto info_resp = http_get("https://pool.kryptex.com/prl/api/v1/pool/info",
                              {{"accept", "application/json"}});
    if (!info_resp.ok()) {
        if (out_error) {
            *out_error = "Kryptex pool info HTTP " + std::to_string(info_resp.status_code) +
                         (info_resp.error.empty() ? "" : (": " + info_resp.error));
        }
        return std::nullopt;
    }

    try {
        auto rates_j = nlohmann::json::parse(rates_resp.body);
        auto info_j = nlohmann::json::parse(info_resp.body);

        double prl_price = 0.0;
        if (rates_j.contains("crypto") && rates_j["crypto"].contains("PRL")) {
            prl_price = rates_j["crypto"]["PRL"].get<double>();
        } else if (rates_j.contains("crypto") && rates_j["crypto"].contains("prl")) {
            prl_price = rates_j["crypto"]["prl"].get<double>();
        }

        double net_hash_hs = info_j.value("net_hashrate", 0.0);
        double net_hash_ths = net_hash_hs / 1e12;
        double block_time = info_j.value("block_time", 0.0);
        double block_reward = info_j.value("block_reward", 0.0);
        double daily_emission = (block_time > 0.0) ? (86400.0 / block_time) * block_reward : 0.0;

        if (prl_price <= 0.0 || net_hash_ths <= 0.0 || daily_emission <= 0.0) {
            if (out_error) *out_error = "Kryptex returned incomplete PRL metrics";
            return std::nullopt;
        }

        PearlNetworkStats stats;
        stats.prl_price_usd = prl_price;
        stats.network_hashrate_ths = net_hash_ths;
        stats.daily_emission_prl = daily_emission;
        stats.usd_per_ths_hr = compute_usd_per_ths_hr(daily_emission, prl_price, net_hash_ths);
        stats.last_updated_epoch = static_cast<int64_t>(std::time(nullptr));
        stats.is_live = true;
        return stats;
    } catch (const std::exception& e) {
        if (out_error) *out_error = std::string("Kryptex JSON parse error: ") + e.what();
        return std::nullopt;
    }
}

std::unordered_map<std::string, double> fetch_salad_gpu_prices(
    const std::string& org,
    const std::string& api_key,
    const std::string& priority,
    std::string* out_error) {
    if (org.empty() || api_key.empty()) {
        if (out_error) *out_error = "SALAD_ORG or SALAD_API_KEY is empty";
        return {};
    }

    std::string url = "https://api.salad.com/api/public/organizations/" + org + "/gpu-classes";
    auto resp = http_get(url, {{"Salad-Api-Key", api_key}, {"accept", "application/json"}});
    if (!resp.ok()) {
        if (out_error) {
            *out_error = "Salad gpu-classes HTTP " + std::to_string(resp.status_code) +
                         (resp.error.empty() ? "" : (": " + resp.error));
        }
        return {};
    }

    try {
        auto j = nlohmann::json::parse(resp.body);
        return parse_salad_gpu_classes_prices(j, priority);
    } catch (const std::exception& e) {
        if (out_error) *out_error = std::string("Salad gpu-classes JSON error: ") + e.what();
        return {};
    }
}

std::unordered_map<std::string, std::string> fetch_salad_instances(
    const std::string& org,
    const std::string& project,
    const std::string& group,
    const std::string& api_key,
    std::string* out_error) {
    std::unordered_map<std::string, std::string> map;
    if (org.empty() || project.empty() || group.empty() || api_key.empty()) {
        if (out_error) *out_error = "Missing Salad org/project/group/api_key";
        return map;
    }

    std::string url = "https://api.salad.com/api/public/organizations/" + org +
                      "/projects/" + project + "/containers/" + group + "/instances";
    auto resp = http_get(url, {{"Salad-Api-Key", api_key}, {"accept", "application/json"}});
    if (!resp.ok()) {
        if (out_error) {
            *out_error = "Salad instances HTTP " + std::to_string(resp.status_code) +
                         (resp.error.empty() ? "" : (": " + resp.error));
        }
        return map;
    }

    try {
        auto j = nlohmann::json::parse(resp.body);
        const nlohmann::json* arr = nullptr;
        if (j.is_array()) arr = &j;
        else if (j.contains("instances") && j["instances"].is_array()) arr = &j["instances"];
        else if (j.contains("items") && j["items"].is_array()) arr = &j["items"];

        if (!arr) return map;
        for (const auto& inst : *arr) {
            if (!inst.is_object()) continue;
            std::string instance_id = inst.value("id", "");
            std::string machine_id = inst.value("machine_id", "");
            if (!instance_id.empty() && !machine_id.empty()) {
                map[machine_id] = instance_id;
                map[sanitize_machine_id_12(machine_id)] = instance_id;
            }
        }
    } catch (const std::exception& e) {
        if (out_error) *out_error = std::string("Salad instances JSON error: ") + e.what();
    }
    return map;
}

bool reallocate_salad_instance(
    const std::string& org,
    const std::string& project,
    const std::string& group,
    const std::string& instance_id,
    const std::string& api_key,
    std::string* out_error) {
    if (org.empty() || project.empty() || group.empty() || instance_id.empty() || api_key.empty()) {
        if (out_error) *out_error = "Missing Salad org/project/group/instance_id/api_key";
        return false;
    }

    std::string url = "https://api.salad.com/api/public/organizations/" + org +
                      "/projects/" + project + "/containers/" + group +
                      "/instances/" + instance_id + "/reallocate";
    auto resp = http_post(url, "", {{"Salad-Api-Key", api_key}, {"accept", "application/json"}});
    if (!resp.ok()) {
        if (out_error) {
            *out_error = "Salad reallocate HTTP " + std::to_string(resp.status_code) +
                         (resp.error.empty() ? "" : (": " + resp.error));
        }
        return false;
    }
    return true;
}

std::unordered_map<std::string, KryptexWorkerInfo> fetch_kryptex_workers(
    const std::string& wallet,
    std::string* out_error) {
    std::unordered_map<std::string, KryptexWorkerInfo> out;
    if (wallet.empty()) return out;

    std::string url = "https://pool.kryptex.com/prl/api/v3/miner/workers/" + wallet;
    auto resp = http_get(url, {{"accept", "application/json"}});
    if (!resp.ok()) {
        if (out_error) {
            *out_error = "Kryptex workers HTTP " + std::to_string(resp.status_code) +
                         (resp.error.empty() ? "" : (": " + resp.error));
        }
        return out;
    }

    try {
        auto j = nlohmann::json::parse(resp.body);
        if (!j.contains("results") || !j["results"].is_array()) return out;

        const int64_t now_ms = static_cast<int64_t>(std::time(nullptr)) * 1000LL;
        for (const auto& item : j["results"]) {
            if (!item.is_object()) continue;
            KryptexWorkerInfo info;
            info.worker_name = item.value("worker", "");
            if (info.worker_name.empty()) continue;
            info.status = item.value("status", "offline");
            info.valid_shares = item.value("valid", uint64_t{0});
            info.stale_shares = item.value("stale", uint64_t{0});
            info.invalid_shares = item.value("invalid", uint64_t{0});

            double hash_hs = 0.0;
            if (item.contains("avg_hashrate_30m")) {
                const auto& hval = item["avg_hashrate_30m"];
                if (hval.is_string()) {
                    try { hash_hs = std::stod(hval.get<std::string>()); } catch (...) {}
                } else if (hval.is_number()) {
                    hash_hs = hval.get<double>();
                }
            }
            info.hashrate_ths = (info.status == "online") ? (hash_hs / 1e12) : 0.0;

            int64_t opened_ms = item.value("opened_at", int64_t{0});
            if (opened_ms > 0 && now_ms > opened_ms) {
                info.uptime_sec = static_cast<uint64_t>((now_ms - opened_ms) / 1000LL);
            }

            auto insert_if_better = [&](const std::string& key) {
                auto it = out.find(key);
                if (it == out.end() || (it->second.status != "online" && info.status == "online")) {
                    out[key] = info;
                }
            };
            insert_if_better(info.worker_name);
            if (auto pos = info.worker_name.rfind('_'); pos != std::string::npos && pos + 1 < info.worker_name.size()) {
                insert_if_better(info.worker_name.substr(pos + 1));
            }
        }
    } catch (const std::exception& e) {
        if (out_error) *out_error = std::string("Kryptex workers JSON error: ") + e.what();
    }
    return out;
}

}  // namespace salad
