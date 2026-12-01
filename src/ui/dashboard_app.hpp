#pragma once

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/models.hpp"

namespace httplib {
class Server;
}

namespace salad {

class DashboardApp {
public:
    explicit DashboardApp(std::string config_path = "config.json");
    ~DashboardApp();

    DashboardApp(const DashboardApp&) = delete;
    DashboardApp& operator=(const DashboardApp&) = delete;

    void start();
    void stop();

    /// Renders one frame of the Dear ImGui dashboard.
    /// `bg_shader_srv` is an optional DirectX11 ID3D11ShaderResourceView* (rendered as ImTextureID).
    void render_ui(void* bg_shader_srv = nullptr);

private:
    void apply_ultimate_theme();
    void render_sidebar(int total_workers, int bad_workers);
    void render_tab_header(const char* title, const char* description);
    void render_fleet_tab(std::vector<WorkerRecord>& snapshot, const PearlNetworkStats& net);
    void render_kpi_cards(const std::vector<WorkerRecord>& snapshot, const PearlNetworkStats& net);
    void render_worker_table(std::vector<WorkerRecord>& snapshot);
    void render_watchdog_tab();
    void render_salad_api_tab();
    void render_logs_tab();

    void start_http_server(int port);
    void stop_http_server();
    void start_tunnel();
    void stop_tunnel();

    void background_loop();
    void run_watchdog_pass(bool force_check = false);
    void trigger_reallocate(const std::string& machine_id, const std::string& reason);
    void refresh_market_and_salad_data();

    void add_log(LogLevel level, const std::string& msg);

    std::string config_path_;
    std::atomic<bool> running_{false};

    std::mutex mutex_;
    WatchdogConfig config_;
    PearlNetworkStats net_stats_;
    std::unordered_map<std::string, double> gpu_prices_;
    std::unordered_map<std::string, std::string> machine_to_instance_;
    std::unordered_map<std::string, WorkerRecord> workers_;
    std::deque<LogEntry> logs_;
    std::string tunnel_url_;
    std::string tunnel_status_ = "Off";

    // UI state
    int active_tab_ = 0;
    float boot_alpha_ = 0.0f;
    char buf_api_key_[256] = {};
    char buf_org_[128] = {};
    char buf_project_[128] = {};
    char buf_group_[128] = {};
    char buf_priority_[64] = {};
    char buf_wallet_[128] = {};
    bool show_api_key_ = false;
    bool auto_scroll_logs_ = true;

    std::atomic<bool> force_pricing_refresh_{true};
    std::atomic<bool> force_watchdog_tick_{false};

    std::unique_ptr<httplib::Server> http_server_;
    std::thread http_thread_;
    std::thread bg_thread_;
    std::thread tunnel_thread_;
    std::atomic<bool> tunnel_running_{false};
    void* tunnel_proc_handle_ = nullptr;
};

}  // namespace salad
