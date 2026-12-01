#include "ui/dashboard_app.hpp"

#include <imgui.h>
#include <string>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <tchar.h>
#include <chrono>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
UINT g_ResizeWidth = 0;
UINT g_ResizeHeight = 0;

// Custom DirectX Volumetric Orb Shader (inspired by overlay.cpp)
ID3D11VertexShader* g_pCustomVS = nullptr;
ID3D11PixelShader* g_pCustomPS = nullptr;
ID3D11Buffer* g_pShaderConstantBuffer = nullptr;
ID3D11Texture2D* g_pShaderTexture = nullptr;
ID3D11RenderTargetView* g_pShaderRTV = nullptr;
ID3D11ShaderResourceView* g_pShaderSRV = nullptr;
ID3D11RasterizerState* g_pRasterizerState = nullptr;
bool g_bShaderLoaded = false;

struct ShaderConstants {
    float time;
    float resX;
    float resY;
    float padding;
};

const char* g_ShaderSource = R"(
cbuffer ShaderConstants : register(b0) {
    float time;
    float resX;
    float resY;
    float padding;
};

struct VS_OUTPUT {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VS_OUTPUT VS_Main(uint id : SV_VertexID) {
    VS_OUTPUT output;
    output.uv = float2((id << 1) & 2, id & 2);
    output.pos = float4(output.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}

float4 PS_Main(VS_OUTPUT input) : SV_Target {
    float2 uv = input.uv;
    float2 p = uv * 2.0 - 1.0;
    p.x *= resX / max(1.0, resY);
    float t = time * 0.45;

    // Obsidian base
    float3 col = float3(0.035, 0.038, 0.052);

    // Volumetric Orb 1: Cyan
    float2 c1 = float2(-0.85 + sin(t * 0.4) * 0.25, -0.55 + cos(t * 0.6) * 0.2);
    float d1 = length(p - c1);
    col += float3(0.0, 0.65, 0.95) * max(0.0, 0.55 - d1) * 0.65;

    // Volumetric Orb 2: Magenta
    float2 c2 = float2(0.85 - cos(t * 0.6) * 0.25, 0.55 + sin(t * 0.4) * 0.2);
    float d2 = length(p - c2);
    col += float3(0.95, 0.05, 0.50) * max(0.0, 0.60 - d2) * 0.55;

    // Volumetric Orb 3: Deep Violet
    float2 c3 = float2(sin(t * 0.25) * 0.25, cos(t * 0.35) * 0.2);
    float d3 = length(p - c3);
    col += float3(0.28, 0.05, 0.65) * max(0.0, 0.85 - d3) * 0.45;

    float vignette = 1.0 - length(uv * 2.0 - 1.0) * 0.55;
    col *= smoothstep(0.0, 1.0, vignette);
    col = max(col, float3(0.035, 0.038, 0.050));
    return float4(col, 1.0);
}
)";

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    if (pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool InitCustomDirectXShaders() {
    ID3DBlob* pVSBlob = nullptr;
    ID3DBlob* pPSBlob = nullptr;
    ID3DBlob* pErrorBlob = nullptr;

    HRESULT hr = D3DCompile(g_ShaderSource, std::strlen(g_ShaderSource), "OrbShader",
                            nullptr, nullptr, "VS_Main", "vs_5_0", 0, 0, &pVSBlob, &pErrorBlob);
    if (FAILED(hr)) {
        if (pErrorBlob) pErrorBlob->Release();
        return false;
    }
    g_pd3dDevice->CreateVertexShader(pVSBlob->GetBufferPointer(), pVSBlob->GetBufferSize(), nullptr, &g_pCustomVS);
    pVSBlob->Release();

    hr = D3DCompile(g_ShaderSource, std::strlen(g_ShaderSource), "OrbShader",
                    nullptr, nullptr, "PS_Main", "ps_5_0", 0, 0, &pPSBlob, &pErrorBlob);
    if (FAILED(hr)) {
        if (pErrorBlob) pErrorBlob->Release();
        return false;
    }
    g_pd3dDevice->CreatePixelShader(pPSBlob->GetBufferPointer(), pPSBlob->GetBufferSize(), nullptr, &g_pCustomPS);
    pPSBlob->Release();

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(ShaderConstants);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&cbDesc, nullptr, &g_pShaderConstantBuffer);

    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = 1280;
    texDesc.Height = 720;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_pd3dDevice->CreateTexture2D(&texDesc, nullptr, &g_pShaderTexture))) return false;
    if (FAILED(g_pd3dDevice->CreateRenderTargetView(g_pShaderTexture, nullptr, &g_pShaderRTV))) return false;
    if (FAILED(g_pd3dDevice->CreateShaderResourceView(g_pShaderTexture, nullptr, &g_pShaderSRV))) return false;

    D3D11_RASTERIZER_DESC rastDesc{};
    rastDesc.FillMode = D3D11_FILL_SOLID;
    rastDesc.CullMode = D3D11_CULL_NONE;
    g_pd3dDevice->CreateRasterizerState(&rastDesc, &g_pRasterizerState);

    return true;
}

void CleanupCustomShaders() {
    if (g_pRasterizerState) { g_pRasterizerState->Release(); g_pRasterizerState = nullptr; }
    if (g_pShaderSRV) { g_pShaderSRV->Release(); g_pShaderSRV = nullptr; }
    if (g_pShaderRTV) { g_pShaderRTV->Release(); g_pShaderRTV = nullptr; }
    if (g_pShaderTexture) { g_pShaderTexture->Release(); g_pShaderTexture = nullptr; }
    if (g_pShaderConstantBuffer) { g_pShaderConstantBuffer->Release(); g_pShaderConstantBuffer = nullptr; }
    if (g_pCustomPS) { g_pCustomPS->Release(); g_pCustomPS = nullptr; }
    if (g_pCustomVS) { g_pCustomVS->Release(); g_pCustomVS = nullptr; }
}

void RenderShaderBackground(float time_sec) {
    if (!g_bShaderLoaded || !g_pShaderRTV) return;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(g_pd3dDeviceContext->Map(g_pShaderConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        auto* sc = static_cast<ShaderConstants*>(mapped.pData);
        sc->time = time_sec;
        sc->resX = 1280.0f;
        sc->resY = 720.0f;
        sc->padding = 0.0f;
        g_pd3dDeviceContext->Unmap(g_pShaderConstantBuffer, 0);
    }

    D3D11_VIEWPORT vp{0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, 1.0f};
    g_pd3dDeviceContext->RSSetViewports(1, &vp);
    g_pd3dDeviceContext->RSSetState(g_pRasterizerState);
    g_pd3dDeviceContext->OMSetRenderTargets(1, &g_pShaderRTV, nullptr);

    g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_pd3dDeviceContext->VSSetShader(g_pCustomVS, nullptr, 0);
    g_pd3dDeviceContext->PSSetShader(g_pCustomPS, nullptr, 0);
    g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_pShaderConstantBuffer);
    g_pd3dDeviceContext->Draw(3, 0);
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL featureLevelArray[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT res = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
        featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain,
        &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags,
            featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain,
            &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    if (res != S_OK) return false;

    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D() {
    CleanupCustomShaders();
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;

    switch (msg) {
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) return 0;
            g_ResizeWidth = static_cast<UINT>(LOWORD(lParam));
            g_ResizeHeight = static_cast<UINT>(HIWORD(lParam));
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

}  // namespace

#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv_w = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string config_path;
    if (argv_w) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv_w[i], L"--config") == 0 && i + 1 < argc) {
                int len = WideCharToMultiByte(CP_UTF8, 0, argv_w[i + 1], -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) {
                    config_path.resize(static_cast<size_t>(len - 1));
                    WideCharToMultiByte(CP_UTF8, 0, argv_w[i + 1], -1, config_path.data(), len, nullptr, nullptr);
                }
                ++i;
            }
        }
        LocalFree(argv_w);
    }
    if (config_path.empty()) {
        if (GetFileAttributesA("config.json") != INVALID_FILE_ATTRIBUTES) {
            config_path = "config.json";
        } else {
            char exe_path[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
            std::string dir(exe_path);
            if (auto pos = dir.find_last_of("\\/"); pos != std::string::npos) {
                dir.resize(pos + 1);
            } else {
                dir.clear();
            }
            std::string exe_cfg = dir + "config.json";
            if (GetFileAttributesA(exe_cfg.c_str()) != INVALID_FILE_ATTRIBUTES) {
                config_path = exe_cfg;
            } else if (GetFileAttributesA((dir + "..\\config.json").c_str()) != INVALID_FILE_ATTRIBUTES) {
                config_path = dir + "..\\config.json";
            } else {
                config_path = exe_cfg;
            }
        }
    }

    ImGui_ImplWin32_EnableDpiAwareness();

    WNDCLASSEXW wc{
        sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L,
        GetModuleHandle(nullptr), nullptr, nullptr, nullptr, nullptr,
        L"SaladPearlWatchdogClass", nullptr
    };
    ::RegisterClassExW(&wc);

    HWND hwnd = ::CreateWindowW(
        wc.lpszClassName,
        L"SaladCloud Pearl Miner Watchdog",
        WS_OVERLAPPEDWINDOW,
        100, 80, 1440, 860,
        nullptr, nullptr, wc.hInstance, nullptr);

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    g_bShaderLoaded = InitCustomDirectXShaders();

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    // Load clean Segoe UI font if available on Windows
    if (GetFileAttributesA("C:\\Windows\\Fonts\\segoeui.ttf") != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 16.5f);
    }

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    salad::DashboardApp app(config_path);
    app.start();

    const auto start_tp = std::chrono::steady_clock::now();
    bool done = false;
    while (!done) {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }

        float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - start_tp).count();
        RenderShaderBackground(elapsed);

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        app.render_ui(g_bShaderLoaded ? static_cast<void*>(g_pShaderSRV) : nullptr);

        ImGui::Render();
        const float clear_color[4] = {0.035f, 0.038f, 0.052f, 1.0f};
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        g_pSwapChain->Present(1, 0);
    }

    app.stop();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}

#else

#include <GLFW/glfw3.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <cstdio>

#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv_w = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string config_path;
    if (argv_w) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv_w[i], L"--config") == 0 && i + 1 < argc) {
                int len = WideCharToMultiByte(CP_UTF8, 0, argv_w[i + 1], -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) {
                    config_path.resize(static_cast<size_t>(len - 1));
                    WideCharToMultiByte(CP_UTF8, 0, argv_w[i + 1], -1, config_path.data(), len, nullptr, nullptr);
                }
                ++i;
            }
        }
        LocalFree(argv_w);
    }
    if (config_path.empty()) {
        if (GetFileAttributesA("config.json") != INVALID_FILE_ATTRIBUTES) {
            config_path = "config.json";
        } else {
            char exe_path[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
            std::string dir(exe_path);
            if (auto pos = dir.find_last_of("\\/"); pos != std::string::npos) {
                dir.resize(pos + 1);
            } else {
                dir.clear();
            }
            std::string exe_cfg = dir + "config.json";
            if (GetFileAttributesA(exe_cfg.c_str()) != INVALID_FILE_ATTRIBUTES) {
                config_path = exe_cfg;
            } else if (GetFileAttributesA((dir + "..\\config.json").c_str()) != INVALID_FILE_ATTRIBUTES) {
                config_path = dir + "..\\config.json";
            } else {
                config_path = exe_cfg;
            }
        }
    }

    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

    GLFWwindow* window = glfwCreateWindow(1440, 860, "SaladCloud Pearl Miner Watchdog", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    salad::DashboardApp app(config_path);
    app.start();

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        app.render_ui(nullptr);

        ImGui::Render();
        int dw = 0, dh = 0;
        glfwGetFramebufferSize(window, &dw, &dh);
        glViewport(0, 0, dw, dh);
        glClearColor(0.035f, 0.038f, 0.052f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    app.stop();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

#endif
