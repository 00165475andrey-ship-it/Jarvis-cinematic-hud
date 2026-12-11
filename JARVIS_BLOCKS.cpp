// J.A.R.V.I.S. CINEMATIC HUD
// BLOCK 001 — Core foundation
// Target: Windows 10/11, C++17, Win32 API
// This block establishes application lifecycle, logging, configuration,
// module contracts, and the central message loop.
// Later blocks must extend these interfaces instead of duplicating them.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <mutex>
#include <fstream>
#include <sstream>
#include <chrono>
#include <algorithm>
#include <cstdint>

namespace jarvis {

constexpr wchar_t kAppName[] = L"J.A.R.V.I.S. Cinematic HUD";
constexpr wchar_t kWindowClass[] = L"JarvisCinematicHudWindow";
constexpr UINT kTimerHeartbeat = 1;
constexpr UINT kHeartbeatMs = 1000;

enum class LogLevel : std::uint8_t {
    Debug,
    Info,
    Warning,
    Error
};

class Logger final {
public:
    static Logger& instance() {
        static Logger logger;
        return logger;
    }

    bool open(const std::wstring& path) {
        std::scoped_lock lock(mutex_);
        stream_.open(path, std::ios::out | std::ios::app);
        return stream_.is_open();
    }

    void write(LogLevel level, std::wstring_view message) {
        std::scoped_lock lock(mutex_);
        if (!stream_.is_open()) return;

        SYSTEMTIME now{};
        GetLocalTime(&now);

        stream_ << '['
                << now.wYear << '-'
                << now.wMonth << '-'
                << now.wDay << ' '
                << now.wHour << ':'
                << now.wMinute << ':'
                << now.wSecond << "] ";

        switch (level) {
        case LogLevel::Debug:   stream_ << "[DEBUG] "; break;
        case LogLevel::Info:    stream_ << "[INFO ] "; break;
        case LogLevel::Warning: stream_ << "[WARN ] "; break;
        case LogLevel::Error:   stream_ << "[ERROR] "; break;
        }

        stream_.write(message.data(),
                      static_cast<std::streamsize>(message.size()));
        stream_ << L'\n';
        stream_.flush();
    }

private:
    Logger() = default;
    std::mutex mutex_;
    std::wofstream stream_;
};

class Config final {
public:
    explicit Config(std::wstring filePath)
        : filePath_(std::move(filePath)) {}

    int readInt(const wchar_t* section,
                const wchar_t* key,
                int fallback) const {
        return static_cast<int>(
            GetPrivateProfileIntW(section, key, fallback,
                                  filePath_.c_str()));
    }

    std::wstring readString(const wchar_t* section,
                            const wchar_t* key,
                            const wchar_t* fallback) const {
        wchar_t buffer[512]{};
        GetPrivateProfileStringW(section, key, fallback,
                                 buffer, 512, filePath_.c_str());
        return buffer;
    }

    void writeInt(const wchar_t* section,
                  const wchar_t* key,
                  int value) const {
        wchar_t buffer[32]{};
        swprintf_s(buffer, L"%d", value);
        WritePrivateProfileStringW(section, key, buffer,
                                   filePath_.c_str());
    }

    void writeString(const wchar_t* section,
                     const wchar_t* key,
                     const std::wstring& value) const {
        WritePrivateProfileStringW(section, key, value.c_str(),
                                   filePath_.c_str());
    }

    const std::wstring& path() const noexcept {
        return filePath_;
    }

private:
    std::wstring filePath_;
};

struct AppContext {
    HINSTANCE instance = nullptr;
    HWND mainWindow = nullptr;
    bool running = false;
    bool visible = true;
    bool shuttingDown = false;
    Config* config = nullptr;
};

class IModule {
public:
    virtual ~IModule() = default;
    virtual std::wstring_view id() const noexcept = 0;
    virtual bool initialize(AppContext& context) = 0;
    virtual void update(AppContext& context,
                        std::chrono::milliseconds elapsed) = 0;
    virtual void shutdown(AppContext& context) noexcept = 0;
};

class ModuleManager final {
public:
    bool add(std::unique_ptr<IModule> module) {
        if (!module) return false;

        const auto name = module->id();
        if (name.empty()) return false;

        const auto duplicate = std::find_if(
            modules_.begin(), modules_.end(),
            [name](const auto& item) {
                return item->id() == name;
            });

        if (duplicate != modules_.end()) return false;
        modules_.push_back(std::move(module));
        return true;
    }

    bool initializeAll(AppContext& context) {
        for (auto& module : modules_) {
            if (!module->initialize(context)) {
                Logger::instance().write(
                    LogLevel::Error,
                    L"Module initialization failed.");
                shutdownAll(context);
                return false;
            }
            initialized_.push_back(module.get());
        }
        return true;
    }

    void updateAll(AppContext& context,
                   std::chrono::milliseconds elapsed) {
        if (context.shuttingDown) return;

        for (auto* module : initialized_) {
            module->update(context, elapsed);
        }
    }

    void shutdownAll(AppContext& context) noexcept {
        for (auto it = initialized_.rbegin();
             it != initialized_.rend(); ++it) {
            (*it)->shutdown(context);
        }
        initialized_.clear();
    }

    std::size_t count() const noexcept {
        return modules_.size();
    }

private:
    std::vector<std::unique_ptr<IModule>> modules_;
    std::vector<IModule*> initialized_;
};

// -----------------------------------------------------------------------------
// BLOCK 002 — GDI+ rendering foundation
// Provides the first visual layer: dark holographic surface, technical grid,
// reactor ring, title bar, status indicators, and reusable drawing primitives.
// Build requirement: link Gdiplus.lib (also declared below for MSVC).
// -----------------------------------------------------------------------------

#pragma comment(lib, "gdiplus.lib")

namespace jarvis {

class HudRenderer final {
public:
    static void paint(HWND window) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);

        RECT client{};
        GetClientRect(window, &client);
        const int width = client.right - client.left;
        const int height = client.bottom - client.top;

        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(
            Gdiplus::TextRenderingHintClearTypeGridFit);

        drawBackground(graphics, width, height);
        drawGrid(graphics, width, height);
        drawHeader(graphics, width);
        drawReactor(graphics, width, height);
        drawStatusPanel(graphics, width, height);

        EndPaint(window, &paint);
    }

private:
    static Gdiplus::Color color(BYTE alpha, BYTE red,
                                BYTE green, BYTE blue) {
        return Gdiplus::Color(alpha, red, green, blue);
    }

    static void drawBackground(Gdiplus::Graphics& g,
                               int width, int height) {
        Gdiplus::Rect area(0, 0, width, height);
        Gdiplus::LinearGradientBrush gradient(
            area,
            color(248, 3, 13, 27),
            color(248, 1, 5, 14),
            Gdiplus::LinearGradientModeVertical);
        g.FillRectangle(&gradient, area);

        Gdiplus::SolidBrush glow(color(24, 0, 155, 255));
        g.FillEllipse(&glow, width / 2 - 210, height / 2 - 210,
                      420, 420);
    }

    static void drawGrid(Gdiplus::Graphics& g,
                         int width, int height) {
        Gdiplus::Pen grid(color(24, 48, 174, 218), 1.0f);
        for (int x = 0; x < width; x += 32)
            g.DrawLine(&grid, x, 0, x, height);
        for (int y = 0; y < height; y += 32)
            g.DrawLine(&grid, 0, y, width, y);

        Gdiplus::Pen edge(color(110, 30, 190, 235), 1.4f);
        g.DrawRectangle(&edge, 8, 8,
                        std::max(0, width - 17),
                        std::max(0, height - 17));
    }

    static void drawHeader(Gdiplus::Graphics& g, int width) {
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font titleFont(&family, 17.0f,
                                Gdiplus::FontStyleBold,
                                Gdiplus::UnitPixel);
        Gdiplus::Font subFont(&family, 9.0f,
                              Gdiplus::FontStyleRegular,
                              Gdiplus::UnitPixel);

        Gdiplus::SolidBrush cyan(color(245, 100, 220, 255));
        Gdiplus::SolidBrush muted(color(180, 90, 170, 205));
        Gdiplus::PointF titlePoint(28.0f, 20.0f);
        Gdiplus::PointF subPoint(30.0f, 46.0f);

        g.DrawString(L"J.A.R.V.I.S.", -1, &titleFont,
                     titlePoint, &cyan);
        g.DrawString(L"CINEMATIC SYSTEM INTERFACE", -1,
                     &subFont, subPoint, &muted);

        Gdiplus::Pen line(color(120, 45, 190, 230), 1.0f);
        g.DrawLine(&line, 28, 68, width - 28, 68);

        Gdiplus::SolidBrush dot(color(255, 75, 235, 190));
        g.FillEllipse(&dot, width - 112, 31, 7, 7);
        g.DrawString(L"SYSTEM ONLINE", -1, &subFont,
                     Gdiplus::PointF(
                         static_cast<Gdiplus::REAL>(width - 98),
                         27.0f), &muted);
    }

    static void drawReactor(Gdiplus::Graphics& g,
                            int width, int height) {
        const Gdiplus::REAL cx = width * 0.5f;
        const Gdiplus::REAL cy = height * 0.53f;
        const Gdiplus::REAL radius = std::min(width, height) * 0.19f;

        Gdiplus::Pen outer(color(100, 20, 160, 255), 2.0f);
        Gdiplus::Pen middle(color(190, 60, 205, 255), 3.0f);
        Gdiplus::Pen inner(color(220, 115, 235, 255), 1.5f);
        Gdiplus::Pen detail(color(130, 45, 145, 210), 1.0f);

        g.DrawEllipse(&outer, cx - radius - 18, cy - radius - 18,
                      (radius + 18) * 2, (radius + 18) * 2);
        g.DrawEllipse(&middle, cx - radius, cy - radius,
                      radius * 2, radius * 2);
        g.DrawEllipse(&inner, cx - radius * 0.66f,
                      cy - radius * 0.66f,
                      radius * 1.32f, radius * 1.32f);

        for (int angle = 0; angle < 360; angle += 30) {
            g.DrawArc(&detail, cx - radius - 9, cy - radius - 9,
                      (radius + 9) * 2, (radius + 9) * 2,
                      static_cast<Gdiplus::REAL>(angle), 8.0f);
        }

        Gdiplus::SolidBrush core(color(65, 0, 150, 255));
        Gdiplus::SolidBrush center(color(230, 120, 230, 255));
        g.FillEllipse(&core, cx - radius * 0.43f,
                      cy - radius * 0.43f,
                      radius * 0.86f, radius * 0.86f);
        g.FillEllipse(&center, cx - 5, cy - 5, 10, 10);

        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font label(&family, 9.0f,
                            Gdiplus::FontStyleRegular,
                            Gdiplus::UnitPixel);
        Gdiplus::SolidBrush text(color(190, 115, 210, 235));
        g.DrawString(L"ARC INTERFACE", -1, &label,
                     Gdiplus::PointF(cx - 43, cy + radius + 34),
                     &text);
    }

    static void drawStatusPanel(Gdiplus::Graphics& g,
                                int width, int height) {
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font heading(&family, 10.0f,
                              Gdiplus::FontStyleBold,
                              Gdiplus::UnitPixel);
        Gdiplus::Font value(&family, 9.0f,
                            Gdiplus::FontStyleRegular,
                            Gdiplus::UnitPixel);
        Gdiplus::SolidBrush panel(color(90, 4, 28, 48));
        Gdiplus::Pen border(color(120, 30, 155, 205), 1.0f);
        Gdiplus::SolidBrush bright(color(225, 125, 220, 245));
        Gdiplus::SolidBrush dim(color(175, 95, 160, 190));

        const int panelWidth = 190;
        const int panelHeight = 82;
        const int left = 24;
        const int top = height - panelHeight - 24;
        Gdiplus::Rect box(left, top, panelWidth, panelHeight);

        g.FillRectangle(&panel, box);
        g.DrawRectangle(&border, box);
        g.DrawString(L"SYSTEM STATUS", -1, &heading,
                     Gdiplus::PointF(left + 12.0f, top + 10.0f),
                     &bright);
        g.DrawString(L"Core engine: initialized", -1, &value,
                     Gdiplus::PointF(left + 12.0f, top + 34.0f),
                     &dim);
        g.DrawString(L"Telemetry: awaiting modules", -1, &value,
                     Gdiplus::PointF(left + 12.0f, top + 53.0f),
                     &dim);

        Gdiplus::Pen accent(color(210, 45, 195, 235), 2.0f);
        g.DrawLine(&accent, width - 214, height - 24,
                   width - 24, height - 24);
    }
};

} // namespace jarvis

// End of BLOCK 002 — renderer implementation.


class Application final {
public:
    int run(HINSTANCE instance, int showCommand) {
        context_.instance = instance;
        config_ = std::make_unique<Config>(configPath());
        context_.config = config_.get();

        Logger::instance().open(logPath());
        Logger::instance().write(LogLevel::Info,
                                 L"Application startup.");

        if (!registerWindowClass()) {
            Logger::instance().write(LogLevel::Error,
                                     L"Window class registration failed.");
            return 1;
        }

        if (!createMainWindow(showCommand)) {
            Logger::instance().write(LogLevel::Error,
                                     L"Main window creation failed.");
            return 2;
        }

        context_.running = true;
        lastTick_ = std::chrono::steady_clock::now();

        MSG message{};
        while (context_.running) {
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) {
                    context_.running = false;
                    break;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }

            updateFrame();
            Sleep(1);
        }

        modules_.shutdownAll(context_);
        Logger::instance().write(LogLevel::Info,
                                 L"Application shutdown.");
        return static_cast<int>(message.wParam);
    }

    AppContext& context() noexcept {
        return context_;
    }

    ModuleManager& modules() noexcept {
        return modules_;
    }

private:
    static std::wstring executableDirectory() {
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);

        std::wstring result(path);
        const auto separator = result.find_last_of(L"\\/");
        if (separator != std::wstring::npos)
            result.resize(separator + 1);
        return result;
    }

    static std::wstring configPath() {
        return executableDirectory() + L"jarvis-hud.ini";
    }

    static std::wstring logPath() {
        return executableDirectory() + L"jarvis-hud.log";
    }

    bool registerWindowClass() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = context_.instance;
        wc.lpfnWndProc = &Application::windowProcedure;
        wc.lpszClassName = kWindowClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;

        if (RegisterClassExW(&wc)) return true;
        return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }

    bool createMainWindow(int showCommand) {
        context_.mainWindow = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            kWindowClass,
            kAppName,
            WS_POPUP,
            CW_USEDEFAULT, CW_USEDEFAULT,
            900, 600,
            nullptr, nullptr,
            context_.instance,
            this);

        if (!context_.mainWindow) return false;

        ShowWindow(context_.mainWindow, showCommand);
        UpdateWindow(context_.mainWindow);
        return true;
    }

    void updateFrame() {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - lastTick_);
        lastTick_ = now;

        modules_.updateAll(context_, elapsed);
    }

    static LRESULT CALLBACK windowProcedure(
        HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        Application* app = nullptr;

        if (message == WM_NCCREATE) {
            const auto* create =
                reinterpret_cast<const CREATESTRUCTW*>(lParam);
            app = static_cast<Application*>(create->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(app));
        } else {
            app = reinterpret_cast<Application*>(
                GetWindowLongPtrW(window, GWLP_USERDATA));
        }

        if (!app) {
            return DefWindowProcW(window, message, wParam, lParam);
        }

        return app->handleMessage(window, message, wParam, lParam);
    }

    LRESULT handleMessage(HWND window, UINT message,
                          WPARAM wParam, LPARAM lParam) {
        switch (message) {
        case WM_CLOSE:
            context_.shuttingDown = true;
            DestroyWindow(window);
            return 0;

        case WM_DESTROY:
            context_.running = false;
            PostQuitMessage(0);
            return 0;

        case WM_PAINT:
            HudRenderer::paint(window);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        default:
            return DefWindowProcW(window, message, wParam, lParam);
        }
    }

    AppContext context_{};
    ModuleManager modules_;
    std::unique_ptr<Config> config_;
    std::chrono::steady_clock::time_point lastTick_{};
};

} // namespace jarvis

int WINAPI wWinMain(HINSTANCE instance,
                    HINSTANCE,
                    PWSTR,
                    int showCommand) {
    // Per-monitor DPI awareness is requested before creating windows.
    SetProcessDpiAwarenessContext(
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    Gdiplus::GdiplusStartupInput gdiplusInput{};
    ULONG_PTR gdiplusToken = 0;
    if (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr)
        != Gdiplus::Ok) {
        return 3;
    }

    jarvis::Application application;
    const int result = application.run(instance, showCommand);
    Gdiplus::GdiplusShutdown(gdiplusToken);
    return result;
}
