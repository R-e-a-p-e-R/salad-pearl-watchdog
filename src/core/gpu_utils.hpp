#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <unordered_map>

namespace salad {

/// Strips "NVIDIA ", "GeForce ", spaces, and non-alphanumeric characters.
/// Example: "NVIDIA GeForce RTX 5080" -> "RTX5080"
std::string sanitize_gpu_name(std::string_view raw_name);

/// Strips hyphens/whitespace from machine_id and takes up to 12 characters.
std::string sanitize_machine_id_12(std::string_view raw_id);

/// Builds "<GPU>_<ID12>" worker name.
std::string build_worker_name(std::string_view raw_gpu, std::string_view raw_machine_id);

/// Returns the fallback Lowest Priority ("batch") hourly GPU price map
/// keyed by sanitized GPU name (e.g., "RTX5080" -> 0.15).
const std::unordered_map<std::string, double>& default_gpu_price_map();

/// Parses SaladCloud /gpu-classes JSON and returns sanitized GPU name -> hourly USD price
/// for the requested priority tier (default "batch").
std::unordered_map<std::string, double> parse_salad_gpu_classes_prices(
    const nlohmann::json& json_body,
    std::string_view priority = "batch");

/// Looks up hourly GPU cost in live_prices first, then fallback map.
/// Returns 0.0 if unknown.
double lookup_gpu_hourly_cost(
    std::string_view gpu_name,
    const std::unordered_map<std::string, double>& live_prices);

}  // namespace salad
