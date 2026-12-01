#include "ui/dashboard_app.hpp"

#include <httplib.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <random>
#include <regex>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include "core/gpu_utils.hpp"
#include "core/profitability.hpp"
#include "core/salad_api.hpp"

namespace salad {

namespace {

inline float ImLerpF(float a, float b, float t) { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); }
inline ImVec4 RGBA(int r, int g, int b, int a = 255) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f); }
inline ImU32 U32(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }

struct PlexusParticle {
    ImVec2 pos;
    ImVec2 vel;
    float size;
    float alpha;
};

void UpdateAndDrawPlexus(ImDrawList* draw, ImVec2 min_pos, ImVec2 max_pos, float boot_alpha) {
    static std::vector<PlexusParticle> particles;
    static ImVec2 last_max(0, 0);
    float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    const int MAX_PARTICLES = 65;
    const float MAX_DISTANCE = 135.0f;

    if (particles.empty() || std::abs(last_max.x - max_pos.x) > 200.0f || std::abs(last_max.y - max_pos.y) > 200.0f) {
        particles.clear();
        last_max = max_pos;
        std::mt19937 gen(1337);
        std::uniform_real_distribution<float> disX(min_pos.x, std::max(min_pos.x + 1.0f, max_pos.x));
        std::uniform_real_distribution<float> disY(min_pos.y, std::max(min_pos.y + 1.0f, max_pos.y));
        std::uniform_real_distribution<float> disVel(-15.0f, 15.0f);
        std::uniform_real_distribution<float> disSize(1.2f, 2.8f);
        std::uniform_real_distribution<float> disAlpha(0.18f, 0.60f);

        for (int i = 0; i < MAX_PARTICLES; i++) {
            particles.push_back({
                ImVec2(disX(gen), disY(gen)),
                ImVec2(disVel(gen), disVel(gen)),
                disSize(gen),
                disAlpha(gen)
            });
        }
    }

    ImVec2 mousePos = ImGui::GetMousePos();
    bool mouseInBounds = (mousePos.x > min_pos.x && mousePos.x < max_pos.x &&
                          mousePos.y > min_pos.y && mousePos.y < max_pos.y);

    draw->PushClipRect(min_pos, max_pos, true);

    for (auto& p : particles) {
        p.pos.x += p.vel.x * dt;
        p.pos.y += p.vel.y * dt;

        if (p.pos.x <= min_pos.x || p.pos.x >= max_pos.x) p.vel.x *= -1.0f;
        if (p.pos.y <= min_pos.y || p.pos.y >= max_pos.y) p.vel.y *= -1.0f;
        p.pos.x = std::clamp(p.pos.x, min_pos.x, max_pos.x);
        p.pos.y = std::clamp(p.pos.y, min_pos.y, max_pos.y);

        if (mouseInBounds) {
            float dx = p.pos.x - mousePos.x;
            float dy = p.pos.y - mousePos.y;
            float distSq = dx * dx + dy * dy;
            if (distSq > 1.0f && distSq < 25000.0f) {
                float dist = std::sqrt(distSq);
                float force = (25000.0f - distSq) / 25000.0f;
                p.pos.x += (dx / dist) * force * 95.0f * dt;
                p.pos.y += (dy / dist) * force * 95.0f * dt;
            }
        }
        draw->AddCircleFilled(p.pos, p.size, U32(0, 220, 255, static_cast<int>(p.alpha * 255 * boot_alpha)));
    }

    for (size_t i = 0; i < particles.size(); i++) {
        for (size_t j = i + 1; j < particles.size(); j++) {
            float dx = particles[i].pos.x - particles[j].pos.x;
            float dy = particles[i].pos.y - particles[j].pos.y;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < MAX_DISTANCE) {
                float intensity = 1.0f - (dist / MAX_DISTANCE);
                draw->AddLine(particles[i].pos, particles[j].pos,
                              U32(255, 0, 128, static_cast<int>(intensity * 105 * boot_alpha)), 1.3f);
            }
        }
    }

    draw->PopClipRect();
}

bool DrawUltimateTabButton(const char* label, bool selected, float boot_alpha) {
    static std::map<ImGuiID, float> tabAnimHover;
    static std::map<ImGuiID, float> tabAnimActive;

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 size = ImVec2(ImGui::GetContentRegionAvail().x, 44.0f);
    if (size.x < 1.0f) size.x = 1.0f;

    ImGuiID id = ImGui::GetID(label);
    const bool pressed = ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();

    float dt = ImGui::GetIO().DeltaTime * 12.0f;
    float& hoverAnim = tabAnimHover[id];
    hoverAnim = ImLerpF(hoverAnim, hovered ? 1.0f : 0.0f, dt);
    float& activeAnim = tabAnimActive[id];
    activeAnim = ImLerpF(activeAnim, selected ? 1.0f : 0.0f, dt);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 max(pos.x + size.x, pos.y + size.y);
    float time = static_cast<float>(ImGui::GetTime());

    if (hoverAnim > 0.01f || activeAnim > 0.01f) {
        float expandX = pos.x + (size.x * (0.10f + 0.90f * activeAnim)) + (size.x * 0.05f * hoverAnim);
        expandX = std::min(expandX, max.x);
        ImVec2 currentMax(expandX, max.y);

        draw->AddRectFilled(pos, currentMax, U32(255, 255, 255, static_cast<int>(hoverAnim * 20)), 12.0f);

        if (activeAnim > 0.01f) {
            float wave = (std::sin(time * 4.0f) + 1.0f) * 0.5f;
            draw->AddRectFilledMultiColor(
                pos, currentMax,
                U32(255, 0, 128, static_cast<int>(activeAnim * (115 + wave * 35))),
                U32(0, 220, 255, static_cast<int>(activeAnim * (60 + wave * 20))),
                U32(0, 220, 255, static_cast<int>(activeAnim * (60 + wave * 20))),
                U32(255, 0, 128, static_cast<int>(activeAnim * (115 + wave * 35))));
            draw->AddRect(pos, currentMax, U32(255, 255, 255, static_cast<int>(activeAnim * 180)), 12.0f, 0, 1.3f);
            for (int i = 1; i <= 2; ++i) {
                draw->AddRect(pos, currentMax, U32(0, 220, 255, static_cast<int>(activeAnim * 35 / i * boot_alpha)),
                              12.0f + i, 0, 1.0f + i);
            }
        }
    }

    if (activeAnim > 0.01f) {
        float pillYOff = (size.y * 0.42f) * (1.0f - activeAnim);
        draw->AddRectFilled(ImVec2(pos.x + 8.0f, pos.y + 9.0f + pillYOff),
                            ImVec2(pos.x + 12.0f, max.y - 9.0f - pillYOff),
                            U32(255, 255, 255, static_cast<int>(activeAnim * 255)), 4.0f);
    }

    const float textY = pos.y + (size.y - ImGui::GetTextLineHeight()) * 0.5f;
    float weight = std::max(hoverAnim, activeAnim);
    int r = static_cast<int>(ImLerpF(148.0f, 255.0f, weight));
    int g = static_cast<int>(ImLerpF(152.0f, 255.0f, weight));
    int b = static_cast<int>(ImLerpF(175.0f, 255.0f, weight));
    ImU32 textCol = U32(r, g, b, static_cast<int>(255 * boot_alpha));
    float textOffsetX = 20.0f + (hoverAnim * 5.0f) + (activeAnim * 10.0f);

    if (activeAnim > 0.01f) {
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(pos.x + textOffsetX, textY + 1.0f),
                      U32(255, 0, 128, static_cast<int>(activeAnim * 140 * boot_alpha)), label);
    }
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                  ImVec2(pos.x + textOffsetX, textY), textCol, label);

    return pressed;
}

bool DrawNeonToggle(const char* label, bool* v) {
    static std::map<ImGuiID, float> toggleAnim;
    ImGuiID id = ImGui::GetID(label);
    float& t = toggleAnim[id];
    float dt = ImGui::GetIO().DeltaTime * 14.0f;
    t = ImLerpF(t, *v ? 1.0f : 0.0f, dt);

    const float h = 22.0f;
    const float w = 42.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    ImGui::InvisibleButton(label, ImVec2(w + 10.0f + ImGui::CalcTextSize(label).x, h));
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 bgCol = IM_COL32(
        static_cast<int>(ImLerpF(35.0f, 0.0f, t)),
        static_cast<int>(ImLerpF(35.0f, 195.0f, t)),
        static_cast<int>(ImLerpF(48.0f, 235.0f, t)),
        220);
    draw->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bgCol, h * 0.5f);
    draw->AddRect(p, ImVec2(p.x + w, p.y + h),
                  *v ? U32(0, 220, 255, 190) : U32(255, 255, 255, 35), h * 0.5f);

    float knobX = ImLerpF(p.x + h * 0.5f, p.x + w - h * 0.5f, t);
    draw->AddCircleFilled(ImVec2(knobX, p.y + h * 0.5f), h * 0.36f, U32(255, 255, 255, 245));

    draw->AddText(ImVec2(p.x + w + 10.0f, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f),
                  U32(235, 240, 250, 245), label);

    return clicked;
}

void DrawStatusBadge(WorkerStatus st) {
    ImU32 bg = U32(50, 120, 220, 55);
    ImU32 border = U32(60, 180, 255, 190);
    ImVec4 txt(0.35f, 0.80f, 1.00f, 1.0f);

    switch (st) {
        case WorkerStatus::Warmup:
            bg = U32(30, 120, 230, 60); border = U32(50, 180, 255, 200); txt = ImVec4(0.35f, 0.82f, 1.0f, 1.0f);
            break;
        case WorkerStatus::Profitable:
            bg = U32(20, 180, 100, 60); border = U32(40, 230, 130, 210); txt = ImVec4(0.25f, 0.94f, 0.56f, 1.0f);
            break;
        case WorkerStatus::LowHash:
            bg = U32(230, 130, 20, 65); border = U32(255, 165, 40, 210); txt = ImVec4(1.00f, 0.68f, 0.22f, 1.0f);
            break;
        case WorkerStatus::ZeroHash:
            bg = U32(230, 35, 65, 70); border = U32(255, 60, 95, 220); txt = ImVec4(1.00f, 0.32f, 0.44f, 1.0f);
            break;
        case WorkerStatus::Reallocating:
            bg = U32(150, 50, 230, 65); border = U32(190, 95, 255, 210); txt = ImVec4(0.80f, 0.48f, 1.00f, 1.0f);
            break;
    }

    const char* label = status_to_string(st);
    ImVec2 sz = ImGui::CalcTextSize(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 pmax(p.x + sz.x + 14.0f, p.y + sz.y + 4.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, pmax, bg, 8.0f);
    draw->AddRect(p, pmax, border, 8.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 7.0f, p.y + 2.0f));
    ImGui::TextColored(txt, "%s", label);
}

std::string format_timestamp(int64_t epoch_sec = 0) {
    if (epoch_sec == 0) {
        epoch_sec = static_cast<int64_t>(std::time(nullptr));
    }
    std::time_t t = static_cast<std::time_t>(epoch_sec);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm_buf);
    return std::string(buf);
}

std::string format_uptime(uint64_t sec) {
    uint64_t h = sec / 3600;
    uint64_t m = (sec % 3600) / 60;
    uint64_t s = sec % 60;
    char buf[32];
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%lluh %02llum %02llus",
                      static_cast<unsigned long long>(h),
                      static_cast<unsigned long long>(m),
                      static_cast<unsigned long long>(s));
    } else {
        std::snprintf(buf, sizeof(buf), "%llum %02llus",
                      static_cast<unsigned long long>(m),
                      static_cast<unsigned long long>(s));
    }
    return std::string(buf);
}

void copy_to_buf(char* dst, size_t dst_sz, const std::string& src) {
    if (dst_sz == 0) return;
    std::strncpy(dst, src.c_str(), dst_sz - 1);
    dst[dst_sz - 1] = '\0';
}

}  // namespace

DashboardApp::DashboardApp(std::string config_path)
    : config_path_(std::move(config_path)) {
    config_.load_from_file(config_path_);

    net_stats_.prl_price_usd = 0.0;
    net_stats_.network_hashrate_ths = 0.0;
    net_stats_.daily_emission_prl = 0.0;
    net_stats_.usd_per_ths_hr = 0.0;

    copy_to_buf(buf_api_key_, sizeof(buf_api_key_), config_.salad_api_key);
    copy_to_buf(buf_org_, sizeof(buf_org_), config_.salad_org);
    copy_to_buf(buf_project_, sizeof(buf_project_), config_.salad_project);
    copy_to_buf(buf_group_, sizeof(buf_group_), config_.salad_group);
    copy_to_buf(buf_priority_, sizeof(buf_priority_), config_.salad_priority);
    copy_to_buf(buf_wallet_, sizeof(buf_wallet_), config_.kryptex_wallet);

    add_log(LogLevel::Info, "SaladCloud Pearl Miner Watchdog initialized.");
}

DashboardApp::~DashboardApp() {
    stop();
}

void DashboardApp::start() {
    if (running_.exchange(true)) return;
    apply_ultimate_theme();
    start_http_server(config_.listen_port);
    if (config_.enable_tunnel) {
        start_tunnel();
    }
    bg_thread_ = std::thread(&DashboardApp::background_loop, this);
}

void DashboardApp::stop() {
    if (!running_.exchange(false)) return;
    stop_tunnel();
    stop_http_server();
    if (bg_thread_.joinable()) {
        bg_thread_.join();
    }
}

void DashboardApp::apply_ultimate_theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.Alpha = 1.0f;
    style.DisabledAlpha = 0.40f;

    style.WindowRounding = 20.0f;
    style.ChildRounding = 16.0f;
    style.PopupRounding = 14.0f;
    style.FrameRounding = 10.0f;
    style.TabRounding = 12.0f;
    style.ScrollbarRounding = 12.0f;
    style.GrabRounding = 10.0f;

    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;

    style.WindowPadding = ImVec2(18.0f, 18.0f);
    style.FramePadding = ImVec2(14.0f, 8.0f);
    style.ItemSpacing = ImVec2(10.0f, 10.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 8.0f);
    style.ScrollbarSize = 10.0f;
    style.GrabMinSize = 14.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = RGBA(255, 255, 255, 250);
    c[ImGuiCol_TextDisabled] = RGBA(145, 150, 175, 200);
    c[ImGuiCol_WindowBg] = RGBA(10, 10, 14, 255);
    c[ImGuiCol_ChildBg] = RGBA(14, 15, 22, 180);
    c[ImGuiCol_PopupBg] = RGBA(15, 15, 22, 245);
    c[ImGuiCol_Border] = RGBA(255, 255, 255, 18);

    c[ImGuiCol_FrameBg] = RGBA(35, 35, 48, 160);
    c[ImGuiCol_FrameBgHovered] = RGBA(50, 52, 74, 205);
    c[ImGuiCol_FrameBgActive] = RGBA(255, 0, 128, 220);

    c[ImGuiCol_ScrollbarBg] = RGBA(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = RGBA(80, 82, 105, 180);
    c[ImGuiCol_ScrollbarGrabHovered] = RGBA(0, 220, 255, 255);
    c[ImGuiCol_ScrollbarGrabActive] = RGBA(255, 255, 255, 255);

    c[ImGuiCol_CheckMark] = RGBA(0, 220, 255, 255);
    c[ImGuiCol_SliderGrab] = RGBA(0, 220, 255, 255);
    c[ImGuiCol_SliderGrabActive] = RGBA(255, 255, 255, 255);

    c[ImGuiCol_Button] = RGBA(35, 36, 50, 175);
    c[ImGuiCol_ButtonHovered] = RGBA(0, 195, 240, 190);
    c[ImGuiCol_ButtonActive] = RGBA(255, 0, 128, 240);

    c[ImGuiCol_Header] = RGBA(40, 44, 64, 180);
    c[ImGuiCol_HeaderHovered] = RGBA(0, 195, 240, 95);
    c[ImGuiCol_HeaderActive] = RGBA(255, 0, 128, 130);

    c[ImGuiCol_TableHeaderBg] = RGBA(18, 20, 30, 235);
    c[ImGuiCol_TableRowBg] = RGBA(12, 13, 20, 110);
    c[ImGuiCol_TableRowBgAlt] = RGBA(18, 20, 30, 130);
}

void DashboardApp::add_log(LogLevel level, const std::string& msg) {
    std::lock_guard<std::mutex> lock(mutex_);
    logs_.push_back(LogEntry{format_timestamp(), level, msg});
    if (logs_.size() > 500) {
        logs_.pop_front();
    }
}

void DashboardApp::start_http_server(int port) {
    http_server_ = std::make_unique<httplib::Server>();

    http_server_->Get("/health", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(R"({"status":"ok"})", "application/json");
    });

    http_server_->Post("/api/heartbeat", [this](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = nlohmann::json::parse(req.body);
            WorkerTelemetry t = j.get<WorkerTelemetry>();
            if (t.machine_id.empty()) {
                res.status = 400;
                res.set_content(R"({"error":"machine_id required"})", "application/json");
                return;
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                const int64_t now = static_cast<int64_t>(std::time(nullptr));
                auto& rec = workers_[t.machine_id];
                bool is_new = rec.telemetry.machine_id.empty();
                rec.telemetry = t;
                rec.last_seen_epoch = now;
                if (rec.instance_id.empty()) {
                    if (auto it = machine_to_instance_.find(t.machine_id); it != machine_to_instance_.end()) {
                        rec.instance_id = it->second;
                    } else if (auto it2 = machine_to_instance_.find(sanitize_machine_id_12(t.machine_id));
                               it2 != machine_to_instance_.end()) {
                        rec.instance_id = it2->second;
                    }
                }
                rec.hourly_cost_usd = lookup_gpu_hourly_cost(t.gpu_name, gpu_prices_);
                if (rec.status == WorkerStatus::Reallocating && t.uptime_sec < config_.warmup_sec) {
                    rec.status = WorkerStatus::Warmup;
                    rec.consecutive_fails = 0;
                }
                evaluate_worker(rec, net_stats_, config_, false);

                if (is_new) {
                    logs_.push_back(LogEntry{
                        format_timestamp(now),
                        LogLevel::Info,
                        "Heartbeat registered worker: " + t.worker_name + " (" + t.gpu_name + ")"
                    });
                }
            }

            res.status = 200;
            res.set_content(R"({"ok":true})", "application/json");
        } catch (const std::exception& e) {
            res.status = 400;
            res.set_content(nlohmann::json({{"error", e.what()}}).dump(), "application/json");
        }
    });

    http_thread_ = std::thread([this, port]() {
        if (!http_server_->listen("0.0.0.0", port)) {
            add_log(LogLevel::Error, "Failed to bind HTTP server on port " + std::to_string(port));
        }
    });
    add_log(LogLevel::Info, "HTTP heartbeat server listening on 0.0.0.0:" + std::to_string(port));
}

void DashboardApp::stop_http_server() {
    if (http_server_) http_server_->stop();
    if (http_thread_.joinable()) http_thread_.join();
    http_server_.reset();
}

void DashboardApp::start_tunnel() {
#ifdef _WIN32
    if (tunnel_running_.exchange(true)) return;
    int port = 8080;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        port = config_.listen_port;
        tunnel_status_ = "Starting...";
        tunnel_url_.clear();
    }

    tunnel_thread_ = std::thread([this, port]() {
        const char* candidates[] = {
            "cloudflared.exe",
            "C:\\Program Files (x86)\\cloudflared\\cloudflared.exe",
            "C:\\Program Files\\cloudflared\\cloudflared.exe"
        };
        std::string cf_path = "cloudflared.exe";
        for (const char* c : candidates) {
            if (GetFileAttributesA(c) != INVALID_FILE_ATTRIBUTES) {
                cf_path = c;
                break;
            }
        }

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        HANDLE hRead = nullptr, hWrite = nullptr;
        if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
            std::lock_guard<std::mutex> lock(mutex_);
            tunnel_status_ = "Pipe failed";
            tunnel_running_.store(false);
            return;
        }
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOA si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = hWrite;
        si.hStdError = hWrite;

        PROCESS_INFORMATION pi{};
        std::string cmd = "\"" + cf_path + "\" tunnel --no-autoupdate --url http://127.0.0.1:" + std::to_string(port);
        std::vector<char> cmd_buf(cmd.begin(), cmd.end());
        cmd_buf.push_back('\0');

        BOOL ok = CreateProcessA(
            nullptr, cmd_buf.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(hWrite);

        if (!ok) {
            CloseHandle(hRead);
            std::lock_guard<std::mutex> lock(mutex_);
            tunnel_status_ = "cloudflared not found";
            tunnel_running_.store(false);
            add_log(LogLevel::Warn, "Built-in tunnel: cloudflared.exe not found.");
            return;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            tunnel_proc_handle_ = pi.hProcess;
        }
        CloseHandle(pi.hThread);
        add_log(LogLevel::Info, "Built-in Cloudflare tunnel started silently.");

        static const std::regex url_re(R"(https://[a-zA-Z0-9\-]+\.trycloudflare\.com)");
        char buf[1024];
        std::string accum;
        DWORD bytes_read = 0;
        while (tunnel_running_.load() && ReadFile(hRead, buf, sizeof(buf) - 1, &bytes_read, nullptr) && bytes_read > 0) {
            buf[bytes_read] = '\0';
            accum.append(buf, bytes_read);
            std::smatch m;
            if (std::regex_search(accum, m, url_re)) {
                std::string found = m[0].str();
                std::lock_guard<std::mutex> lock(mutex_);
                if (tunnel_url_ != found) {
                    tunnel_url_ = found;
                    tunnel_status_ = "Online";
                    logs_.push_back(LogEntry{format_timestamp(), LogLevel::Info, "Tunnel URL ready: " + found});
                }
            }
            if (accum.size() > 8192) accum.erase(0, accum.size() - 2048);
        }

        CloseHandle(hRead);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (tunnel_proc_handle_) {
                TerminateProcess(static_cast<HANDLE>(tunnel_proc_handle_), 0);
                CloseHandle(static_cast<HANDLE>(tunnel_proc_handle_));
                tunnel_proc_handle_ = nullptr;
            }
            tunnel_status_ = "Off";
        }
        tunnel_running_.store(false);
    });
#endif
}

void DashboardApp::stop_tunnel() {
#ifdef _WIN32
    tunnel_running_.store(false);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (tunnel_proc_handle_) {
            TerminateProcess(static_cast<HANDLE>(tunnel_proc_handle_), 0);
            CloseHandle(static_cast<HANDLE>(tunnel_proc_handle_));
            tunnel_proc_handle_ = nullptr;
        }
    }
    if (tunnel_thread_.joinable()) {
        tunnel_thread_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    tunnel_url_.clear();
    tunnel_status_ = "Off";
#endif
}

void DashboardApp::refresh_market_and_salad_data() {
    std::string err;
    if (auto stats = fetch_pearl_network_stats(&err)) {
        std::lock_guard<std::mutex> lock(mutex_);
        net_stats_ = *stats;
        char msg[192];
        std::snprintf(msg, sizeof(msg),
                      "Kryptex PRL live: $%.4f | Net %.2fM TH/s | Yield $%.6f/TH/s/hr",
                      net_stats_.prl_price_usd,
                      net_stats_.network_hashrate_ths / 1e6,
                      net_stats_.usd_per_ths_hr);
        logs_.push_back(LogEntry{format_timestamp(), LogLevel::Info, msg});
    } else {
        add_log(LogLevel::Warn, "Kryptex API poll failed: " + err);
    }

    WatchdogConfig cfg_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cfg_copy = config_;
    }

    if (!cfg_copy.salad_api_key.empty() && !cfg_copy.salad_org.empty()) {
        std::string g_err;
        auto prices = fetch_salad_gpu_prices(cfg_copy.salad_org, cfg_copy.salad_api_key,
                                             cfg_copy.salad_priority, &g_err);
        if (!prices.empty()) {
            std::lock_guard<std::mutex> lock(mutex_);
            gpu_prices_ = std::move(prices);
            for (auto& [_, rec] : workers_) {
                rec.hourly_cost_usd = lookup_gpu_hourly_cost(rec.telemetry.gpu_name, gpu_prices_);
            }
            logs_.push_back(LogEntry{format_timestamp(), LogLevel::Info,
                                     "Updated live SaladCloud GPU prices (" + std::to_string(gpu_prices_.size()) + " classes)"});
        } else if (!g_err.empty()) {
            add_log(LogLevel::Warn, "Salad gpu-classes poll: " + g_err);
        }

        if (!cfg_copy.salad_project.empty() && !cfg_copy.salad_group.empty()) {
            std::string i_err;
            auto inst_map = fetch_salad_instances(cfg_copy.salad_org, cfg_copy.salad_project,
                                                  cfg_copy.salad_group, cfg_copy.salad_api_key, &i_err);
            if (!inst_map.empty()) {
                std::string k_err;
                auto kryptex_workers = fetch_kryptex_workers(cfg_copy.kryptex_wallet, &k_err);

                std::lock_guard<std::mutex> lock(mutex_);
                machine_to_instance_ = std::move(inst_map);
                const int64_t now_epoch = static_cast<int64_t>(std::time(nullptr));

                // Update existing workers with instance_id
                for (auto& [mid, rec] : workers_) {
                    if (auto it = machine_to_instance_.find(mid); it != machine_to_instance_.end()) {
                        rec.instance_id = it->second;
                    } else if (auto it2 = machine_to_instance_.find(sanitize_machine_id_12(mid));
                               it2 != machine_to_instance_.end()) {
                        rec.instance_id = it2->second;
                    }
                }

                // Also register/update running SaladCloud instances from Kryptex fallback if no recent agent heartbeat
                int synced_count = 0;
                for (const auto& [mid, inst_id] : machine_to_instance_) {
                    // Only iterate full machine IDs (contain '-') to avoid duplicate 12-char keys
                    if (mid.find('-') == std::string::npos) continue;
                    synced_count++;

                    auto& rec = workers_[mid];
                    rec.instance_id = inst_id;
                    if (rec.telemetry.machine_id.empty()) {
                        rec.telemetry.machine_id = mid;
                    }

                    // If no agent heartbeat in the last 30s, enrich from Kryptex Pool API
                    if (now_epoch - rec.last_seen_epoch > 30) {
                        std::string id12 = sanitize_machine_id_12(mid);
                        if (auto kit = kryptex_workers.find(id12); kit != kryptex_workers.end()) {
                            rec.telemetry.worker_name = kit->second.worker_name;
                            if (auto us = kit->second.worker_name.find('_'); us != std::string::npos) {
                                rec.telemetry.gpu_name = kit->second.worker_name.substr(0, us);
                            }
                            rec.telemetry.hashrate_ths = kit->second.hashrate_ths;
                            rec.telemetry.shares_accepted = kit->second.valid_shares;
                            rec.telemetry.shares_stale = kit->second.stale_shares;
                            rec.telemetry.shares_rejected = kit->second.invalid_shares;
                            rec.telemetry.uptime_sec = kit->second.uptime_sec;
                        } else {
                            if (rec.telemetry.worker_name.empty()) {
                                rec.telemetry.worker_name = "NODE_" + id12;
                            }
                            if (rec.telemetry.gpu_name.empty()) {
                                rec.telemetry.gpu_name = "RTX5080";
                            }
                        }
                        rec.hourly_cost_usd = lookup_gpu_hourly_cost(rec.telemetry.gpu_name, gpu_prices_);
                        evaluate_worker(rec, net_stats_, config_, false);
                    }
                }

                logs_.push_back(LogEntry{format_timestamp(), LogLevel::Info,
                                         "Synced " + std::to_string(synced_count) + " SaladCloud instance(s) from " + cfg_copy.salad_group});
            } else if (!i_err.empty()) {
                add_log(LogLevel::Warn, "Salad instances poll: " + i_err);
            }
        }
    }
}

void DashboardApp::trigger_reallocate(const std::string& machine_id, const std::string& reason) {
    WatchdogConfig cfg_copy;
    WorkerRecord rec_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = workers_.find(machine_id);
        if (it == workers_.end()) return;
        cfg_copy = config_;
        rec_copy = it->second;

        if (cfg_copy.dry_run_mode) {
            logs_.push_back(LogEntry{
                format_timestamp(),
                LogLevel::Watchdog,
                "[WATCHDOG][DRY-RUN] Would reallocate " + rec_copy.telemetry.worker_name + " (" + reason + ")"
            });
            return;
        }
    }

    if (rec_copy.instance_id.empty()) {
        add_log(LogLevel::Error, "[WATCHDOG] Cannot reallocate " + rec_copy.telemetry.worker_name +
                                     ": missing Salad instance_id");
        return;
    }

    std::string err;
    if (reallocate_salad_instance(cfg_copy.salad_org, cfg_copy.salad_project, cfg_copy.salad_group,
                                  rec_copy.instance_id, cfg_copy.salad_api_key, &err)) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = workers_.find(machine_id); it != workers_.end()) {
            it->second.status = WorkerStatus::Reallocating;
            it->second.reallocate_started_epoch = static_cast<int64_t>(std::time(nullptr));
        }
        logs_.push_back(LogEntry{
            format_timestamp(),
            LogLevel::Watchdog,
            "[WATCHDOG] Reallocated " + rec_copy.telemetry.worker_name + " (inst=" + rec_copy.instance_id +
                ", " + reason + ")"
        });
    } else {
        add_log(LogLevel::Error, "[WATCHDOG] Reallocate failed for " + rec_copy.telemetry.worker_name + ": " + err);
    }
}

void DashboardApp::run_watchdog_pass(bool force_check) {
    std::vector<std::pair<std::string, std::string>> to_reallocate;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!config_.auto_reallocate_enabled && !force_check) return;

        for (auto& [mid, rec] : workers_) {
            if (rec.status == WorkerStatus::Reallocating) continue;
            bool should_reallocate = evaluate_worker(rec, net_stats_, config_, true);
            if (should_reallocate) {
                char reason[128];
                std::snprintf(reason, sizeof(reason),
                              "AUTO: %.2f TH/s, rev $%.4f/hr < req $%.4f/hr (%d fails)",
                              rec.telemetry.hashrate_ths,
                              rec.hourly_rev_usd,
                              rec.hourly_cost_usd * config_.min_margin,
                              rec.consecutive_fails);
                if (config_.auto_reallocate_enabled) {
                    to_reallocate.emplace_back(mid, std::string(reason));
                }
            } else if (rec.status == WorkerStatus::Profitable) {
                char msg[160];
                std::snprintf(msg, sizeof(msg), "[WATCHDOG] KEEP %s (net $%.4f/hr)",
                              rec.telemetry.worker_name.c_str(), rec.net_hourly_usd);
                logs_.push_back(LogEntry{format_timestamp(), LogLevel::Watchdog, msg});
            } else if (rec.status == WorkerStatus::LowHash || rec.status == WorkerStatus::ZeroHash) {
                char msg[160];
                std::snprintf(msg, sizeof(msg), "[WATCHDOG] WARN %s (%s) fail %d/%d",
                              rec.telemetry.worker_name.c_str(),
                              status_to_string(rec.status),
                              rec.consecutive_fails,
                              config_.max_consecutive_fails);
                logs_.push_back(LogEntry{format_timestamp(), LogLevel::Watchdog, msg});
            }
        }
    }

    for (const auto& [mid, reason] : to_reallocate) {
        trigger_reallocate(mid, reason);
    }
}

void DashboardApp::background_loop() {
    int64_t last_market_poll = 0;
    int64_t last_watchdog_check = static_cast<int64_t>(std::time(nullptr));

    while (running_.load()) {
        int64_t now = static_cast<int64_t>(std::time(nullptr));

        uint64_t interval_sec = 60;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            interval_sec = std::max<uint64_t>(5, config_.check_interval_sec);
        }

        if (force_pricing_refresh_.exchange(false) || (now - last_market_poll >= static_cast<int64_t>(interval_sec))) {
            refresh_market_and_salad_data();
            last_market_poll = static_cast<int64_t>(std::time(nullptr));
        }

        if (force_watchdog_tick_.exchange(false) ||
            (now - last_watchdog_check >= static_cast<int64_t>(interval_sec))) {
            run_watchdog_pass(false);
            last_watchdog_check = now;
        }

        for (int i = 0; i < 10 && running_.load(); ++i) {
            if (force_pricing_refresh_.load() || force_watchdog_tick_.load()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

void DashboardApp::render_ui(void* bg_shader_srv) {
    if (boot_alpha_ < 1.0f) {
        boot_alpha_ = std::min(1.0f, boot_alpha_ + ImGui::GetIO().DeltaTime * 3.5f);
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    ImGuiWindowFlags root_flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                  ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                                  ImGuiWindowFlags_NoScrollbar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 18));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.035f, 0.05f, 1.0f));
    ImGui::Begin("SaladCloudPearlWatchdogRoot", nullptr, root_flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    ImVec2 winPos = ImGui::GetWindowPos();
    ImVec2 winSize = ImGui::GetWindowSize();
    ImVec2 winMax(winPos.x + winSize.x, winPos.y + winSize.y);
    ImDrawList* bgDraw = ImGui::GetWindowDrawList();

    if (bg_shader_srv) {
        bgDraw->AddImage(reinterpret_cast<ImTextureID>(bg_shader_srv), winPos, winMax,
                         ImVec2(0, 0), ImVec2(1, 1), U32(255, 255, 255, static_cast<int>(255 * boot_alpha_)));
    } else {
        bgDraw->AddRectFilled(winPos, winMax, U32(10, 10, 14, 255));
    }
    UpdateAndDrawPlexus(bgDraw, winPos, winMax, boot_alpha_);

    std::vector<WorkerRecord> snapshot;
    PearlNetworkStats net_copy;
    int bad_workers = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        net_copy = net_stats_;
        snapshot.reserve(workers_.size());
        for (const auto& [_, rec] : workers_) {
            snapshot.push_back(rec);
            if (rec.status == WorkerStatus::LowHash || rec.status == WorkerStatus::ZeroHash) {
                bad_workers++;
            }
        }
    }

    // Left Sidebar
    const float sidebar_w = 240.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.045f, 0.07f, 0.72f * boot_alpha_));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.00f, 0.86f, 1.00f, 0.22f * boot_alpha_));
    ImGui::BeginChild("##sidebar", ImVec2(sidebar_w, 0.0f), true);
    render_sidebar(static_cast<int>(snapshot.size()), bad_workers);
    ImGui::EndChild();
    ImGui::PopStyleColor(2);

    ImGui::SameLine(0.0f, 16.0f);

    // Main Content Card
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.045f, 0.068f, 0.72f * boot_alpha_));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.00f, 1.00f, 1.00f, 0.08f * boot_alpha_));
    ImGui::BeginChild("##content_pane", ImVec2(0.0f, 0.0f), true);

    switch (active_tab_) {
        case 0: render_fleet_tab(snapshot, net_copy); break;
        case 1: render_logs_tab(); break;
        case 2: render_watchdog_tab(); break;
        case 3: render_salad_api_tab(); break;
        default: render_fleet_tab(snapshot, net_copy); break;
    }

    ImGui::EndChild();
    ImGui::PopStyleColor(2);

    ImGui::End();
}

void DashboardApp::render_tab_header(const char* title, const char* description) {
    ImGui::SetWindowFontScale(1.40f);
    ImGui::TextColored(RGBA(255, 255, 255, static_cast<int>(255 * boot_alpha_)), "%s", title);
    ImGui::SetWindowFontScale(1.0f);

    ImGui::PushStyleColor(ImGuiCol_Text, U32(180, 184, 205, static_cast<int>(255 * boot_alpha_)));
    ImGui::TextWrapped("%s", description);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));

    ImVec2 sepPos = ImGui::GetCursorScreenPos();
    ImVec2 sepSize = ImVec2(ImGui::GetContentRegionAvail().x, 2.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilledMultiColor(
        sepPos, ImVec2(sepPos.x + sepSize.x, sepPos.y + sepSize.y),
        U32(0, 220, 255, static_cast<int>(210 * boot_alpha_)),
        U32(255, 0, 128, static_cast<int>(210 * boot_alpha_)),
        U32(255, 0, 128, static_cast<int>(210 * boot_alpha_)),
        U32(0, 220, 255, static_cast<int>(210 * boot_alpha_)));
    draw->AddRectFilledMultiColor(
        ImVec2(sepPos.x, sepPos.y - 2.0f), ImVec2(sepPos.x + sepSize.x, sepPos.y + sepSize.y + 2.0f),
        U32(0, 220, 255, static_cast<int>(45 * boot_alpha_)),
        U32(255, 0, 128, static_cast<int>(45 * boot_alpha_)),
        U32(255, 0, 128, static_cast<int>(45 * boot_alpha_)),
        U32(0, 220, 255, static_cast<int>(45 * boot_alpha_)));
    ImGui::Dummy(ImVec2(0.0f, 12.0f));
}

void DashboardApp::render_sidebar(int total_workers, int bad_workers) {
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::SetWindowFontScale(1.15f);
    ImGui::TextColored(ImVec4(0.00f, 0.88f, 1.00f, boot_alpha_), "SALAD // PEARL");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(ImVec4(0.68f, 0.72f, 0.84f, 0.85f * boot_alpha_), "Fleet Watchdog");
    ImGui::Dummy(ImVec2(0, 4));

    ImGui::TextColored(ImVec4(0.18f, 0.90f, 0.54f, 1.0f), "LISTENING :%d  (%d nodes)", config_.listen_port, total_workers);
    if (bad_workers > 0) {
        ImGui::TextColored(ImVec4(1.00f, 0.28f, 0.38f, 1.0f), "%d unhealthy node(s)", bad_workers);
    }

    ImGui::Dummy(ImVec2(0, 8));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 8));

    ImGui::TextColored(ImVec4(0.00f, 0.86f, 1.00f, 0.90f * boot_alpha_), "MONITOR");
    ImGui::Dummy(ImVec2(0, 2));
    if (DrawUltimateTabButton("Fleet Overview", active_tab_ == 0, boot_alpha_)) active_tab_ = 0;
    if (DrawUltimateTabButton("Watchdog Log", active_tab_ == 1, boot_alpha_)) active_tab_ = 1;

    ImGui::Dummy(ImVec2(0, 12));
    ImGui::TextColored(ImVec4(0.00f, 0.86f, 1.00f, 0.90f * boot_alpha_), "CONTROL");
    ImGui::Dummy(ImVec2(0, 2));
    if (DrawUltimateTabButton("Watchdog Rules", active_tab_ == 2, boot_alpha_)) active_tab_ = 2;
    if (DrawUltimateTabButton("SaladCloud API", active_tab_ == 3, boot_alpha_)) active_tab_ = 3;

    float avail_y = ImGui::GetContentRegionAvail().y;
    if (avail_y > 160.0f) {
        ImGui::Dummy(ImVec2(0, avail_y - 160.0f));
    }
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (DrawNeonToggle("Auto-Reallocate", &config_.auto_reallocate_enabled)) changed = true;
        if (DrawNeonToggle("Dry-Run Mode", &config_.dry_run_mode)) changed = true;
    }
    if (changed) {
        std::lock_guard<std::mutex> lock(mutex_);
        config_.save_to_file(config_path_);
    }

    ImGui::Dummy(ImVec2(0, 4));
    if (ImGui::Button("Refresh Pricing", ImVec2(-1, 0))) {
        force_pricing_refresh_.store(true);
    }
    if (ImGui::Button("Run Watchdog Tick", ImVec2(-1, 0))) {
        force_watchdog_tick_.store(true);
    }
}

void DashboardApp::render_kpi_cards(const std::vector<WorkerRecord>& snapshot, const PearlNetworkStats& net) {
    int total = static_cast<int>(snapshot.size());
    int profitable = 0;
    int bad = 0;
    double total_hash = 0.0;
    double total_rev_hr = 0.0;
    double total_cost_hr = 0.0;

    for (const auto& w : snapshot) {
        total_hash += w.telemetry.hashrate_ths;
        total_rev_hr += w.hourly_rev_usd;
        total_cost_hr += w.hourly_cost_usd;
        if (w.status == WorkerStatus::Profitable) profitable++;
        else if (w.status == WorkerStatus::LowHash || w.status == WorkerStatus::ZeroHash) bad++;
    }
    double net_hr = total_rev_hr - total_cost_hr;

    struct KpiCard {
        const char* title;
        std::string value;
        std::string sub;
        ImU32 accent;
        ImVec4 val_col;
    };

    char b0[64], b0s[64], b1[64], b2[64], b2s[64], b3[64], b3s[64], b4[64], b4s[64], b5[64], b5s[64];
    std::snprintf(b0, sizeof(b0), "%d Active", total);
    std::snprintf(b0s, sizeof(b0s), "%d OK  |  %d Bad", profitable, bad);
    std::snprintf(b1, sizeof(b1), "%.2f TH/s", total_hash);
    if (net.is_live) {
        std::snprintf(b2, sizeof(b2), "$%.3f PRL", net.prl_price_usd);
        std::snprintf(b2s, sizeof(b2s), "$%.5f /TH/hr", net.usd_per_ths_hr);
    } else {
        std::snprintf(b2, sizeof(b2), "Polling...");
        std::snprintf(b2s, sizeof(b2s), "Kryptex API");
    }
    std::snprintf(b3, sizeof(b3), "$%.3f/hr", total_rev_hr);
    std::snprintf(b3s, sizeof(b3s), "$%.2f /day", total_rev_hr * 24.0);
    std::snprintf(b4, sizeof(b4), "$%.3f/hr", total_cost_hr);
    std::snprintf(b4s, sizeof(b4s), "$%.2f /day", total_cost_hr * 24.0);
    std::snprintf(b5, sizeof(b5), "%s$%.3f/hr", net_hr >= 0.0 ? "+" : "-", std::abs(net_hr));
    std::snprintf(b5s, sizeof(b5s), "%s$%.2f /day", net_hr >= 0.0 ? "+" : "-", std::abs(net_hr * 24.0));

    KpiCard cards[6] = {
        {"WORKERS", b0, b0s, U32(0, 220, 255, 220), ImVec4(0.95f, 0.97f, 1.0f, 1.0f)},
        {"FLEET HASH", b1, "PearlHash", U32(120, 140, 255, 220), ImVec4(0.95f, 0.97f, 1.0f, 1.0f)},
        {"PRL YIELD", b2, b2s, U32(255, 0, 128, 220), ImVec4(0.95f, 0.97f, 1.0f, 1.0f)},
        {"GROSS REV", b3, b3s, U32(0, 210, 160, 220), ImVec4(0.95f, 0.97f, 1.0f, 1.0f)},
        {"SALAD COST", b4, b4s, U32(255, 165, 40, 220), ImVec4(0.95f, 0.97f, 1.0f, 1.0f)},
        {"NET PROFIT", b5, b5s,
         net_hr >= 0.0 ? U32(45, 225, 130, 240) : U32(255, 65, 90, 240),
         net_hr >= 0.0 ? ImVec4(0.20f, 0.92f, 0.54f, 1.0f) : ImVec4(1.00f, 0.30f, 0.38f, 1.0f)},
    };

    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float gap = 10.0f;
    const float card_w = (avail_w - gap * 5.0f) / 6.0f;
    const float card_h = 76.0f;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (int i = 0; i < 6; ++i) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 pmax(p.x + card_w, p.y + card_h);

        draw->AddRectFilled(p, pmax, U32(14, 16, 26, 210), 14.0f);
        draw->AddRect(p, pmax, U32(255, 255, 255, 22), 14.0f);
        draw->AddRectFilled(ImVec2(p.x + 12.0f, p.y), ImVec2(pmax.x - 12.0f, p.y + 3.0f), cards[i].accent, 2.0f);

        ImGui::BeginGroup();
        ImGui::SetCursorScreenPos(ImVec2(p.x + 12.0f, p.y + 8.0f));
        ImGui::TextColored(ImVec4(0.58f, 0.64f, 0.78f, 1.0f), "%s", cards[i].title);
        ImGui::SetCursorScreenPos(ImVec2(p.x + 12.0f, p.y + 28.0f));
        ImGui::TextColored(cards[i].val_col, "%s", cards[i].value.c_str());
        ImGui::SetCursorScreenPos(ImVec2(p.x + 12.0f, p.y + 50.0f));
        ImGui::TextColored(ImVec4(0.62f, 0.66f, 0.76f, 0.9f), "%s", cards[i].sub.c_str());
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y));
        ImGui::Dummy(ImVec2(card_w, card_h));
    }
}

void DashboardApp::render_fleet_tab(std::vector<WorkerRecord>& snapshot, const PearlNetworkStats& net) {
    render_tab_header("Fleet Overview", "Real-time ForgeMiner telemetry, Pearl yield, and automated SaladCloud reallocation.");
    render_kpi_cards(snapshot, net);
    ImGui::Dummy(ImVec2(0, 6));

    const float log_strip_h = 135.0f;
    const float table_h = std::max(200.0f, ImGui::GetContentRegionAvail().y - log_strip_h - 10.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.05f, 0.055f, 0.085f, 0.78f));
    ImGui::BeginChild("##fleet_table_box", ImVec2(0, table_h), true);
    if (snapshot.empty()) {
        ImVec2 avail = ImGui::GetContentRegionAvail();
        ImGui::SetCursorPos(ImVec2(std::max(24.0f, (avail.x - 420.0f) * 0.5f), std::max(24.0f, avail.y * 0.30f)));
        ImGui::BeginGroup();
        ImGui::TextColored(ImVec4(0.00f, 0.86f, 1.00f, 1.0f), "Awaiting live SaladCloud worker heartbeats...");
        ImGui::TextDisabled("Endpoint: POST http://<your-host>:%d/api/heartbeat", config_.listen_port);
        ImGui::TextDisabled("Configure your SaladCloud API key & group under 'SaladCloud API'.");
        ImGui::Dummy(ImVec2(0, 10));
        if (ImGui::Button("Configure SaladCloud API", ImVec2(210, 34))) {
            active_tab_ = 3;
        }
        ImGui::SameLine();
        if (ImGui::Button("Poll Pricing Now", ImVec2(160, 34))) {
            force_pricing_refresh_.store(true);
        }
        ImGui::EndGroup();
    } else {
        render_worker_table(snapshot);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(0, 4));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.045f, 0.05f, 0.075f, 0.82f));
    ImGui::BeginChild("##recent_logs_strip", ImVec2(0, 0), true);
    ImGui::TextColored(ImVec4(0.00f, 0.86f, 1.00f, 1.0f), "RECENT EVENTS");
    ImGui::Separator();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const size_t count = logs_.size();
        const size_t start_idx = (count > 25) ? (count - 25) : 0;
        for (size_t i = start_idx; i < count; ++i) {
            const auto& entry = logs_[i];
            ImVec4 col(0.84f, 0.87f, 0.92f, 1.0f);
            if (entry.level == LogLevel::Warn) col = ImVec4(1.00f, 0.65f, 0.20f, 1.0f);
            else if (entry.level == LogLevel::Error) col = ImVec4(1.00f, 0.30f, 0.38f, 1.0f);
            else if (entry.level == LogLevel::Watchdog) col = ImVec4(0.32f, 0.88f, 1.00f, 1.0f);
            ImGui::TextColored(col, "[%s] %s", entry.timestamp.c_str(), entry.message.c_str());
        }
        if (auto_scroll_logs_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void DashboardApp::render_worker_table(std::vector<WorkerRecord>& snapshot) {
    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;

    if (!ImGui::BeginTable("WorkersTable", 12, flags)) return;

    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Worker Name", ImGuiTableColumnFlags_DefaultSort);
    ImGui::TableSetupColumn("GPU");
    ImGui::TableSetupColumn("Instance / Machine");
    ImGui::TableSetupColumn("Hash (TH/s)");
    ImGui::TableSetupColumn("Shares (A/S/R)");
    ImGui::TableSetupColumn("Power / Temp");
    ImGui::TableSetupColumn("Cost ($/hr)");
    ImGui::TableSetupColumn("Rev ($/hr)");
    ImGui::TableSetupColumn("Net ($/hr)");
    ImGui::TableSetupColumn("Uptime");
    ImGui::TableSetupColumn("Status");
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_NoSort);
    ImGui::TableHeadersRow();

    if (ImGuiTableSortSpecs* sort_specs = ImGui::TableGetSortSpecs()) {
        if (sort_specs->SpecsCount > 0) {
            const ImGuiTableColumnSortSpecs& spec = sort_specs->Specs[0];
            std::sort(snapshot.begin(), snapshot.end(), [&](const WorkerRecord& a, const WorkerRecord& b) {
                int cmp = 0;
                switch (spec.ColumnIndex) {
                    case 0: cmp = a.telemetry.worker_name.compare(b.telemetry.worker_name); break;
                    case 1: cmp = a.telemetry.gpu_name.compare(b.telemetry.gpu_name); break;
                    case 2: cmp = a.telemetry.machine_id.compare(b.telemetry.machine_id); break;
                    case 3: cmp = (a.telemetry.hashrate_ths < b.telemetry.hashrate_ths) ? -1 : (a.telemetry.hashrate_ths > b.telemetry.hashrate_ths ? 1 : 0); break;
                    case 4: cmp = (a.telemetry.shares_accepted < b.telemetry.shares_accepted) ? -1 : (a.telemetry.shares_accepted > b.telemetry.shares_accepted ? 1 : 0); break;
                    case 5: cmp = (a.telemetry.power_w < b.telemetry.power_w) ? -1 : (a.telemetry.power_w > b.telemetry.power_w ? 1 : 0); break;
                    case 6: cmp = (a.hourly_cost_usd < b.hourly_cost_usd) ? -1 : (a.hourly_cost_usd > b.hourly_cost_usd ? 1 : 0); break;
                    case 7: cmp = (a.hourly_rev_usd < b.hourly_rev_usd) ? -1 : (a.hourly_rev_usd > b.hourly_rev_usd ? 1 : 0); break;
                    case 8: cmp = (a.net_hourly_usd < b.net_hourly_usd) ? -1 : (a.net_hourly_usd > b.net_hourly_usd ? 1 : 0); break;
                    case 9: cmp = (a.telemetry.uptime_sec < b.telemetry.uptime_sec) ? -1 : (a.telemetry.uptime_sec > b.telemetry.uptime_sec ? 1 : 0); break;
                    case 10: cmp = (static_cast<int>(a.status) < static_cast<int>(b.status)) ? -1 : (static_cast<int>(a.status) > static_cast<int>(b.status) ? 1 : 0); break;
                    default: break;
                }
                return (spec.SortDirection == ImGuiSortDirection_Ascending) ? (cmp < 0) : (cmp > 0);
            });
        }
    }

    std::string manual_reallocate_id;
    for (const auto& w : snapshot) {
        ImGui::TableNextRow();
        ImGui::PushID(w.telemetry.machine_id.c_str());

        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(w.telemetry.worker_name.c_str());

        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(w.telemetry.gpu_name.c_str());

        ImGui::TableSetColumnIndex(2);
        std::string id_disp = w.instance_id.empty() ? sanitize_machine_id_12(w.telemetry.machine_id)
                                                    : (w.instance_id + " / " + sanitize_machine_id_12(w.telemetry.machine_id));
        ImGui::TextUnformatted(id_disp.c_str());

        ImGui::TableSetColumnIndex(3);
        ImGui::Text("%.2f", w.telemetry.hashrate_ths);

        ImGui::TableSetColumnIndex(4);
        ImGui::Text("%llu / %llu / %llu",
                    static_cast<unsigned long long>(w.telemetry.shares_accepted),
                    static_cast<unsigned long long>(w.telemetry.shares_stale),
                    static_cast<unsigned long long>(w.telemetry.shares_rejected));

        ImGui::TableSetColumnIndex(5);
        ImGui::Text("%.0fW / %.0fC", w.telemetry.power_w, w.telemetry.temp_c);

        ImGui::TableSetColumnIndex(6);
        ImGui::Text("$%.3f", w.hourly_cost_usd);

        ImGui::TableSetColumnIndex(7);
        ImGui::Text("$%.3f", w.hourly_rev_usd);

        ImGui::TableSetColumnIndex(8);
        ImVec4 nc = (w.net_hourly_usd >= 0.0) ? ImVec4(0.20f, 0.92f, 0.54f, 1.0f) : ImVec4(1.00f, 0.30f, 0.38f, 1.0f);
        ImGui::TextColored(nc, "%s$%.3f", w.net_hourly_usd >= 0.0 ? "+" : "-", std::abs(w.net_hourly_usd));

        ImGui::TableSetColumnIndex(9);
        ImGui::TextUnformatted(format_uptime(w.telemetry.uptime_sec).c_str());

        ImGui::TableSetColumnIndex(10);
        DrawStatusBadge(w.status);
        if (!w.telemetry.last_error.empty() && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", w.telemetry.last_error.c_str());
        }

        ImGui::TableSetColumnIndex(11);
        ImGui::BeginDisabled(w.status == WorkerStatus::Reallocating);
        if (ImGui::SmallButton("Reallocate")) {
            manual_reallocate_id = w.telemetry.machine_id;
        }
        ImGui::EndDisabled();

        ImGui::PopID();
    }

    ImGui::EndTable();

    if (!manual_reallocate_id.empty()) {
        trigger_reallocate(manual_reallocate_id, "MANUAL");
    }
}

void DashboardApp::render_watchdog_tab() {
    render_tab_header("Watchdog Rules", "Configure profitability floors, warmup grace periods, and automatic reallocation.");

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (DrawNeonToggle("Auto-Reallocate Enabled", &config_.auto_reallocate_enabled)) changed = true;
        ImGui::Dummy(ImVec2(0, 4));
        if (DrawNeonToggle("Dry-Run Mode (Log Only, No POST)", &config_.dry_run_mode)) changed = true;

        ImGui::Dummy(ImVec2(0, 14));
        ImGui::PushItemWidth(280.0f);
        if (ImGui::InputScalar("Min Margin (e.g. 1.05 = +5%)", ImGuiDataType_Double, &config_.min_margin, nullptr, nullptr, "%.2f")) {
            config_.min_margin = std::clamp(config_.min_margin, 0.5, 3.0);
            changed = true;
        }
        int warmup_i = static_cast<int>(config_.warmup_sec);
        if (ImGui::InputInt("Warmup Grace Period (sec)", &warmup_i)) {
            config_.warmup_sec = static_cast<uint64_t>(std::max(0, warmup_i));
            changed = true;
        }
        int interval_i = static_cast<int>(config_.check_interval_sec);
        if (ImGui::InputInt("Check Interval (sec)", &interval_i)) {
            config_.check_interval_sec = static_cast<uint64_t>(std::max(5, interval_i));
            changed = true;
        }
        if (ImGui::InputInt("Max Consecutive Fails", &config_.max_consecutive_fails)) {
            config_.max_consecutive_fails = std::max(1, config_.max_consecutive_fails);
            changed = true;
        }
        ImGui::PopItemWidth();
    }

    ImGui::Dummy(ImVec2(0, 12));
    if (ImGui::Button("Save Watchdog Config", ImVec2(220, 34)) || changed) {
        std::lock_guard<std::mutex> lock(mutex_);
        config_.save_to_file(config_path_);
    }
}

void DashboardApp::render_salad_api_tab() {
    render_tab_header("SaladCloud API", "Enter your SaladCloud & Kryptex details below. Everything saves automatically to config.json.");

    bool changed = false;
    bool tunnel_toggled = false;
    bool new_tunnel_state = false;
    std::string tunnel_url_copy;
    std::string tunnel_status_copy;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        tunnel_url_copy = tunnel_url_;
        tunnel_status_copy = tunnel_status_;

        ImGui::PushItemWidth(400.0f);
        ImGuiInputTextFlags key_flags = show_api_key_ ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_Password;
        if (ImGui::InputText("SALAD_API_KEY", buf_api_key_, sizeof(buf_api_key_), key_flags)) {
            config_.salad_api_key = buf_api_key_;
            changed = true;
        }
        ImGui::SameLine();
        DrawNeonToggle("Show Key", &show_api_key_);

        if (ImGui::InputText("SALAD_ORG", buf_org_, sizeof(buf_org_))) {
            config_.salad_org = buf_org_;
            changed = true;
        }
        if (ImGui::InputText("SALAD_PROJECT", buf_project_, sizeof(buf_project_))) {
            config_.salad_project = buf_project_;
            changed = true;
        }
        if (ImGui::InputText("SALAD_GROUP", buf_group_, sizeof(buf_group_))) {
            config_.salad_group = buf_group_;
            changed = true;
        }
        if (ImGui::InputText("SALAD_PRIORITY", buf_priority_, sizeof(buf_priority_))) {
            config_.salad_priority = buf_priority_;
            changed = true;
        }
        if (ImGui::InputText("KRYPTEX_WALLET", buf_wallet_, sizeof(buf_wallet_))) {
            config_.kryptex_wallet = buf_wallet_;
            changed = true;
        }
        if (ImGui::InputInt("LISTEN_PORT (restart req)", &config_.listen_port)) {
            config_.listen_port = std::clamp(config_.listen_port, 1024, 65535);
            changed = true;
        }
        ImGui::PopItemWidth();

        ImGui::Dummy(ImVec2(0, 8));
        if (DrawNeonToggle("Built-in Public Tunnel (for salad-agent heartbeats)", &config_.enable_tunnel)) {
            changed = true;
            tunnel_toggled = true;
            new_tunnel_state = config_.enable_tunnel;
        }
    }

    if (tunnel_toggled) {
        if (new_tunnel_state) start_tunnel();
        else stop_tunnel();
    }

    if (!tunnel_url_copy.empty()) {
        ImGui::TextColored(ImVec4(0.18f, 0.92f, 0.54f, 1.0f), "DASHBOARD_URL: %s", tunnel_url_copy.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy URL")) {
            ImGui::SetClipboardText(tunnel_url_copy.c_str());
        }
    } else if (new_tunnel_state || tunnel_status_copy != "Off") {
        ImGui::TextDisabled("Tunnel Status: %s", tunnel_status_copy.c_str());
    }

    ImGui::Dummy(ImVec2(0, 12));
    if (ImGui::Button("Save config.json", ImVec2(200, 34)) || changed) {
        std::lock_guard<std::mutex> lock(mutex_);
        config_.save_to_file(config_path_);
    }
    ImGui::SameLine();
    if (ImGui::Button("Poll Salad & Kryptex Now", ImVec2(220, 34))) {
        force_pricing_refresh_.store(true);
    }
}

void DashboardApp::render_logs_tab() {
    render_tab_header("Watchdog Log", "Live stream of agent heartbeats, Kryptex market polls, and reallocation decisions.");

    DrawNeonToggle("Auto-scroll", &auto_scroll_logs_);
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear Logs")) {
        std::lock_guard<std::mutex> lock(mutex_);
        logs_.clear();
    }
    ImGui::Dummy(ImVec2(0, 6));

    ImGui::BeginChild("FullLogScroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& entry : logs_) {
            ImVec4 col(0.85f, 0.87f, 0.92f, 1.0f);
            if (entry.level == LogLevel::Warn) col = ImVec4(1.00f, 0.65f, 0.20f, 1.0f);
            else if (entry.level == LogLevel::Error) col = ImVec4(1.00f, 0.30f, 0.38f, 1.0f);
            else if (entry.level == LogLevel::Watchdog) col = ImVec4(0.32f, 0.88f, 1.00f, 1.0f);
            ImGui::TextColored(col, "[%s] %s", entry.timestamp.c_str(), entry.message.c_str());
        }
        if (auto_scroll_logs_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
    }
    ImGui::EndChild();
}

}  // namespace salad
