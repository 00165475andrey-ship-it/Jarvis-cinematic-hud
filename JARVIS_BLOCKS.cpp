// J.A.R.V.I.S. CINEMATIC HUD
// BLOCK 001 — Core foundation
// Target: Windows 10/11, C++17, Win32 API
// This block establishes application lifecycle, logging, configuration,
// module contracts, and the central message loop.
// Later blocks must extend these interfaces instead of duplicating them.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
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

    jarvis::Application application;
    return application.run(instance, showCommand);
}
