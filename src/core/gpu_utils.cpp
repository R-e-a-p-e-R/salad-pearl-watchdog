#include "core/gpu_utils.hpp"

#include <algorithm>
#include <cctype>

namespace salad {

static bool starts_with_ci(std::string_view str, std::string_view prefix) {
    if (str.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(str[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

std::string sanitize_gpu_name(std::string_view raw_name) {
    std::string_view s = raw_name;
    // Trim leading whitespace
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    if (starts_with_ci(s, "NVIDIA ")) {
        s.remove_prefix(7);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    if (starts_with_ci(s, "GeForce ")) {
        s.remove_prefix(8);
    }

    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            out.push_back(c);
        }
    }
    return out;
}

std::string sanitize_machine_id_12(std::string_view raw_id) {
    std::string cleaned;
    cleaned.reserve(raw_id.size());
    for (char c : raw_id) {
        if (c != '-' && !std::isspace(static_cast<unsigned char>(c))) {
            cleaned.push_back(c);
        }
    }
    if (cleaned.size() > 12) {
        cleaned.resize(12);
    }
    return cleaned;
}

std::string build_worker_name(std::string_view raw_gpu, std::string_view raw_machine_id) {
    std::string gpu = sanitize_gpu_name(raw_gpu);
    if (gpu.empty()) gpu = "GPU";
    std::string id12 = sanitize_machine_id_12(raw_machine_id);
    if (id12.empty()) id12 = "unknown";
    return gpu + "_" + id12;
}

const std::unordered_map<std::string, double>& default_gpu_price_map() {
    static const std::unordered_map<std::string, double> kFallback = {
        {"RTX5090", 0.25},
        {"RTX5090D", 0.22},
        {"RTX4090", 0.16},
        {"RTX4090D", 0.15},
        {"RTX5080", 0.15},
        {"RTX4080", 0.11},
        {"RTX3090Ti", 0.10},
        {"RTX5070Ti", 0.10},
        {"RTX3090", 0.09},
        {"RTX4070TiSuper", 0.09},
        {"RTX5070", 0.08},
        {"RTX4060Ti", 0.08},
    };
    return kFallback;
}

static double extract_price_value(const nlohmann::json& val) {
    if (val.is_number()) return val.get<double>();
    if (val.is_string()) {
        try {
            return std::stod(val.get<std::string>());
        } catch (...) {
            return 0.0;
        }
    }
    return 0.0;
}

static std::string to_lower_copy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::unordered_map<std::string, double> parse_salad_gpu_classes_prices(
    const nlohmann::json& json_body,
    std::string_view priority) {
    std::unordered_map<std::string, double> prices;
    const nlohmann::json* items = nullptr;

    if (json_body.is_array()) {
        items = &json_body;
    } else if (json_body.is_object()) {
        if (json_body.contains("items") && json_body["items"].is_array()) {
            items = &json_body["items"];
        } else if (json_body.contains("gpu_classes") && json_body["gpu_classes"].is_array()) {
            items = &json_body["gpu_classes"];
        }
    }
    if (!items) return prices;

    std::string target_prio = to_lower_copy(priority);

    for (const auto& cls : *items) {
        if (!cls.is_object()) continue;
        std::string name = cls.value("name", "");
        if (name.empty()) continue;
        std::string key = sanitize_gpu_name(name);
        if (key.empty()) continue;

        double found_price = 0.0;
        if (cls.contains("prices") && cls["prices"].is_array()) {
            for (const auto& p : cls["prices"]) {
                if (!p.is_object()) continue;
                std::string prio = to_lower_copy(p.value("priority", ""));
                if (prio == target_prio) {
                    found_price = extract_price_value(p.contains("price") ? p["price"] : nlohmann::json{});
                    break;
                }
            }
        }
        if (found_price > 0.0) {
            prices[key] = found_price;
        }
    }
    return prices;
}

double lookup_gpu_hourly_cost(
    std::string_view gpu_name,
    const std::unordered_map<std::string, double>& live_prices) {
    std::string key = sanitize_gpu_name(gpu_name);
    if (key.empty()) return 0.0;

    // Exact match in live prices
    if (auto it = live_prices.find(key); it != live_prices.end()) {
        return it->second;
    }
    // Case-insensitive match in live prices
    std::string lower_key = to_lower_copy(key);
    for (const auto& [k, v] : live_prices) {
        if (to_lower_copy(k) == lower_key) {
            return v;
        }
    }
    // Fallback price map
    const auto& fb = default_gpu_price_map();
    if (auto it = fb.find(key); it != fb.end()) {
        return it->second;
    }
    for (const auto& [k, v] : fb) {
        if (to_lower_copy(k) == lower_key) {
            return v;
        }
    }
    return 0.0;
}

}  // namespace salad
