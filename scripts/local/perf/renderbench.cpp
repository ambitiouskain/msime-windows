// Per-frame cost of a candidate-like msimeui scene (shadowed card, preedit and nine CJK
// candidates whose text changes every frame) on a composition swap chain: WARP vs hardware.
// usage: renderbench.exe warp|hw [frames]
#include "msimeui/Controls.h"
#include "msimeui/DeviceResources.h"
#include "msimeui/Layout.h"
#include "msimeui/Scene.h"

#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

int wmain(int argc, wchar_t **argv)
{
    const bool warp = argc > 1 && std::wstring(argv[1]) == L"warp";
    const int frames = argc > 2 ? _wtoi(argv[2]) : 400;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    msimeui::DeviceResources::SetSoftwareRendering(warp);

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"renderbench";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"renderbench", L"",
                                WS_POPUP, 200, 200, 720, 180, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    msimeui::DeviceResources resources;
    const auto t0 = std::chrono::steady_clock::now();
    if (!resources.EnsureForComposition(hwnd))
    {
        std::fprintf(stderr, "composition failed\n");
        return 1;
    }
    const double setupMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    const wchar_t *words[] = {L"你好", L"拟好", L"你", L"呢", L"泥", L"尼", L"倪", L"妮", L"逆", L"你好吗",
                              L"水杉输入法", L"候选", L"中文", L"整句", L"词频", L"学习"};
    std::vector<double> samples;
    auto renderFrame = [&](int frame) -> double {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        const auto start = std::chrono::steady_clock::now();
        msimeui::Brush brush;
        brush.fill = D2D1::ColorF(0x2B2B2B);
        brush.stroke = D2D1::ColorF(0x3A3A3A);
        brush.strokeWidth = 1.0f;
        brush.radiusX = brush.radiusY = 10.0f;
        auto card = std::make_shared<msimeui::Card>(brush, 8.0f);
        auto column = std::make_shared<msimeui::StackPanel>(4.0f);
        column->AddChild(std::make_shared<msimeui::TextBlock>(L"ni'hao'ma" + std::to_wstring(frame % 7), 16.0f,
                                                              D2D1::ColorF(0xE0E0E0)));
        auto row = std::make_shared<msimeui::HorizontalStackPanel>(14.0f);
        for (int i = 0; i < 9; ++i)
        {
            const std::wstring text = std::to_wstring(i + 1) + L"." + words[(frame + i * 3) % 16];
            row->AddChild(std::make_shared<msimeui::TextBlock>(text, 20.0f, D2D1::ColorF(0xE0E0E0), i == 0));
        }
        column->AddChild(row);
        card->AddChild(column);
        auto frameBox = std::make_shared<msimeui::Container>();
        frameBox->SetPadding({16.0f, 12.0f, 16.0f, 20.0f});
        frameBox->SetChild(card);
        msimeui::Scene scene;
        scene.SetRoot(frameBox);

        resources.BeginFrame();
        if (!resources.BeginDraw())
            return -1.0;
        ID2D1RenderTarget *target = resources.GetRenderTarget();
        target->Clear(D2D1::ColorF(0, 0.0f));
        scene.EnsureLayout({720.0f, 180.0f});
        scene.Render(resources);
        if (FAILED(resources.EndDraw()))
            return -1.0;
        resources.Present();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    for (int frame = 0; frame < frames; ++frame)
    {
        samples.push_back(renderFrame(frame));
        Sleep(2);
    }
    const double first = samples.front();
    std::vector<double> rest(samples.begin() + 1, samples.end());
    std::sort(rest.begin(), rest.end());
    auto pct = [&](double q) { return rest[static_cast<size_t>(q * (rest.size() - 1))]; };
    std::printf("{\"mode\":\"%ls\",\"setup_ms\":%.3f,\"first_frame_ms\":%.3f,\"p50_ms\":%.3f,\"p95_ms\":%.3f,"
                "\"p99_ms\":%.3f,\"max_ms\":%.3f,\"frames\":%zu}\n",
                warp ? L"warp" : L"hw", setupMs, first, pct(.5), pct(.95), pct(.99), rest.back(), samples.size());
    // After an idle trim the next frame rebuilds glyph and effect caches.
    double worst = 0.0;
    for (int round = 0; round < 10; ++round)
    {
        resources.TrimMemory();
        worst = (std::max)(worst, renderFrame(1000 + round));
    }
    std::printf("{\"after_trim_frame_worst_ms\":%.3f}\n", worst);
    return 0;
}
