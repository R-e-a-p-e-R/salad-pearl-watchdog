#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "core/forge_parser.hpp"
#include "core/gpu_utils.hpp"
#include "core/http_client.hpp"
#include "core/models.hpp"
#include "core/profitability.hpp"
#include "core/salad_api.hpp"

namespace {

std::atomic<bool> g_running{true};
std::atomic<pid_t> g_child_pid{-1};

void handle_signal(int sig) {
    g_running.store(false);
    pid_t pid = g_child_pid.load();
    if (pid > 0) {
        kill(pid, sig);
    }
}

std::string get_env_or(const char* name, const std::string& fallback = "") {
    const char* val = std::getenv(name);
    return (val && *val) ? std::string(val) : fallback;
}

std::string detect_gpu_name() {
    FILE* pipe = popen("nvidia-smi --query-gpu=name --format=csv,noheader 2>/dev/null", "r");
    if (!pipe) {
        return "UNKNOWN_GPU";
    }
    char buf[256];
    std::string result;
    if (fgets(buf, sizeof(buf), pipe) != nullptr) {
        result = buf;
    }
    pclose(pipe);

    while (!result.empty() && (result.back() == '\n' || result.back() == '\r' || result.back() == ' ')) {
        result.pop_back();
    }
    if (result.empty()) return "UNKNOWN_GPU";
    return salad::sanitize_gpu_name(result);
}

std::string detect_machine_id() {
    std::string id = get_env_or("SALAD_MACHINE_ID");
    if (!id.empty()) {
        return id;
    }
    char host[256] = {};
    if (gethostname(host, sizeof(host) - 1) == 0 && host[0] != '\0') {
        return std::string(host);
    }
    return "unknown";
}

std::string find_forge_executable() {
    const std::vector<std::string> candidates = {
        "/opt/forge",
        "/opt/forge/forge",
        "/usr/local/bin/forge",
        "/app/forge",
    };
    for (const auto& path : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec) && access(path.c_str(), X_OK) == 0) {
            return path;
        }
    }
    // Check one level under /opt and /app
    for (const auto& dir : {"/opt", "/app"}) {
        std::error_code ec;
        if (std::filesystem::is_directory(dir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (entry.is_directory(ec)) {
                    auto p = entry.path() / "forge";
                    if (std::filesystem::is_regular_file(p, ec) && access(p.c_str(), X_OK) == 0) {
                        return p.string();
                    }
                }
            }
        }
    }
    // Fallback to PATH lookup via execvp
    return "forge";
}

}  // namespace

int main() {
    std::signal(SIGTERM, handle_signal);
    std::signal(SIGINT, handle_signal);

    const std::string gpu_name = detect_gpu_name();
    const std::string machine_id = detect_machine_id();
    const std::string worker_name = salad::build_worker_name(gpu_name, machine_id);

    const std::string wallet = get_env_or("FORGE_WALLET", "krxXWQJQPQ");
    const std::string pool_ssl = get_env_or("FORGE_POOL_SSL", "ssl://prl.kryptex.network:8048");
    const std::string pool_tcp = get_env_or("FORGE_POOL_TCP", "prl.kryptex.network:7048");
    const std::string dashboard_url = get_env_or("DASHBOARD_URL");

    // Optional standalone failsafe config
    salad::WatchdogConfig local_cfg;
    local_cfg.salad_api_key = get_env_or("SALAD_API_KEY");
    local_cfg.salad_org = get_env_or("SALAD_ORG", "miner-ops");
    local_cfg.salad_project = get_env_or("SALAD_PROJECT", "default");
    local_cfg.salad_group = get_env_or("SALAD_GROUP");
    local_cfg.salad_priority = get_env_or("SALAD_PRIORITY", "batch");
    if (auto v = get_env_or("MIN_MARGIN"); !v.empty()) {
        try { local_cfg.min_margin = std::stod(v); } catch (...) {}
    }
    if (auto v = get_env_or("WARMUP_SEC"); !v.empty()) {
        try { local_cfg.warmup_sec = std::stoull(v); } catch (...) {}
    }
    if (auto v = get_env_or("MAX_CONSECUTIVE_FAILS"); !v.empty()) {
        try { local_cfg.max_consecutive_fails = std::stoi(v); } catch (...) {}
    }

    std::cout << "[salad-agent] Starting worker=" << worker_name
              << " gpu=" << gpu_name
              << " machine_id=" << machine_id << std::endl;

    std::mutex telemetry_mutex;
    salad::WorkerTelemetry telemetry;
    telemetry.machine_id = machine_id;
    telemetry.worker_name = worker_name;
    telemetry.gpu_name = gpu_name;

    const auto start_time = std::chrono::steady_clock::now();

    // Spawn ForgeMiner
    const std::string forge_bin = find_forge_executable();
    std::cout << "[salad-agent] Launching ForgeMiner: " << forge_bin << std::endl;

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        std::perror("[salad-agent] pipe failed");
        return 1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        std::perror("[salad-agent] fork failed");
        return 1;
    }

    if (pid == 0) {
        // Child process
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);

        std::vector<std::string> args_str = {
            forge_bin,
            "--algorithm", "pearlhash",
            "--pool", pool_ssl,
            "--pool", pool_tcp,
            "--wallet", wallet,
            "--worker", worker_name,
        };
        std::vector<char*> argv;
        argv.reserve(args_str.size() + 1);
        for (auto& s : args_str) {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);

        execvp(forge_bin.c_str(), argv.data());
        std::perror("[salad-agent] execvp failed");
        _exit(127);
    }

    // Parent process
    g_child_pid.store(pid);
    close(pipefd[1]);

    // Telemetry + local failsafe thread (every 15 seconds)
    std::thread telemetry_thread([&]() {
        salad::WorkerRecord local_record;
        local_record.hourly_cost_usd = salad::lookup_gpu_hourly_cost(gpu_name, {});
        salad::PearlNetworkStats cached_net;
        int64_t last_net_fetch = 0;
        int64_t last_failsafe_check = 0;

        while (g_running.load()) {
            for (int i = 0; i < 15 && g_running.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
            if (!g_running.load()) break;

            salad::WorkerTelemetry snap;
            {
                std::lock_guard<std::mutex> lock(telemetry_mutex);
                auto now = std::chrono::steady_clock::now();
                telemetry.uptime_sec = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::seconds>(now - start_time).count());
                snap = telemetry;
            }

            bool dashboard_ok = false;
            if (!dashboard_url.empty()) {
                std::string endpoint = dashboard_url;
                while (!endpoint.empty() && endpoint.back() == '/') {
                    endpoint.pop_back();
                }
                endpoint += "/api/heartbeat";

                nlohmann::json payload = snap;
                auto resp = salad::http_post(
                    endpoint,
                    payload.dump(),
                    {{"Content-Type", "application/json"}, {"Accept", "application/json"}},
                    10);
                dashboard_ok = resp.ok();
                if (!dashboard_ok) {
                    std::cerr << "[salad-agent] Heartbeat POST failed (" << endpoint
                              << "): status=" << resp.status_code
                              << " err=" << resp.error << std::endl;
                }
            }

            // Standalone local failsafe if DASHBOARD_URL is unset or unreachable
            if (!dashboard_ok && !local_cfg.salad_api_key.empty() && !local_cfg.salad_group.empty()) {
                int64_t now_epoch = static_cast<int64_t>(std::time(nullptr));
                if (now_epoch - last_net_fetch >= 300 || !cached_net.is_live) {
                    if (auto stats = salad::fetch_pearl_network_stats()) {
                        cached_net = *stats;
                        last_net_fetch = now_epoch;
                    } else if (!cached_net.is_live) {
                        cached_net.usd_per_ths_hr = salad::compute_usd_per_ths_hr(
                            cached_net.daily_emission_prl,
                            cached_net.prl_price_usd,
                            cached_net.network_hashrate_ths);
                    }
                }

                if (now_epoch - last_failsafe_check >= static_cast<int64_t>(local_cfg.check_interval_sec)) {
                    last_failsafe_check = now_epoch;
                    local_record.telemetry = snap;
                    if (salad::evaluate_worker(local_record, cached_net, local_cfg, true)) {
                        std::cerr << "[salad-agent] Local failsafe triggered reallocation for "
                                  << worker_name << " (hashrate=" << snap.hashrate_ths
                                  << " TH/s, fails=" << local_record.consecutive_fails << ")"
                                  << std::endl;
                        std::string err;
                        auto instances = salad::fetch_salad_instances(
                            local_cfg.salad_org, local_cfg.salad_project,
                            local_cfg.salad_group, local_cfg.salad_api_key, &err);
                        std::string inst_id;
                        if (auto it = instances.find(machine_id); it != instances.end()) {
                            inst_id = it->second;
                        } else if (auto it2 = instances.find(salad::sanitize_machine_id_12(machine_id));
                                   it2 != instances.end()) {
                            inst_id = it2->second;
                        }
                        if (!inst_id.empty()) {
                            if (salad::reallocate_salad_instance(
                                    local_cfg.salad_org, local_cfg.salad_project,
                                    local_cfg.salad_group, inst_id, local_cfg.salad_api_key, &err)) {
                                std::cerr << "[salad-agent] Reallocate API succeeded for " << inst_id << std::endl;
                                local_record.status = salad::WorkerStatus::Reallocating;
                            } else {
                                std::cerr << "[salad-agent] Reallocate API failed: " << err << std::endl;
                            }
                        } else {
                            std::cerr << "[salad-agent] Could not resolve instance_id for machine_id="
                                      << machine_id << " (" << err << ")" << std::endl;
                        }
                    }
                }
            }
        }
    });

    // Read child output line by line, tee to stdout, and parse
    FILE* child_out = fdopen(pipefd[0], "r");
    char line_buf[4096];
    while (child_out && fgets(line_buf, sizeof(line_buf), child_out) != nullptr) {
        std::fputs(line_buf, stdout);
        std::fflush(stdout);

        auto parsed = salad::parse_forge_line(line_buf);
        if (parsed.has_stats || parsed.has_error) {
            std::lock_guard<std::mutex> lock(telemetry_mutex);
            salad::apply_forge_parse(parsed, telemetry);
        }
    }
    if (child_out) {
        fclose(child_out);
    } else {
        close(pipefd[0]);
    }

    int status = 0;
    waitpid(pid, &status, 0);
    g_running.store(false);
    if (telemetry_thread.joinable()) {
        telemetry_thread.join();
    }

    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return 1;
}
