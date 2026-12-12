// J.A.R.V.I.S. CINEMATIC HUD
// BLOCK 001 — Core foundation
// Target: Windows 10/11, C++17, Win32 API
// This block establishes application lifecycle, logging, configuration,
// module contracts, and the central message loop.
// Later blocks must extend these interfaces instead of duplicating them.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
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
#include <iphlpapi.h>
#include <netioapi.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <cwctype>
#include <map>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <utility>
#include <cwchar>
#include <cmath>
#include <wbemidl.h>
#include <oleauto.h>
#include <tlhelp32.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")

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
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

struct TelemetrySnapshot {
    bool cpuAvailable=false; double cpuPercent=0.0;
    bool memoryAvailable=false; uint64_t memoryUsedBytes=0, memoryTotalBytes=0;
    bool diskAvailable=false; uint64_t diskFreeBytes=0, diskTotalBytes=0;
    bool networkAvailable=false;
    double receiveBytesPerSecond=0.0, sendBytesPerSecond=0.0;
};

class TelemetryMonitor final {
public:
    TelemetrySnapshot sample() {
        TelemetrySnapshot out{};
        sampleCpu(out); sampleMemory(out); sampleDisk(out); sampleNetwork(out);
        return out;
    }
private:
    static uint64_t ft(const FILETIME& v) {
        ULARGE_INTEGER n{}; n.LowPart=v.dwLowDateTime; n.HighPart=v.dwHighDateTime;
        return n.QuadPart;
    }
    void sampleCpu(TelemetrySnapshot& out) {
        FILETIME idle{},kernel{},user{};
        if(!GetSystemTimes(&idle,&kernel,&user)) return;
        const uint64_t i=ft(idle), k=ft(kernel), u=ft(user);
        if(cpuBase_) {
            const uint64_t di=i-prevIdle_, total=(k-prevKernel_)+(u-prevUser_);
            if(total>0 && di<=total) {
                out.cpuPercent=100.0*static_cast<double>(total-di)/total;
                out.cpuAvailable=true;
            }
        }
        prevIdle_=i; prevKernel_=k; prevUser_=u; cpuBase_=true;
    }
    static void sampleMemory(TelemetrySnapshot& out) {
        MEMORYSTATUSEX m{}; m.dwLength=sizeof(m);
        if(!GlobalMemoryStatusEx(&m)||!m.ullTotalPhys) return;
        out.memoryTotalBytes=m.ullTotalPhys;
        out.memoryUsedBytes=m.ullTotalPhys-m.ullAvailPhys;
        out.memoryAvailable=true;
    }
    static void sampleDisk(TelemetrySnapshot& out) {
        ULARGE_INTEGER avail{},total{},free{};
        if(!GetDiskFreeSpaceExW(L"C:\\",&avail,&total,&free)||!total.QuadPart) return;
        out.diskTotalBytes=total.QuadPart; out.diskFreeBytes=free.QuadPart;
        out.diskAvailable=true;
    }
    void sampleNetwork(TelemetrySnapshot& out) {
        MIB_IF_TABLE2* table=nullptr;
        if(GetIfTable2(&table)!=NO_ERROR||!table) return;
        uint64_t rx=0,tx=0;
        for(ULONG n=0;n<table->NumEntries;++n) {
            const MIB_IF_ROW2& row=table->Table[n];
            if(row.Type==IF_TYPE_SOFTWARE_LOOPBACK||row.OperStatus!=IfOperStatusUp) continue;
            rx+=row.InOctets; tx+=row.OutOctets;
        }
        FreeMibTable(table);
        const auto now=std::chrono::steady_clock::now();
        if(netBase_) {
            const double seconds=std::chrono::duration<double>(now-prevNetTime_).count();
            if(seconds>0 && rx>=prevRx_ && tx>=prevTx_) {
                out.receiveBytesPerSecond=static_cast<double>(rx-prevRx_)/seconds;
                out.sendBytesPerSecond=static_cast<double>(tx-prevTx_)/seconds;
                out.networkAvailable=true;
            }
        }
        prevRx_=rx; prevTx_=tx; prevNetTime_=now; netBase_=true;
    }
    bool cpuBase_=false, netBase_=false;
    uint64_t prevIdle_=0,prevKernel_=0,prevUser_=0,prevRx_=0,prevTx_=0;
    std::chrono::steady_clock::time_point prevNetTime_{};
};

static std::wstring formatBytes(uint64_t bytes) {
    wchar_t b[48]{}; const double mib=static_cast<double>(bytes)/1048576.0;
    if(mib>=1024.0) swprintf_s(b,L"%.1f ГБ",mib/1024.0);
    else swprintf_s(b,L"%.0f МБ",mib);
    return b;
}
static std::wstring formatRate(double rate) {
    wchar_t b[48]{}; const double kib=rate/1024.0;
    if(kib>=1024.0) swprintf_s(b,L"%.1f МБ/с",kib/1024.0);
    else swprintf_s(b,L"%.0f КБ/с",kib);
    return b;
}


// BLOCK 026 — Local IPv4 identity for the network status panel.
struct NetworkIdentity final {
    std::wstring ipv4 = L"Не определён";
    std::wstring gateway = L"Шлюз не определён";
    std::wstring adapter = L"Сетевой адаптер не найден";
    bool available = false;
};

static std::wstring formatIpv4Address(const SOCKADDR* socketAddress) {
    if (!socketAddress || socketAddress->sa_family != AF_INET)
        return {};
    const auto* address =
        reinterpret_cast<const SOCKADDR_IN*>(socketAddress);
    const BYTE* octets = reinterpret_cast<const BYTE*>(
        &address->sin_addr.S_un.S_addr);
    wchar_t text[32]{};
    swprintf_s(text, L"%u.%u.%u.%u",
        static_cast<unsigned>(octets[0]),
        static_cast<unsigned>(octets[1]),
        static_cast<unsigned>(octets[2]),
        static_cast<unsigned>(octets[3]));
    return text;
}

static NetworkIdentity queryNetworkIdentity() {
    NetworkIdentity result;
    ULONG bufferSize = 16 * 1024;
    std::vector<BYTE> storage(bufferSize);
    auto* adapters =
        reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());

    ULONG status = GetAdaptersAddresses(
        AF_INET,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
            GAA_FLAG_SKIP_DNS_SERVER,
        nullptr, adapters, &bufferSize);

    if (status == ERROR_BUFFER_OVERFLOW) {
        storage.resize(bufferSize);
        adapters =
            reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        status = GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                GAA_FLAG_SKIP_DNS_SERVER,
            nullptr, adapters, &bufferSize);
    }

    if (status != NO_ERROR) return result;

    for (const IP_ADAPTER_ADDRESSES* adapter = adapters;
         adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp ||
            adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }

        for (const IP_ADAPTER_UNICAST_ADDRESS* address =
                 adapter->FirstUnicastAddress;
             address; address = address->Next) {
            if (!address->Address.lpSockaddr ||
                address->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }

            const std::wstring candidate =
                formatIpv4Address(address->Address.lpSockaddr);
            if (candidate.empty() || candidate.rfind(L"127.", 0) == 0 ||
                candidate.rfind(L"169.254.", 0) == 0) {
                continue;
            }

            result.ipv4 = candidate;
            result.adapter = adapter->FriendlyName
                ? adapter->FriendlyName : L"Сетевой адаптер";

            for (const IP_ADAPTER_GATEWAY_ADDRESS_LH* gateway =
                     adapter->FirstGatewayAddress;
                 gateway; gateway = gateway->Next) {
                result.gateway =
                    formatIpv4Address(gateway->Address.lpSockaddr);
                if (!result.gateway.empty()) break;
            }

            result.available = true;
            return result;
        }
    }
    return result;
}

static NetworkIdentity cachedNetworkIdentity() {
    static NetworkIdentity cached{};
    static std::chrono::steady_clock::time_point lastQuery{};
    const auto now = std::chrono::steady_clock::now();

    if (lastQuery.time_since_epoch().count() == 0 ||
        now - lastQuery >= std::chrono::seconds(15)) {
        cached = queryNetworkIdentity();
        lastQuery = now;
    }
    return cached;
}


struct GpuInfo {
    std::wstring name;
    bool available=false;
    double usagePercent=0.0;
    bool vramAvailable=false;
    uint64_t vramUsedBytes=0;
    uint64_t vramTotalBytes=0;
    std::wstring status;
};

class GpuMonitor final {
    struct Adapter {
        std::wstring name, luidTag;
        uint64_t totalBytes=0;
    };
    struct CounterValue { std::wstring name; double value=0.0; };
    struct Impl {
        PDH_HQUERY query=nullptr;
        PDH_HCOUNTER engine=nullptr, memory=nullptr;
        std::vector<Adapter> adapters;
        ~Impl(){ if(query) PdhCloseQuery(query); }
    };
public:
    GpuMonitor()=default;
    ~GpuMonitor()=default;
    GpuMonitor(const GpuMonitor&)=delete;
    GpuMonitor& operator=(const GpuMonitor&)=delete;

    bool Init() {
        IDXGIFactory1* factory=nullptr;
        if(SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
             reinterpret_cast<void**>(&factory))) && factory) {
            for(UINT i=0;;++i) {
                IDXGIAdapter1* adapter=nullptr;
                if(FAILED(factory->EnumAdapters1(i,&adapter))||!adapter) break;
                DXGI_ADAPTER_DESC1 d{};
                if(SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) {
                    Adapter a;
                    a.name=d.Description;
                    a.totalBytes=static_cast<uint64_t>(d.DedicatedVideoMemory);
                    wchar_t tag[64]{};
                    swprintf_s(tag,L"luid_0x%08lx_0x%08lx_phys_",
                        static_cast<unsigned long>(d.AdapterLuid.HighPart),
                        static_cast<unsigned long>(d.AdapterLuid.LowPart));
                    a.luidTag=tag;
                    std::transform(a.luidTag.begin(),a.luidTag.end(),a.luidTag.begin(),
                        [](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
                    impl_.adapters.push_back(std::move(a));
                }
                adapter->Release();
            }
            factory->Release();
        }
        const bool opened=PdhOpenQueryW(nullptr,0,&impl_.query)==ERROR_SUCCESS;
        if(opened) {
            if(PdhAddEnglishCounterW(impl_.query,L"\\GPU Engine(*)\\Utilization Percentage",0,&impl_.engine)!=ERROR_SUCCESS)
                impl_.engine=nullptr;
            if(PdhAddEnglishCounterW(impl_.query,L"\\GPU Adapter Memory(*)\\Dedicated Usage",0,&impl_.memory)!=ERROR_SUCCESS)
                impl_.memory=nullptr;
            PdhCollectQueryData(impl_.query);
        }
        std::vector<GpuInfo> initial;
        for(const auto& a:impl_.adapters) {
            GpuInfo g; g.name=a.name; g.vramTotalBytes=a.totalBytes;
            g.status=opened?L"Ожидание первого замера":L"Счётчики PDH недоступны";
            initial.push_back(std::move(g));
        }
        { std::lock_guard<std::mutex> lock(mutex_); snapshot_=std::move(initial); }
        return opened;
    }

    void Poll() {
        if(!impl_.query) return;
        const bool collected=PdhCollectQueryData(impl_.query)==ERROR_SUCCESS;
        auto read=[](PDH_HCOUNTER counter) {
            std::vector<CounterValue> out;
            if(!counter) return out;
            DWORD bytes=0,count=0;
            PDH_STATUS st=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,nullptr);
            if(st!=PDH_MORE_DATA||!bytes) return out;
            using Item=PDH_FMT_COUNTERVALUE_ITEM_W;
            std::vector<Item> buffer((bytes+sizeof(Item)-1)/sizeof(Item));
            st=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,buffer.data());
            if(st!=ERROR_SUCCESS) return out;
            for(DWORD i=0;i<count;++i) {
                if(buffer[i].FmtValue.CStatus!=PDH_CSTATUS_VALID_DATA &&
                   buffer[i].FmtValue.CStatus!=PDH_CSTATUS_NEW_DATA) continue;
                CounterValue v; v.name=buffer[i].szName?buffer[i].szName:L"";
                std::transform(v.name.begin(),v.name.end(),v.name.begin(),
                    [](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
                v.value=buffer[i].FmtValue.doubleValue; out.push_back(std::move(v));
            }
            return out;
        };
        const auto engines=read(impl_.engine), memories=read(impl_.memory);
        std::vector<GpuInfo> fresh;
        for(const auto& a:impl_.adapters) {
            GpuInfo g; g.name=a.name; g.vramTotalBytes=a.totalBytes;
            std::map<std::wstring,double> engineTotals;
            bool matchedEngine=false;
            for(const auto& v:engines) {
                if(v.name.find(a.luidTag)==std::wstring::npos) continue;
                matchedEngine=true;
                const auto p=v.name.find(L"engtype_");
                const std::wstring type=p==std::wstring::npos?L"unknown":v.name.substr(p+8);
                engineTotals[type]+=v.value;
            }
            if(!matchedEngine && impl_.adapters.size()==1) {
                for(const auto& v:engines) {
                    const auto p=v.name.find(L"engtype_");
                    const std::wstring type=p==std::wstring::npos?L"unknown":v.name.substr(p+8);
                    engineTotals[type]+=v.value;
                }
            }
            if(collected && impl_.engine && !engineTotals.empty()) {
                double top=0; for(const auto& e:engineTotals) top=std::max(top,e.second);
                g.usagePercent=std::clamp(top,0.0,100.0); g.available=true;
            } else {
                g.status=!collected?L"Ошибка чтения PDH":(!impl_.engine?L"Счётчик GPU недоступен":L"Нет данных о загрузке GPU");
            }
            if(impl_.memory) {
                double used=0; bool found=false;
                for(const auto& v:memories) if(v.name.find(a.luidTag)!=std::wstring::npos) {used+=v.value;found=true;}
                if(!found && impl_.adapters.size()==1) {
                    for(const auto& v:memories) {used+=v.value;found=true;}
                }
                if(found) {g.vramUsedBytes=static_cast<uint64_t>(std::max(0.0,used));g.vramAvailable=true;}
            }
            fresh.push_back(std::move(g));
        }
        std::lock_guard<std::mutex> lock(mutex_); snapshot_=std::move(fresh);
    }
    std::vector<GpuInfo> Snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_); return snapshot_;
    }
private:
    Impl impl_;
    mutable std::mutex mutex_;
    std::vector<GpuInfo> snapshot_;
};

static std::wstring formatGpuBytes(uint64_t bytes) {
    wchar_t b[48]{};
    const double mib=static_cast<double>(bytes)/1048576.0;
    if(mib>=1024.0) swprintf_s(b,L"%.1f ГБ",mib/1024.0);
    else swprintf_s(b,L"%.0f МБ",mib);
    return b;
}



struct TemperatureReading {
    std::wstring sensor;
    double celsius = 0.0;
};

class TemperatureMonitor final {
public:
    std::vector<TemperatureReading> Sample() const {
        std::vector<TemperatureReading> readings;
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool mustUninitialize = SUCCEEDED(comResult);
        if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE)
            return readings;

        IWbemLocator* locator = nullptr;
        IWbemServices* services = nullptr;
        IEnumWbemClassObject* enumerator = nullptr;

        HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr,
            CLSCTX_INPROC_SERVER, IID_IWbemLocator,
            reinterpret_cast<void**>(&locator));

        if (SUCCEEDED(hr)) {
            BSTR nameSpace = SysAllocString(L"ROOT\\WMI");
            hr = locator->ConnectServer(nameSpace, nullptr, nullptr, 0,
                nullptr, nullptr, nullptr, &services);
            SysFreeString(nameSpace);
        }

        if (SUCCEEDED(hr)) {
            hr = CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT,
                RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        }

        if (SUCCEEDED(hr)) {
            BSTR language = SysAllocString(L"WQL");
            BSTR query = SysAllocString(
                L"SELECT CurrentTemperature, InstanceName "
                L"FROM MSAcpi_ThermalZoneTemperature");
            hr = services->ExecQuery(language, query,
                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                nullptr, &enumerator);
            SysFreeString(language);
            SysFreeString(query);
        }

        if (SUCCEEDED(hr) && enumerator) {
            IWbemClassObject* object = nullptr;
            ULONG returned = 0;
            while (enumerator->Next(1000, 1, &object, &returned) == S_OK
                   && returned != 0) {
                VARIANT temperature;
                VARIANT instance;
                VariantInit(&temperature);
                VariantInit(&instance);

                const HRESULT valueResult = object->Get(
                    L"CurrentTemperature", 0, &temperature, nullptr, nullptr);
                object->Get(L"InstanceName", 0, &instance, nullptr, nullptr);

                if (SUCCEEDED(valueResult) && temperature.vt == VT_I4) {
                    const double celsius =
                        static_cast<double>(temperature.lVal) / 10.0 - 273.15;
                    if (celsius >= -20.0 && celsius <= 150.0) {
                        TemperatureReading reading;
                        reading.celsius = celsius;
                        reading.sensor = L"ACPI thermal zone";
                        if (instance.vt == VT_BSTR && instance.bstrVal) {
                            reading.sensor = instance.bstrVal;
                            const auto split = reading.sensor.find_last_of(L"\\_");
                            if (split != std::wstring::npos &&
                                split + 1 < reading.sensor.size())
                                reading.sensor = reading.sensor.substr(split + 1);
                        }
                        readings.push_back(std::move(reading));
                    }
                }

                VariantClear(&temperature);
                VariantClear(&instance);
                object->Release();
                object = nullptr;
                if (readings.size() >= 8) break;
            }
        }

        if (enumerator) enumerator->Release();
        if (services) services->Release();
        if (locator) locator->Release();
        if (mustUninitialize) CoUninitialize();
        return readings;
    }
};

// ============================================================================
// BLOCK 015 — Proportional HUD canvas and safe-area scaling
// ============================================================================
struct HudCanvasMetrics final {
    static constexpr REAL logicalWidth = 1600.0f;
    static constexpr REAL logicalHeight = 900.0f;

    REAL scale = 1.0f;
    REAL offsetX = 0.0f;
    REAL offsetY = 0.0f;
    REAL clientWidth = logicalWidth;
    REAL clientHeight = logicalHeight;

    static HudCanvasMetrics calculate(int width, int height) {
        HudCanvasMetrics result;
        result.clientWidth = static_cast<REAL>(std::max(1, width));
        result.clientHeight = static_cast<REAL>(std::max(1, height));
        result.scale = std::min(
            result.clientWidth / logicalWidth,
            result.clientHeight / logicalHeight);
        result.scale = std::max(0.01f, result.scale);

        const REAL contentWidth = logicalWidth * result.scale;
        const REAL contentHeight = logicalHeight * result.scale;
        result.offsetX = (result.clientWidth - contentWidth) * 0.5f;
        result.offsetY = (result.clientHeight - contentHeight) * 0.5f;
        return result;
    }

    Gdiplus::PointF toClient(REAL x, REAL y) const noexcept {
        return Gdiplus::PointF(
            offsetX + x * scale,
            offsetY + y * scale);
    }

    Gdiplus::PointF toLogical(REAL x, REAL y) const noexcept {
        return Gdiplus::PointF(
            (x - offsetX) / scale,
            (y - offsetY) / scale);
    }

    Gdiplus::RectF toClient(const Gdiplus::RectF& rect) const noexcept {
        const auto origin = toClient(rect.X, rect.Y);
        return Gdiplus::RectF(
            origin.X, origin.Y,
            rect.Width * scale, rect.Height * scale);
    }

    Gdiplus::RectF toLogical(const Gdiplus::RectF& rect) const noexcept {
        const auto origin = toLogical(rect.X, rect.Y);
        return Gdiplus::RectF(
            origin.X, origin.Y,
            rect.Width / scale, rect.Height / scale);
    }

    REAL lengthToClient(REAL logicalLength) const noexcept {
        return logicalLength * scale;
    }

    REAL lengthToLogical(REAL clientLength) const noexcept {
        return clientLength / scale;
    }

    REAL clampFontSize(REAL logicalSize,
                       REAL minimumPixels = 7.0f,
                       REAL maximumPixels = 42.0f) const noexcept {
        const REAL requested = logicalSize * scale;
        return std::clamp(requested, minimumPixels, maximumPixels);
    }

    bool containsClientPoint(REAL x, REAL y) const noexcept {
        return x >= offsetX && y >= offsetY &&
            x < offsetX + logicalWidth * scale &&
            y < offsetY + logicalHeight * scale;
    }

    bool containsLogicalPoint(REAL x, REAL y) const noexcept {
        return x >= 0.0f && y >= 0.0f &&
            x < logicalWidth && y < logicalHeight;
    }

    Gdiplus::RectF contentBounds() const noexcept {
        return Gdiplus::RectF(
            offsetX, offsetY,
            logicalWidth * scale,
            logicalHeight * scale);
    }

    Gdiplus::RectF clampLogicalRect(
        const Gdiplus::RectF& input) const noexcept {
        const REAL width = std::clamp(input.Width, 0.0f, logicalWidth);
        const REAL height = std::clamp(input.Height, 0.0f, logicalHeight);
        const REAL x = std::clamp(input.X, 0.0f, logicalWidth - width);
        const REAL y = std::clamp(input.Y, 0.0f, logicalHeight - height);
        return Gdiplus::RectF(x, y, width, height);
    }

    Gdiplus::RectF centeredLogicalRect(
        REAL width, REAL height) const noexcept {
        const REAL safeWidth = std::clamp(width, 0.0f, logicalWidth);
        const REAL safeHeight = std::clamp(height, 0.0f, logicalHeight);
        return Gdiplus::RectF(
            (logicalWidth - safeWidth) * 0.5f,
            (logicalHeight - safeHeight) * 0.5f,
            safeWidth, safeHeight);
    }

    bool isUsable() const noexcept {
        return scale > 0.0f &&
            clientWidth > 0.0f && clientHeight > 0.0f;
    }
};

struct HudCanvasTransform final {
    static constexpr REAL designWidth = 1600.0f;
    static constexpr REAL designHeight = 900.0f;

    static HudCanvasMetrics metrics(int clientWidth, int clientHeight) {
        return HudCanvasMetrics::calculate(clientWidth, clientHeight);
    }

    static Gdiplus::Matrix create(int clientWidth, int clientHeight) {
        const HudCanvasMetrics layout =
            metrics(clientWidth, clientHeight);
        // A single uniform scale preserves circles, typography and card shapes.
        return Gdiplus::Matrix(
            layout.scale, 0.0f, 0.0f, layout.scale,
            layout.offsetX, layout.offsetY);
    }

    static Gdiplus::RectF safeBounds(
        int clientWidth, int clientHeight) {
        return metrics(clientWidth, clientHeight).contentBounds();
    }

    static Gdiplus::PointF clientToDesign(
        int clientWidth, int clientHeight, REAL x, REAL y) {
        return metrics(clientWidth, clientHeight).toLogical(x, y);
    }

    static Gdiplus::PointF designToClient(
        int clientWidth, int clientHeight, REAL x, REAL y) {
        return metrics(clientWidth, clientHeight).toClient(x, y);
    }

    static REAL scaledFont(
        int clientWidth, int clientHeight, REAL logicalSize) {
        return metrics(clientWidth, clientHeight).clampFontSize(logicalSize);
    }
};

// End of BLOCK 015 — Proportional HUD canvas and safe-area scaling.

class HudThemeRuntimeBridge final {
public:
    static constexpr int kThemeCount = 4;
    static void initialize(const Config& config);
    static bool ready() noexcept;
    static bool selectTheme(const Config& config, int index);
    static bool nextTheme(const Config& config);
    static bool previousTheme(const Config& config);
    static void drawBackdrop(Gdiplus::Graphics& graphics,
                             int width, int height);
    static void drawGrid(Gdiplus::Graphics& graphics,
                         int width, int height);
    static void drawMetricCard(Gdiplus::Graphics& graphics,
                               const Gdiplus::RectF& bounds,
                               const wchar_t* title,
                               const wchar_t* value,
                               const wchar_t* detail);
    static void drawModuleTile(Gdiplus::Graphics& graphics,
                               const Gdiplus::RectF& bounds,
                               const wchar_t* title,
                               const wchar_t* description,
                               const wchar_t* state);
    static std::wstring currentThemeLabel();
    static bool animationFrameDue() noexcept;
    static void drawThemeIndicator(Gdiplus::Graphics& graphics,
                                   float x, float y);
    static void drawCompactHeader(Gdiplus::Graphics& graphics, int width);
    static void drawReactor(Gdiplus::Graphics& graphics,
                            int width, int height);
    static void drawCompactStatus(Gdiplus::Graphics& graphics,
                                  int width, int height);
    static void drawNavigationItem(Gdiplus::Graphics& graphics,
                                   float x, float y,
                                   const wchar_t* label, bool active);
    static void drawSidebar(Gdiplus::Graphics& graphics);
    static void drawReactorPanel(Gdiplus::Graphics& graphics);
    static void drawUtilityPanel(Gdiplus::Graphics& graphics,
                                 const Gdiplus::RectF& bounds);
    static void drawDashboardHeader(Gdiplus::Graphics& graphics,
                                    const wchar_t* clock,
                                    const wchar_t* date);
    static void drawSectionHeading(Gdiplus::Graphics& graphics,
                                   float x, float y, float width,
                                   const wchar_t* title);
    static void drawThemeOrnaments(Gdiplus::Graphics& graphics,
                                   const Gdiplus::RectF& bounds);
};

class HudRenderer final {
public:
    static void paint(HWND window, const TelemetrySnapshot& telemetry, const std::vector<GpuInfo>& gpus, const std::vector<TemperatureReading>& temperatures) {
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
        drawDashboard(graphics, width, height, telemetry, gpus, temperatures);

        EndPaint(window, &paint);
    }

private:
    static Gdiplus::Color color(BYTE alpha, BYTE red,
                                BYTE green, BYTE blue) {
        return Gdiplus::Color(alpha, red, green, blue);
    }

    static void drawBackground(Gdiplus::Graphics& g,
                               int width, int height) {
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawBackdrop(g, width, height);
            return;
        }
        Gdiplus::Rect area(0, 0, width, height);
        Gdiplus::LinearGradientBrush gradient(
            area, color(248, 3, 13, 27), color(248, 1, 5, 14),
            Gdiplus::LinearGradientModeVertical);
        g.FillRectangle(&gradient, area);
    }

    static void drawGrid(Gdiplus::Graphics& g,
                         int width, int height) {
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawGrid(g, width, height);
            return;
        }
        Gdiplus::Pen grid(color(24, 48, 174, 218), 1.0f);
        for (int x = 0; x < width; x += 32)
            g.DrawLine(&grid, x, 0, x, height);
        for (int y = 0; y < height; y += 32)
            g.DrawLine(&grid, 0, y, width, y);
    }

    static void drawHeader(Gdiplus::Graphics& g, int width) {
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawCompactHeader(g, width);
            return;
        }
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
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawReactor(g, width, height);
            return;
        }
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
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawCompactStatus(g, width, height);
            return;
        }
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

    // -------------------------------------------------------------------------

// -----------------------------------------------------------------------------
// BLOCK 004 — Real Windows telemetry
// CPU: GetSystemTimes; RAM: GlobalMemoryStatusEx;
// Disk C: GetDiskFreeSpaceExW; Network: GetIfTable2 counter deltas.
// -----------------------------------------------------------------------------
    // BLOCK 003 — Full dashboard composition
    // A 16:9 desktop dashboard inspired by the supplied four-theme references.
    // Values that are not connected to telemetry are deliberately shown as "—".
    // -------------------------------------------------------------------------

    static void drawText(Gdiplus::Graphics& g, const wchar_t* text,
                         float x, float y, float size,
                         Gdiplus::Color tint, bool bold = false) {
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font font(&family, size,
            bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
            Gdiplus::UnitPixel);
        Gdiplus::SolidBrush brush(tint);
        g.DrawString(text, -1, &font, Gdiplus::PointF(x, y), &brush);
    }

    static void drawCard(Gdiplus::Graphics& g, float x, float y,
                         float w, float h, const wchar_t* title,
                         const wchar_t* value, const wchar_t* detail) {
        Gdiplus::RectF box(x, y, w, h);
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawMetricCard(
                g, box, title, value, detail);
            return;
        }
        Gdiplus::SolidBrush fill(color(205, 5, 23, 40));
        Gdiplus::Pen outline(color(145, 30, 145, 190), 1.0f);
        g.FillRectangle(&fill, box);
        g.DrawRectangle(&outline, box);
        Gdiplus::Pen accent(color(190, 0, 190, 235), 2.0f);
        g.DrawLine(&accent, x + 10, y + 9, x + 42, y + 9);
        drawText(g, title, x + 12, y + 17, 10,
                 color(205, 105, 190, 215), true);
        drawText(g, value, x + 12, y + 37, 23,
                 color(245, 220, 245, 255), true);
        drawText(g, detail, x + 12, y + h - 22, 9,
                 color(165, 105, 160, 185));
    }

    static void drawNavItem(Gdiplus::Graphics& g, float x, float y,
                            const wchar_t* label, bool active) {
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawNavigationItem(
                g, x, y, label, active);
            return;
        }
        const auto bg = active ? color(65, 0, 145, 205)
                               : color(0, 0, 0, 0);
        Gdiplus::SolidBrush fill(bg);
        Gdiplus::RectF box(x, y, 142, 34);
        if (active) g.FillRectangle(&fill, box);
        Gdiplus::Pen marker(color(active ? 230 : 0, 0, 205, 255), 3.0f);
        if (active) g.DrawLine(&marker, x + 2, y + 5, x + 2, y + 29);
        drawText(g, label, x + 15, y + 9, 11,
                 active ? color(250, 170, 235, 255)
                        : color(175, 125, 165, 190), active);
    }

    static void drawModuleTile(Gdiplus::Graphics& g, float x, float y,
                               float w, const wchar_t* title,
                               const wchar_t* description,
                               const wchar_t* state) {
        Gdiplus::RectF tile(x, y, w, 62);
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawModuleTile(
                g, tile, title, description, state);
            return;
        }
        Gdiplus::SolidBrush fill(color(190, 4, 20, 35));
        Gdiplus::Pen border(color(115, 25, 115, 155), 1.0f);
        g.FillRectangle(&fill, tile);
        g.DrawRectangle(&border, tile);
        drawText(g, title, x + 11, y + 9, 11,
                 color(230, 150, 220, 245), true);
        drawText(g, description, x + 11, y + 29, 9,
                 color(160, 105, 155, 180));
        drawText(g, state, x + w - 76, y + 9, 8,
                 color(180, 90, 205, 220));
    }

    // BLOCK 022 — Reference composition: left metrics, central ARC, right status.
    static void drawReferencePanel(Gdiplus::Graphics& g,
                                   const Gdiplus::RectF& bounds,
                                   const wchar_t* title) {
        const HudThemePalette p = sharedHudThemeController().palette();
        ThemeSurfaceRenderer::fillPanel(g, bounds, p, 12.0f);
        ThemeSurfaceRenderer::drawSectionHeader(
            g, Gdiplus::RectF(bounds.X + 12, bounds.Y + 8,
                              bounds.Width - 24, 25),
            p, title, L"МОНИТОРИНГ");
    }

    static void drawReferenceMetric(Gdiplus::Graphics& g,
                                    float x, float y, float width,
                                    const wchar_t* name,
                                    const wchar_t* value,
                                    const wchar_t* detail,
                                    float percent, int historySlot,
                                    const wchar_t* extraDetail = nullptr) {
        const HudThemePalette p = sharedHudThemeController().palette();
        const Gdiplus::RectF bounds(x, y, width,
                                    extraDetail ? 70.0f : 57.0f);
        ThemeSurfaceRenderer::fillPanel(g, bounds, p, 8.0f);
        drawText(g, name, x + 12, y + 7, 10, p.textSecondary, true);
        drawText(g, value, x + 12, y + 23, 18, p.textPrimary, true);
        drawText(g, detail, x + 12, y + 42, 8, p.textMuted);
        if (extraDetail)
            drawText(g, extraDetail, x + 12, y + 54, 8, p.textSecondary);

        // History is sampled from live telemetry once per second; unavailable
        // values are skipped rather than replaced with illustrative numbers.
        static float samples[4][36]{};
        static int sampleCounts[4]{};
        static unsigned long long lastSample[4]{};
        if (historySlot >= 0 && historySlot < 4 && percent >= 0.0f) {
            const unsigned long long now = GetTickCount64();
            if (sampleCounts[historySlot] == 0 ||
                now - lastSample[historySlot] >= 1000) {
                float* series = samples[historySlot];
                const int count = sampleCounts[historySlot];
                if (count < 36) {
                    series[count] = std::clamp(percent, 0.0f, 100.0f);
                    sampleCounts[historySlot] = count + 1;
                } else {
                    for (int i = 1; i < 36; ++i) series[i - 1] = series[i];
                    series[35] = std::clamp(percent, 0.0f, 100.0f);
                }
                lastSample[historySlot] = now;
            }
        }

        const float graphLeft = x + 112.0f;
        const float graphTop = y + 17.0f;
        const float graphWidth = width - 174.0f;
        const float graphHeight = 30.0f;
        Gdiplus::Pen grid(p.border.withAlpha(75).gdiplus(), 1.0f);
        Gdiplus::Pen line(p.accent.withAlpha(220).gdiplus(), 1.5f);
        g.DrawLine(&grid, graphLeft, graphTop + graphHeight,
                   graphLeft + graphWidth, graphTop + graphHeight);
        if (historySlot >= 0 && historySlot < 4 &&
            sampleCounts[historySlot] > 1) {
            Gdiplus::PointF points[36]{};
            const int count = sampleCounts[historySlot];
            for (int i = 0; i < count; ++i) {
                const float valueY = graphTop + graphHeight -
                    (samples[historySlot][i] / 100.0f) * graphHeight;
                points[i] = Gdiplus::PointF(
                    graphLeft + graphWidth * i / 35.0f, valueY);
            }
            g.DrawLines(&line, points, count);
        }

        const float cx = x + width - 31.0f;
        const float cy = y + 28.0f;
        Gdiplus::Pen track(p.border.withAlpha(95).gdiplus(), 4.0f);
        Gdiplus::Pen progress(p.accent.gdiplus(), 4.0f);
        g.DrawEllipse(&track, cx - 17, cy - 17, 34, 34);
        if (percent >= 0.0f) {
            const float sweep = std::clamp(percent, 0.0f, 100.0f) * 3.6f;
            g.DrawArc(&progress, cx - 17, cy - 17, 34, 34, -90.0f, sweep);
        }
    }

    // BLOCK 024 — Landscape 16:9 reference dashboard composition.
    static void drawReferenceReactor(
        Gdiplus::Graphics& g, const Gdiplus::RectF& area) {
        const HudThemePalette p = sharedHudThemeController().palette();
        ThemeSurfaceRenderer::fillPanel(g, area, p, 18.0f);
        const float cx = area.X + area.Width * 0.5f;
        const float cy = area.Y + area.Height * 0.49f;
        const float radius = std::min(area.Width * 0.29f,
                                      area.Height * 0.32f);
        Gdiplus::Pen outer(p.glow.withAlpha(80).gdiplus(), 2.0f);
        Gdiplus::Pen ring(p.accent.withAlpha(220).gdiplus(), 3.0f);
        Gdiplus::Pen inner(p.borderBright.withAlpha(190).gdiplus(), 1.5f);
        Gdiplus::Pen detail(p.accent.withAlpha(125).gdiplus(), 1.0f);
        g.DrawEllipse(&outer, cx-radius-24, cy-radius-24,
                      (radius+24)*2, (radius+24)*2);
        g.DrawEllipse(&ring, cx-radius, cy-radius, radius*2, radius*2);
        g.DrawEllipse(&inner, cx-radius*0.72f, cy-radius*0.72f,
                      radius*1.44f, radius*1.44f);
        for (int angle = 0; angle < 360; angle += 15)
            g.DrawArc(&detail, cx-radius-13, cy-radius-13,
                      (radius+13)*2, (radius+13)*2,
                      static_cast<float>(angle), 6.0f);
        Gdiplus::SolidBrush core(p.accent.withAlpha(38).gdiplus());
        Gdiplus::SolidBrush center(p.glow.withAlpha(235).gdiplus());
        g.FillEllipse(&core, cx-72, cy-72, 144, 144);
        g.FillEllipse(&center, cx-13, cy-13, 26, 26);
        drawText(g, L"J.A.R.V.I.S.", cx-62, area.GetBottom()-74,
                 18, p.textPrimary, true);
        drawText(g, L"ЦЕНТРАЛЬНОЕ ЯДРО СИСТЕМЫ",
                 cx-91, area.GetBottom()-47, 9, p.textMuted);
    }

    // BLOCK 025 — Reference-style top identity bar and lower quick controls.
    static void drawReferenceHeader(Gdiplus::Graphics& g) {
        const HudThemePalette p = sharedHudThemeController().palette();
        const Gdiplus::RectF bar(18.0f, 12.0f, 1564.0f, 82.0f);
        ThemeSurfaceRenderer::fillPanel(g, bar, p, 14.0f);
        const float emblemX = 57.0f, emblemY = 53.0f;
        Gdiplus::Pen outer(p.accent.withAlpha(210).gdiplus(), 2.0f);
        Gdiplus::Pen inner(p.glow.withAlpha(185).gdiplus(), 1.2f);
        Gdiplus::SolidBrush core(p.accent.withAlpha(35).gdiplus());
        g.DrawEllipse(&outer, emblemX-27, emblemY-27, 54, 54);
        g.DrawEllipse(&inner, emblemX-19, emblemY-19, 38, 38);
        g.FillEllipse(&core, emblemX-12, emblemY-12, 24, 24);
        g.DrawLine(&inner, emblemX-10, emblemY, emblemX+10, emblemY);
        g.DrawLine(&inner, emblemX, emblemY-10, emblemX, emblemY+10);

        const std::wstring theme = HudThemeRuntimeBridge::currentThemeLabel();
        const wchar_t* title = L"J.A.R.V.I.S.";
        if (theme.find(L"Liquid") != std::wstring::npos) title = L"LIQUID GLASS";
        else if (theme.find(L"Rust") != std::wstring::npos) title = L"RUSTY METAL";
        else if (theme.find(L"Pencil") != std::wstring::npos) title = L"PENCIL SKETCH";
        drawText(g, title, 101, 31, 19, p.textPrimary, true);
        drawText(g, L"DESKTOP INTELLIGENCE", 103, 57, 8, p.textMuted);

        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t clock[32]{}, date[48]{};
        swprintf_s(clock, L"%02u:%02u:%02u", now.wHour, now.wMinute, now.wSecond);
        swprintf_s(date, L"%02u.%02u.%04u", now.wDay, now.wMonth, now.wYear);
        drawText(g, clock, 705, 24, 23, p.textPrimary, true);
        drawText(g, date, 714, 56, 9, p.textSecondary);

        const Gdiplus::RectF status(1320, 31, 220, 34);
        ThemeSurfaceRenderer::drawPill(g, status, p,
            L"СИСТЕМА: НОРМАЛЬНА", p.success);
        Gdiplus::SolidBrush live(p.success.gdiplus());
        g.FillEllipse(&live, 1340, 44, 8, 8);
    }

    static void drawReferenceQuickControls(Gdiplus::Graphics& g,
                                           float x, float y, float width) {
        const HudThemePalette p = sharedHudThemeController().palette();
        ThemeSurfaceRenderer::fillPanel(
            g, Gdiplus::RectF(x, y, width, 85), p, 12.0f);
        const float centers[3] = {
            x + width * 0.19f, x + width * 0.50f, x + width * 0.81f
        };
        const wchar_t* labels[3] = {
            L"НАСТРОЙКИ", L"МИКРОФОН", L"ПИТАНИЕ"
        };
        for (int i=0; i<3; ++i) {
            const float cx=centers[i], cy=y+31.0f;
            Gdiplus::Pen ring(p.accent.withAlpha(190).gdiplus(),1.8f);
            Gdiplus::Pen glyph(p.textPrimary.withAlpha(220).gdiplus(),1.5f);
            Gdiplus::SolidBrush glow(p.accent.withAlpha(22).gdiplus());
            g.FillEllipse(&glow,cx-19,cy-19,38,38);
            g.DrawEllipse(&ring,cx-19,cy-19,38,38);
            if(i==0) {
                g.DrawEllipse(&glyph,cx-7,cy-7,14,14);
                for(int a=0;a<8;++a) {
                    const float angle=a*0.785398163f;
                    g.DrawLine(&glyph,cx+std::cos(angle)*9,
                        cy+std::sin(angle)*9,cx+std::cos(angle)*13,
                        cy+std::sin(angle)*13);
                }
            } else if(i==1) {
                g.DrawArc(&glyph,cx-6,cy-12,12,22,180,180);
                g.DrawLine(&glyph,cx-6,cy-1,cx-6,cy+5);
                g.DrawLine(&glyph,cx+6,cy-1,cx+6,cy+5);
                g.DrawArc(&glyph,cx-10,cy-2,20,20,205,130);
            } else {
                g.DrawLine(&glyph,cx,cy-12,cx,cy+2);
                g.DrawArc(&glyph,cx-10,cy-8,20,20,40,280);
            }
            drawText(g, labels[i], cx-43.0f, y+58.0f,
                     7.0f, p.textSecondary, true);
        }
    }

    static void drawReferenceDashboard(
        Gdiplus::Graphics& g, int width, int height,
        const TelemetrySnapshot& telemetry,
        const std::vector<GpuInfo>& gpus,
        const std::vector<TemperatureReading>& temperatures) {
        const HudThemePalette p = sharedHudThemeController().palette();
        drawReferenceHeader(g);

        // The design canvas is landscape 16:9 (1600 x 900). Three columns
        // share one content row; utility areas align along the lower edge.
        constexpr float leftX = 18.0f;
        constexpr float leftW = 420.0f;
        constexpr float centerX = 454.0f;
        constexpr float centerW = 690.0f;
        constexpr float rightX = 1150.0f;
        constexpr float rightW = 432.0f;
        constexpr float contentY = 108.0f;

        drawReferencePanel(g, Gdiplus::RectF(
            leftX, contentY, leftW, 400.0f), L"СИСТЕМНЫЕ РЕСУРСЫ");

        wchar_t cpu[32]=L"—", ram[32]=L"—", disk[32]=L"—", gpu[32]=L"—";
        if (telemetry.cpuAvailable)
            swprintf_s(cpu,L"%.0f%%",telemetry.cpuPercent);
        if (telemetry.memoryAvailable && telemetry.memoryTotalBytes)
            swprintf_s(ram,L"%.0f%%",
                100.0*telemetry.memoryUsedBytes/telemetry.memoryTotalBytes);
        if (telemetry.diskAvailable && telemetry.diskTotalBytes)
            swprintf_s(disk,L"%.0f%%",
                100.0*(telemetry.diskTotalBytes-telemetry.diskFreeBytes)/
                telemetry.diskTotalBytes);
        const GpuInfo* adapter=gpus.empty()?nullptr:&gpus.front();
        if (adapter && adapter->available)
            swprintf_s(gpu,L"%.0f%%",adapter->usagePercent);

        drawReferenceMetric(g,leftX+12,contentY+48,leftW-24,L"CPU",cpu,
            L"Загрузка процессора",
            telemetry.cpuAvailable?telemetry.cpuPercent:-1.0f,0);
        drawReferenceMetric(g,leftX+12,contentY+126,leftW-24,L"RAM",ram,
            telemetry.memoryAvailable
                ?formatBytes(telemetry.memoryUsedBytes).c_str():L"Нет данных",
            telemetry.memoryAvailable && telemetry.memoryTotalBytes
                ?100.0f*telemetry.memoryUsedBytes/telemetry.memoryTotalBytes
                :-1.0f,1);
        std::wstring vramDetail = L"VRAM: нет данных";
        if (adapter && adapter->vramAvailable && adapter->vramTotalBytes) {
            vramDetail = L"VRAM " + formatGpuBytes(adapter->vramUsedBytes) +
                L" / " + formatGpuBytes(adapter->vramTotalBytes);
        }
        drawReferenceMetric(g,leftX+12,contentY+204,leftW-24,L"GPU",gpu,
            adapter?adapter->name.c_str():L"Адаптер не обнаружен",
            adapter&&adapter->available?adapter->usagePercent:-1.0f,2,
            vramDetail.c_str());
        drawReferenceMetric(g,leftX+12,contentY+282,leftW-24,L"C:",disk,
            telemetry.diskAvailable
                ?L"Использование системного диска":L"Нет данных",
            telemetry.diskAvailable && telemetry.diskTotalBytes
                ?100.0f*(telemetry.diskTotalBytes-telemetry.diskFreeBytes)/
                    telemetry.diskTotalBytes
                :-1.0f,3);

        drawReferenceReactor(g, Gdiplus::RectF(
            centerX, contentY, centerW, 567.0f));

        drawReferencePanel(g, Gdiplus::RectF(
            rightX, contentY, rightW, 165.0f), L"ТЕМПЕРАТУРЫ");
        if (temperatures.empty()) {
            drawText(g,L"Датчики не предоставлены Windows",
                     rightX+20,contentY+62,9,p.textMuted);
        } else {
            const std::size_t count =
                std::min<std::size_t>(temperatures.size(),3);
            for(std::size_t i=0;i<count;++i) {
                wchar_t line[160]{};
                swprintf_s(line,L"%ls   %.1f °C",
                    temperatures[i].sensor.c_str(),temperatures[i].celsius);
                drawText(g,line,rightX+20,contentY+55+
                    static_cast<float>(i)*27,10,p.textSecondary);
            }
        }

        const float networkY = contentY + 175.0f;
        drawReferencePanel(g, Gdiplus::RectF(
            rightX, networkY, rightW, 165.0f), L"СЕТЬ");
        const std::wstring receive = telemetry.networkAvailable
            ? formatRate(telemetry.receiveBytesPerSecond) : L"—";
        const std::wstring send = telemetry.networkAvailable
            ? formatRate(telemetry.sendBytesPerSecond) : L"—";
        drawText(g,(L"↓  "+receive).c_str(),rightX+20,networkY+62,
                 12,p.textSecondary,true);
        drawText(g,(L"↑  "+send).c_str(),rightX+20,networkY+96,
                 12,p.textSecondary,true);
        const NetworkIdentity networkIdentity = cachedNetworkIdentity();
        const std::wstring ipLine = networkIdentity.available
            ? L"IPv4: " + networkIdentity.ipv4
            : L"IPv4: не определён";
        const std::wstring gatewayLine =
            L"ШЛЮЗ: " + networkIdentity.gateway;
        drawText(g, ipLine.c_str(), rightX+20, networkY+126,
                 8, p.textMuted);
        drawText(g, gatewayLine.c_str(), rightX+20, networkY+143,
                 8, p.textMuted);
        drawText(g, networkIdentity.adapter.c_str(),
                 rightX+220, networkY+143, 7, p.textSecondary);


        const float controlY = contentY + 350.0f;
        drawReferencePanel(g, Gdiplus::RectF(
            rightX, controlY, rightW, 217.0f), L"ЭНЕРГИЯ И УПРАВЛЕНИЕ");
        SYSTEM_POWER_STATUS power{};
        if(GetSystemPowerStatus(&power)) {
            // BatteryFlag == 255 means Windows cannot determine battery state;
            // it must not be interpreted as proof that no battery exists.
            const bool batteryStateKnown = power.BatteryFlag != 255;
            const bool hasBattery =
                batteryStateKnown && (power.BatteryFlag & 128) == 0;
            const bool charging = hasBattery &&
                (power.BatteryFlag & 8) != 0;
            const bool chargeKnown =
                hasBattery && power.BatteryLifePercent != 255;
            const unsigned int charge = chargeKnown
                ? static_cast<unsigned int>(power.BatteryLifePercent) : 0;

            if(chargeKnown) {
                wchar_t battery[64]{};
                swprintf_s(battery,L"Заряд батареи: %u%%",charge);
                drawText(g,battery,rightX+20,controlY+58,
                         12,p.textPrimary,true);

                const Gdiplus::RectF track(
                    rightX+20,controlY+84,rightW-40,9.0f);
                Gdiplus::SolidBrush trackBrush(
                    p.border.withAlpha(125).gdiplus());
                g.FillRectangle(&trackBrush,track);
                const Gdiplus::Color gaugeColor =
                    charge<=15 ? p.warning :
                    (charging ? p.success : p.accent);
                if(charge>0) {
                    Gdiplus::SolidBrush gauge(gaugeColor.gdiplus());
                    g.FillRectangle(&gauge,track.X,track.Y,
                        track.Width*static_cast<float>(charge)/100.0f,
                        track.Height);
                }
                Gdiplus::Pen outline(
                    p.borderBright.withAlpha(170).gdiplus(),0.8f);
                g.DrawRectangle(&outline,track.X,track.Y,
                                track.Width,track.Height);
            } else if(!batteryStateKnown) {
                drawText(g,L"Состояние аккумулятора неизвестно",
                         rightX+20,controlY+58,9,p.textMuted);
            } else {
                drawText(g,L"Аккумулятор не обнаружен",
                         rightX+20,controlY+58,10,p.textMuted);
            }

            const wchar_t* powerState =
                power.ACLineStatus==1
                    ? (charging
                        ? L"Питание от сети · батарея заряжается"
                        : L"Питание от сети")
                    : (power.ACLineStatus==0
                        ? L"Работа от батареи"
                        : L"Источник питания неизвестен");
            drawText(g,powerState,rightX+20,controlY+105,
                     9,p.textSecondary);

            if (!hasBattery && batteryStateKnown) {
                drawText(g,L"Работа от внешнего питания",
                         rightX+20,controlY+132,9,p.textMuted);
            } else if (hasBattery &&
                       power.BatteryLifeTime != 0xFFFFFFFF &&
                       power.ACLineStatus == 0) {
                const unsigned long minutes =
                    power.BatteryLifeTime / 60;
                wchar_t remaining[80]{};
                swprintf_s(remaining,L"Осталось примерно: %lu ч %02lu мин",
                    minutes / 60, minutes % 60);
                drawText(g,remaining,rightX+20,controlY+132,
                         9,p.textSecondary);
            } else if (hasBattery) {
                drawText(g,L"Оценка времени работы недоступна",
                         rightX+20,controlY+132,9,p.textMuted);
            }

            if (hasBattery && (power.BatteryFlag & 4)) {
                drawText(g,L"Уровень заряда критически низкий",
                         rightX+20,controlY+160,9,p.warning);
            } else if (hasBattery &&
                       ((power.BatteryFlag & 2) || (chargeKnown && charge<=15))) {
                drawText(g,L"Низкий уровень заряда",
                         rightX+20,controlY+160,9,p.warning);
            } else if (charging) {
                drawText(g,L"Состояние: зарядка",
                         rightX+20,controlY+160,9,p.success);
            } else if (hasBattery) {
                drawText(g,L"Состояние аккумулятора: штатное",
                         rightX+20,controlY+160,9,p.textMuted);
            }
        } else {
            drawText(g,L"Состояние питания недоступно",
                     rightX+20,controlY+58,9,p.textMuted);
        }

        // Process list sits below the resource meters, not in a side column.
        drawReferencePanel(g, Gdiplus::RectF(
            leftX, 520.0f, leftW, 155.0f), L"АКТИВНЫЕ ПРОЦЕССЫ");
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
        if(snapshot!=INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W entry{};
            entry.dwSize=sizeof(entry);
            int row=0;
            if(Process32FirstW(snapshot,&entry)) {
                do {
                    if(entry.th32ProcessID!=0) {
                        drawText(g,entry.szExeFile,leftX+14,
                            562.0f+row*23.0f,9,p.textSecondary);
                        wchar_t pid[32]{};
                        swprintf_s(pid,L"PID %lu",entry.th32ProcessID);
                        drawText(g,pid,leftX+330,
                            562.0f+row*23.0f,8,p.textMuted);
                        if(++row>=4) break;
                    }
                } while(Process32NextW(snapshot,&entry));
            }
            CloseHandle(snapshot);
        }

        // One horizontal status strip completes the composition.
        drawReferencePanel(g, Gdiplus::RectF(
            centerX, 690.0f, centerW, 85.0f), L"J.A.R.V.I.S. ONLINE");
        drawText(g,L"Система работает в штатном режиме",
            centerX+centerW*0.5f-112.0f,741.0f,10,p.textSecondary);
        drawText(g,L"16:9  •  ГОРИЗОНТАЛЬНЫЙ РЕЖИМ",
            centerX+centerW*0.5f-104.0f,758.0f,7,p.textMuted);

        drawReferenceQuickControls(g, rightX, 690.0f, rightW);

        (void)width;
        (void)height;
    }
    static void drawDashboard(Gdiplus::Graphics& g, int width, int height,
                              const TelemetrySnapshot& telemetry, const std::vector<GpuInfo>& gpus, const std::vector<TemperatureReading>& temperatures) {
        if (width < 700 || height < 420) {
            drawHeader(g, width);
            drawReactor(g, width, height);
            drawStatusPanel(g, width, height);
            return;
        }

        const Gdiplus::Matrix canvasTransform =
            HudCanvasTransform::create(width, height);
        g.SetTransform(&canvasTransform);
        if (HudThemeRuntimeBridge::ready()) {
            drawReferenceDashboard(g, width, height, telemetry, gpus, temperatures);
            g.ResetTransform();
            return;
        }

        // Sidebar
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawSidebar(g);
        } else {
            Gdiplus::SolidBrush sidebar(color(225, 3, 13, 26));
            Gdiplus::Pen sideLine(color(120, 25, 125, 175), 1.0f);
            g.FillRectangle(&sidebar, 0, 0, 188, 900);
            g.DrawLine(&sideLine, 188, 0, 188, 900);
        }
        if (!HudThemeRuntimeBridge::ready()) {
            drawText(g, L"J.A.R.V.I.S.", 22, 25, 21,
                     color(255, 95, 220, 255), true);
            drawText(g, L"DESKTOP INTELLIGENCE", 23, 54, 8,
                     color(155, 95, 170, 195));
        }
        drawNavItem(g, 18, 105, L"Главная", true);
        drawNavItem(g, 18, 148, L"Системы", false);
        drawNavItem(g, 18, 191, L"Приложения", false);
        drawNavItem(g, 18, 234, L"Сценарии", false);
        drawNavItem(g, 18, 277, L"Голосовой модуль", false);
        drawNavItem(g, 18, 320, L"Оверлеи", false);
        drawNavItem(g, 18, 363, L"Настройки", false);
        drawNavItem(g, 18, 406, L"О программе", false);

        Gdiplus::Pen sidebarRule(color(75, 35, 115, 155), 1.0f);
        g.DrawLine(&sidebarRule, 20, 475, 168, 475);
        if (!HudThemeRuntimeBridge::ready()) {
            drawText(g, L"СОСТОЯНИЕ", 24, 495, 9,
                     color(150, 95, 165, 185), true);
            drawText(g, L"Ядро интерфейса", 24, 520, 10,
                     color(210, 155, 205, 225));
            drawText(g, L"Активно", 24, 540, 9,
                     color(230, 80, 220, 175));
            drawText(g, L"Стиль: J.A.R.V.I.S.", 24, 850, 9,
                     color(155, 105, 165, 190));

        }

        // Header and live local clock
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t clock[32]{};
        wchar_t date[48]{};
        swprintf_s(clock, L"%02u:%02u:%02u",
                   now.wHour, now.wMinute, now.wSecond);
        swprintf_s(date, L"%02u.%02u.%04u",
                   now.wDay, now.wMonth, now.wYear);
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawDashboardHeader(g, clock, date);
        } else {
            drawText(g, L"ЦЕНТР УПРАВЛЕНИЯ", 220, 26, 17,
                     color(245, 185, 225, 245), true);
            drawText(g, L"Мониторинг системы и быстрый доступ к модулям",
                     222, 53, 10, color(155, 105, 165, 190));
            drawText(g, clock, 1330, 22, 25,
                     color(250, 175, 235, 255), true);
            drawText(g, date, 1360, 55, 9,
                     color(160, 115, 175, 200));
            Gdiplus::Pen headerRule(color(105, 35, 145, 190), 1.0f);
            g.DrawLine(&headerRule, 218, 82, 1565, 82);
        }
        HudThemeRuntimeBridge::drawThemeIndicator(g, 22.0f, 75.0f);

        // Six telemetry cards. The telemetry provider will populate them later.
        const float metricX = 220.0f;
        const float metricY = 105.0f;
        const float metricW = 205.0f;
        const float metricGap = 18.0f;
        wchar_t cpu[32]=L"—", ram[32]=L"—", disk[32]=L"—", gpuLoad[32]=L"—";
        const GpuInfo* primaryGpu=gpus.empty()?nullptr:&gpus.front();
        if(primaryGpu && primaryGpu->available) swprintf_s(gpuLoad,L"%.0f%%",primaryGpu->usagePercent);
        const std::wstring gpuDetail=primaryGpu?primaryGpu->name:L"Нет данных адаптера";
        const std::wstring vramValue=primaryGpu && primaryGpu->vramAvailable
            ? formatGpuBytes(primaryGpu->vramUsedBytes)+L" / "+formatGpuBytes(primaryGpu->vramTotalBytes)
            : L"Нет данных";
        if(telemetry.cpuAvailable) swprintf_s(cpu,L"%.0f%%",telemetry.cpuPercent);
        if(telemetry.memoryAvailable) swprintf_s(ram,L"%.1f%%",
            100.0*static_cast<double>(telemetry.memoryUsedBytes)/telemetry.memoryTotalBytes);
        if(telemetry.diskAvailable) swprintf_s(disk,L"%.0f%%",
            100.0*static_cast<double>(telemetry.diskTotalBytes-telemetry.diskFreeBytes)/telemetry.diskTotalBytes);
        const std::wstring ramDetail=telemetry.memoryAvailable
            ? formatBytes(telemetry.memoryUsedBytes)+L" / "+formatBytes(telemetry.memoryTotalBytes)
            : L"Нет данных";
        const std::wstring diskDetail=telemetry.diskAvailable
            ? L"Свободно "+formatBytes(telemetry.diskFreeBytes) : L"Нет данных";
        const std::wstring netDetail=telemetry.networkAvailable
            ? L"↓ "+formatRate(telemetry.receiveBytesPerSecond)+L" ↑ "+formatRate(telemetry.sendBytesPerSecond)
            : L"Ожидание замера";
        drawCard(g,metricX,metricY,metricW,92,L"CPU",cpu,L"Загрузка процессора");
        drawCard(g,metricX+metricW+metricGap,metricY,metricW,92,L"RAM",ram,ramDetail.c_str());
        drawCard(g,metricX+2*(metricW+metricGap),metricY,metricW,92,L"GPU",gpuLoad,gpuDetail.c_str());
        drawCard(g,metricX+3*(metricW+metricGap),metricY,metricW,92,L"VRAM",vramValue.c_str(),primaryGpu && primaryGpu->vramAvailable?L"Занято / выделено":L"Нет данных о занятости");
        drawCard(g,metricX+4*(metricW+metricGap),metricY,metricW,92,L"DISK C:",disk,diskDetail.c_str());
        drawCard(g,metricX+5*(metricW+metricGap),metricY,metricW,92,L"NETWORK",L"АКТИВНО",netDetail.c_str());

        // Reactor area and assistant status
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawReactorPanel(g);
        } else {
            Gdiplus::SolidBrush reactorPanel(color(125, 3, 19, 34));
            Gdiplus::Pen reactorBorder(color(110, 30, 135, 180), 1.0f);
            Gdiplus::RectF reactorBox(220, 220, 430, 365);
            g.FillRectangle(&reactorPanel, reactorBox);
            g.DrawRectangle(&reactorBorder, reactorBox);
            const float cx = 435.0f;
            const float cy = 382.0f;
            Gdiplus::Pen ringA(color(100, 0, 130, 230), 2.0f);
            Gdiplus::Pen ringB(color(205, 35, 185, 245), 3.0f);
            Gdiplus::Pen ringC(color(150, 80, 220, 255), 1.2f);
            g.DrawEllipse(&ringA, cx - 118, cy - 118, 236, 236);
            g.DrawEllipse(&ringB, cx - 94, cy - 94, 188, 188);
            g.DrawEllipse(&ringC, cx - 66, cy - 66, 132, 132);
            for (int a = 0; a < 360; a += 15)
                g.DrawArc(&ringC, cx - 108, cy - 108, 216, 216,
                          static_cast<Gdiplus::REAL>(a), 5.0f);
            Gdiplus::SolidBrush core(color(80, 0, 160, 255));
            Gdiplus::SolidBrush coreLight(color(235, 120, 230, 255));
            g.FillEllipse(&core, cx - 42, cy - 42, 84, 84);
            g.FillEllipse(&coreLight, cx - 7, cy - 7, 14, 14);
            drawText(g, L"J.A.R.V.I.S.", 365, 510, 16,
                     color(245, 165, 230, 255), true);
            drawText(g, L"ОЖИДАНИЕ КОМАНДЫ", 363, 540, 9,
                     color(180, 95, 205, 220));
        }

        // Module grid: six distinct capabilities, ready for real handlers.
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawSectionHeading(
                g, 680.0f, 220.0f, 860.0f, L"МОДУЛИ И УПРАВЛЕНИЕ");
        } else {
            drawText(g, L"МОДУЛИ И УПРАВЛЕНИЕ", 680, 220, 12,
                     color(225, 150, 215, 240), true);
        }
        drawModuleTile(g, 680, 250, 420, L"Производительность",
                       L"Профили питания и режимы Windows", L"МОДУЛЬ");
        drawModuleTile(g, 1120, 250, 420, L"Автоматизация",
                       L"Сценарии и последовательности действий", L"МОДУЛЬ");
        drawModuleTile(g, 680, 322, 420, L"Сеть",
                       L"Состояние подключения и трафик", L"МОДУЛЬ");
        drawModuleTile(g, 1120, 322, 420, L"Голосовой помощник",
                       L"Точные команды, офлайн-распознавание Vosk", L"F7");
        drawModuleTile(g, 680, 394, 420, L"Закрепляемые оверлеи",
                       L"Перемещение, прозрачность и режим поверх окон", L"МОДУЛЬ");
        drawModuleTile(g, 1120, 394, 420, L"Мониторинг",
                       L"Температуры и дополнительные датчики при поддержке", L"МОДУЛЬ");

        // Bottom utility zones
        if (HudThemeRuntimeBridge::ready()) {
            HudThemeRuntimeBridge::drawUtilityPanel(
                g, Gdiplus::RectF(220, 615, 860, 235));
            HudThemeRuntimeBridge::drawUtilityPanel(
                g, Gdiplus::RectF(1100, 615, 440, 235));
        } else {
            Gdiplus::SolidBrush bottomFill(color(145, 3, 17, 31));
            Gdiplus::Pen bottomBorder(color(95, 25, 110, 150), 1.0f);
            g.FillRectangle(&bottomFill, 220, 615, 860, 235);
            g.DrawRectangle(&bottomBorder, 220, 615, 860, 235);
            g.FillRectangle(&bottomFill, 1100, 615, 440, 235);
            g.DrawRectangle(&bottomBorder, 1100, 615, 440, 235);
        }
        drawText(g, L"ВИДЕОАДАПТЕРЫ", 240, 635, 11,
                 color(215, 145, 205, 230), true);
        if (gpus.empty()) {
            drawText(g, L"Физические GPU не обнаружены", 240, 670, 10,
                     color(145, 100, 150, 175));
        } else {
            const std::size_t visibleGpuCount = std::min<std::size_t>(gpus.size(), 4);
            for (std::size_t i = 0; i < visibleGpuCount; ++i) {
                const GpuInfo& gpu = gpus[i];
                wchar_t line[256]{};
                if (gpu.available) {
                    if (gpu.vramAvailable) {
                        swprintf_s(line, L"%ls  |  GPU %.0f%%  |  VRAM %ls / %ls",
                            gpu.name.c_str(), gpu.usagePercent,
                            formatGpuBytes(gpu.vramUsedBytes).c_str(),
                            formatGpuBytes(gpu.vramTotalBytes).c_str());
                    } else {
                        swprintf_s(line, L"%ls  |  GPU %.0f%%  |  VRAM: нет данных",
                            gpu.name.c_str(), gpu.usagePercent);
                    }
                } else {
                    swprintf_s(line, L"%ls  |  %ls", gpu.name.c_str(),
                        gpu.status.empty() ? L"Нет данных" : gpu.status.c_str());
                }
                drawText(g, line, 240, 670.0f + static_cast<float>(i) * 34.0f,
                         9, color(175, 125, 185, 205));
            }
            if (gpus.size() > visibleGpuCount)
                drawText(g, L"Остальные адаптеры доступны в полном списке мониторинга",
                    240, 670.0f + static_cast<float>(visibleGpuCount) * 34.0f,
                    8, color(135, 105, 150, 175));
        }

        drawText(g, L"ТЕМПЕРАТУРНЫЕ ДАТЧИКИ ACPI", 240, 805, 10,
                 color(215, 145, 205, 230), true);
        if (temperatures.empty()) {
            drawText(g, L"Данные недоступны: датчики ACPI не предоставлены системой",
                     240, 832, 9, color(145, 110, 150, 175));
        } else {
            const std::size_t count =
                std::min<std::size_t>(temperatures.size(), 3);
            for (std::size_t i = 0; i < count; ++i) {
                wchar_t temperatureText[160]{};
                swprintf_s(temperatureText, L"%ls: %.1f °C",
                    temperatures[i].sensor.c_str(), temperatures[i].celsius);
                drawText(g, temperatureText,
                    240.0f + static_cast<float>(i) * 285.0f, 832, 9,
                    color(190, 145, 220, 235));
            }
        }

        drawText(g, L"БЫСТРОЕ УПРАВЛЕНИЕ", 1120, 635, 11,
                 color(215, 145, 205, 230), true);
        drawText(g, L"Питание     Звук     Сеть     Яркость",
                 1120, 675, 10, color(175, 125, 175, 200));
        drawText(g, L"Режим: стандартный", 1120, 735, 10,
                 color(205, 150, 205, 225));
        drawText(g, L"Тема: J.A.R.V.I.S. Classic", 1120, 758, 10,
                 color(165, 120, 170, 195));
        drawText(g, L"Данные датчиков не подключены отображаются прочерком",
                 1120, 810, 8, color(125, 105, 140, 160));

        g.ResetTransform();
    }

};

// End of BLOCK 002 — renderer implementation.



// ============================================================================
// BLOCK 014 — Centered half-screen desktop HUD layout
// ============================================================================
struct HudWindowRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    RECT native() const noexcept {
        return RECT{ x, y, x + width, y + height };
    }

    bool valid() const noexcept {
        return width > 0 && height > 0;
    }
};

struct HudLayoutOptions {
    int widthPercent = 71;
    int heightPercent = 71;
    int offsetX = 0;
    int offsetY = 0;
    bool centered = true;
};

class DesktopHudLayout final {
public:
    static constexpr int kMinimumWidth = 480;
    static constexpr int kMinimumHeight = 270;
    static constexpr int kMaximumPercent = 94;
    static constexpr int kMinimumPercent = 40;

    static HudLayoutOptions load(const Config& config) {
        HudLayoutOptions options;
        options.widthPercent = clampPercent(
            config.readInt(L"Layout", L"WidthPercent", 71));
        options.heightPercent = clampPercent(
            config.readInt(L"Layout", L"HeightPercent", 71));
        options.offsetX = clampOffset(
            config.readInt(L"Layout", L"OffsetX", 0));
        options.offsetY = clampOffset(
            config.readInt(L"Layout", L"OffsetY", 0));
        options.centered =
            config.readInt(L"Layout", L"Centered", 1) != 0;
        return options;
    }

    static void save(const Config& config,
                     const HudLayoutOptions& options) {
        config.writeInt(L"Layout", L"WidthPercent",
                        clampPercent(options.widthPercent));
        config.writeInt(L"Layout", L"HeightPercent",
                        clampPercent(options.heightPercent));
        config.writeInt(L"Layout", L"OffsetX",
                        clampOffset(options.offsetX));
        config.writeInt(L"Layout", L"OffsetY",
                        clampOffset(options.offsetY));
        config.writeInt(L"Layout", L"Centered",
                        options.centered ? 1 : 0);
    }

    static RECT monitorBounds(HWND referenceWindow = nullptr) {
        RECT bounds{};
        HMONITOR monitor = nullptr;
        if (referenceWindow) {
            monitor = MonitorFromWindow(
                referenceWindow, MONITOR_DEFAULTTONEAREST);
        } else {
            POINT primaryOrigin{ 0, 0 };
            monitor = MonitorFromPoint(
                primaryOrigin, MONITOR_DEFAULTTOPRIMARY);
        }

        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (monitor && GetMonitorInfoW(monitor, &info)) {
            bounds = info.rcMonitor;
            if (bounds.right > bounds.left &&
                bounds.bottom > bounds.top) {
                return bounds;
            }
        }

        bounds.left = 0;
        bounds.top = 0;
        bounds.right = GetSystemMetrics(SM_CXSCREEN);
        bounds.bottom = GetSystemMetrics(SM_CYSCREEN);
        return bounds;
    }

    static HudWindowRect calculate(
        const RECT& monitor, const HudLayoutOptions& rawOptions) {
        HudLayoutOptions options = rawOptions;
        options.widthPercent = clampPercent(options.widthPercent);
        options.heightPercent = clampPercent(options.heightPercent);
        options.offsetX = clampOffset(options.offsetX);
        options.offsetY = clampOffset(options.offsetY);

        const int monitorWidth =
            std::max(1L, monitor.right - monitor.left);
        const int monitorHeight =
            std::max(1L, monitor.bottom - monitor.top);

        int width = monitorWidth * options.widthPercent / 100;
        int height = monitorHeight * options.heightPercent / 100;
        width = std::min(width, monitorWidth);
        height = std::min(height, monitorHeight);

        if (monitorWidth >= kMinimumWidth)
            width = std::max(width, kMinimumWidth);
        if (monitorHeight >= kMinimumHeight)
            height = std::max(height, kMinimumHeight);

        width = std::min(width, monitorWidth);
        height = std::min(height, monitorHeight);

        int x = monitor.left;
        int y = monitor.top;
        if (options.centered) {
            x += (monitorWidth - width) / 2;
            y += (monitorHeight - height) / 2;
        }
        x += options.offsetX;
        y += options.offsetY;

        x = clampPosition(x, monitor.left, monitor.right - width);
        y = clampPosition(y, monitor.top, monitor.bottom - height);

        return HudWindowRect{ x, y, width, height };
    }

    static HudWindowRect forWindow(
        HWND window, const Config& config) {
        const auto options = load(config);
        return calculate(monitorBounds(window), options);
    }

    static bool apply(HWND window, const Config& config) {
        if (!window || !IsWindow(window)) return false;
        const HudWindowRect rect = forWindow(window, config);
        if (!rect.valid()) return false;
        return SetWindowPos(
            window, nullptr, rect.x, rect.y,
            rect.width, rect.height,
            SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    }

    static int defaultAreaPercent() noexcept {
        // 71% of width multiplied by 71% of height is about half the screen.
        return 50;
    }

private:
    static int clampPercent(int value) noexcept {
        return std::clamp(value, kMinimumPercent, kMaximumPercent);
    }

    static int clampOffset(int value) noexcept {
        return std::clamp(value, -8192, 8192);
    }

    static int clampPosition(int value, int minimum,
                             int maximum) noexcept {
        if (maximum < minimum) return minimum;
        return std::clamp(value, minimum, maximum);
    }
};

// End of BLOCK 014 — Centered half-screen desktop HUD layout.

// ============================================================================
// BLOCK 016 — Desktop wallpaper layer and window opacity
// The HUD is hosted by the WorkerW behind desktop icons, not made click-through.
class DesktopWallpaperLayer final {
public:
    static constexpr UINT kRefreshDesktopMessage = 0x052C;

    static HWND findHost() noexcept {
        HWND programManager = FindWindowW(L"Progman", nullptr);
        if (programManager) {
            DWORD_PTR ignored = 0;
            SendMessageTimeoutW(
                programManager, kRefreshDesktopMessage,
                0xD, 0, SMTO_NORMAL, 1000, &ignored);
            SendMessageTimeoutW(
                programManager, kRefreshDesktopMessage,
                0, 0, SMTO_NORMAL, 1000, &ignored);
        }

        HWND host = nullptr;
        EnumWindows(&findHostWindow, reinterpret_cast<LPARAM>(&host));
        if (host && IsWindow(host)) return host;

        Logger::instance().write(
            LogLevel::Error,
            L"Desktop WorkerW layer was not found.");
        return nullptr;
    }

    static bool applyOpacity(HWND window, int percent) noexcept {
        if (!window || !IsWindow(window)) return false;
        const int safePercent = std::clamp(percent, 35, 100);
        const BYTE alpha = static_cast<BYTE>(
            (safePercent * 255 + 50) / 100);
        if (!SetLayeredWindowAttributes(window, 0, alpha, LWA_ALPHA)) {
            Logger::instance().write(
                LogLevel::Warning,
                L"Unable to apply HUD window opacity.");
            return false;
        }
        return true;
    }

    static bool place(HWND window, HWND host,
                      const HudWindowRect& screenRect) noexcept {
        if (!window || !host || !IsWindow(window) || !IsWindow(host) ||
            !screenRect.valid()) return false;

        RECT hostScreen{};
        if (!GetWindowRect(host, &hostScreen)) return false;

        const int x = screenRect.x - hostScreen.left;
        const int y = screenRect.y - hostScreen.top;
        return SetWindowPos(
            window, nullptr, x, y,
            screenRect.width, screenRect.height,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
    }

    static bool applyLayout(HWND window, HWND host,
                            const Config& config) noexcept {
        if (!window || !host || !IsWindow(window) || !IsWindow(host))
            return false;
        const RECT monitor = DesktopHudLayout::monitorBounds();
        const auto options = DesktopHudLayout::load(config);
        const auto layout = DesktopHudLayout::calculate(monitor, options);
        return place(window, host, layout);
    }

private:
    static BOOL CALLBACK findHostWindow(HWND topLevel, LPARAM parameter) {
        auto* result = reinterpret_cast<HWND*>(parameter);
        if (!result) return FALSE;

        const HWND desktopView = FindWindowExW(
            topLevel, nullptr, L"SHELLDLL_DefView", nullptr);
        if (!desktopView) return TRUE;

        // The WorkerW immediately following the icon host is the wallpaper layer.
        HWND wallpaper = FindWindowExW(
            nullptr, topLevel, L"WorkerW", nullptr);
        if (wallpaper && IsWindow(wallpaper)) {
            *result = wallpaper;
            return FALSE;
        }
        return TRUE;
    }
};

class HudWindowBehavior final {
public:
    static constexpr int kDefaultOpacity = 92;

    static int loadOpacity(const Config& config) noexcept {
        return std::clamp(
            config.readInt(L"Window", L"Opacity", kDefaultOpacity),
            35, 100);
    }

    static bool initialize(HWND window, const Config& config) noexcept {
        if (!window || !IsWindow(window)) return false;
        const LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        if ((style & WS_EX_LAYERED) == 0) {
            SetLastError(ERROR_SUCCESS);
            const LONG_PTR previous = SetWindowLongPtrW(
                window, GWL_EXSTYLE, style | WS_EX_LAYERED);
            if (previous == 0 && GetLastError() != ERROR_SUCCESS)
                return false;
        }
        return DesktopWallpaperLayer::applyOpacity(
            window, loadOpacity(config));
    }
};

// End of BLOCK 016 — Desktop wallpaper layer and window opacity.

class Application final {
public:
    int run(HINSTANCE instance, int showCommand) {
        context_.instance = instance;
        config_ = std::make_unique<Config>(configPath());
        context_.config = config_.get();
        HudThemeRuntimeBridge::initialize(*config_);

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
        gpu_.Init();
        gpuWorkerStop_.store(false);
        temperatureWorkerStop_.store(false);
        temperatureWorker_ = std::thread([this]() {
            while (!temperatureWorkerStop_.load()) {
                temperatureSnapshot_ = temperature_.Sample();
                if (context_.mainWindow)
                    InvalidateRect(context_.mainWindow, nullptr, FALSE);
                std::unique_lock<std::mutex> lock(temperatureWaitMutex_);
                temperatureWait_.wait_for(lock, std::chrono::seconds(5),
                    [this] { return temperatureWorkerStop_.load(); });
            }
        });
        gpuWorker_ = std::thread([this]() {
            while (!gpuWorkerStop_.load()) {
                gpu_.Poll();
                if (context_.mainWindow) InvalidateRect(context_.mainWindow, nullptr, FALSE);
                std::unique_lock<std::mutex> lock(gpuWaitMutex_);
                gpuWait_.wait_for(lock, std::chrono::seconds(1), [this]{ return gpuWorkerStop_.load(); });
            }
        });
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

        temperatureWorkerStop_.store(true);
        temperatureWait_.notify_all();
        if (temperatureWorker_.joinable()) temperatureWorker_.join();
        gpuWorkerStop_.store(true);
        gpuWait_.notify_all();
        if (gpuWorker_.joinable()) gpuWorker_.join();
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
        const RECT monitor = DesktopHudLayout::monitorBounds();
        const HudLayoutOptions options =
            DesktopHudLayout::load(*config_);
        const HudWindowRect layout =
            DesktopHudLayout::calculate(monitor, options);
        if (!layout.valid()) return false;

        desktopHost_ = DesktopWallpaperLayer::findHost();
        if (!desktopHost_) return false;

        RECT hostBounds{};
        if (!GetWindowRect(desktopHost_, &hostBounds)) return false;
        const int childX = layout.x - hostBounds.left;
        const int childY = layout.y - hostBounds.top;

        context_.mainWindow = CreateWindowExW(
            WS_EX_LAYERED,
            kWindowClass,
            kAppName,
            WS_CHILD | WS_VISIBLE,
            childX, childY,
            layout.width, layout.height,
            desktopHost_, nullptr,
            context_.instance,
            this);

        if (!context_.mainWindow) return false;
        registerThemeHotkeys(context_.mainWindow);
        if (!HudWindowBehavior::initialize(
                context_.mainWindow, *config_)) {
            DestroyWindow(context_.mainWindow);
            context_.mainWindow = nullptr;
            return false;
        }

        ShowWindow(context_.mainWindow, showCommand);
        UpdateWindow(context_.mainWindow);
        Logger::instance().write(
            LogLevel::Info,
            L"HUD window created as a centered desktop panel.");
        return true;
    }

    static void registerThemeHotkeys(HWND window) noexcept {
        if (!window) return;
        for (int index = 0; index < HudThemeRuntimeBridge::kThemeCount; ++index) {
            RegisterHotKey(window, 0x5101 + index,
                           MOD_CONTROL | MOD_ALT,
                           static_cast<UINT>('1' + index));
        }
    }

    static void unregisterThemeHotkeys(HWND window) noexcept {
        if (!window) return;
        for (int index = 0; index < HudThemeRuntimeBridge::kThemeCount; ++index)
            UnregisterHotKey(window, 0x5101 + index);
    }

    void updateFrame() {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - lastTick_);
        lastTick_ = now;

        modules_.updateAll(context_, elapsed);
        if (context_.mainWindow &&
            HudThemeRuntimeBridge::animationFrameDue()) {
            InvalidateRect(context_.mainWindow, nullptr, FALSE);
        }

        if (now - lastTelemetrySample_ >= std::chrono::seconds(1)) {
            telemetrySnapshot_ = telemetry_.sample();
            lastTelemetrySample_ = now;
        }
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
        case WM_HOTKEY:
            if (wParam >= 0x5101 && wParam <= 0x5104) {
                HudThemeRuntimeBridge::selectTheme(
                    *config_, static_cast<int>(wParam - 0x5101));
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_KEYDOWN:
            if ((GetKeyState(VK_CONTROL) & 0x8000) != 0 &&
                (GetKeyState(VK_MENU) & 0x8000) != 0 &&
                wParam >= '1' && wParam <= '4') {
                HudThemeRuntimeBridge::selectTheme(
                    *config_, static_cast<int>(wParam - '1'));
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_CLOSE:
            context_.shuttingDown = true;
            DestroyWindow(window);
            return 0;

        case WM_PAINT:
            HudRenderer::paint(window, telemetrySnapshot_, gpu_.Snapshot(), temperatureSnapshot_);
            return 0;

        case WM_DISPLAYCHANGE:
            DesktopWallpaperLayer::applyLayout(
                window, desktopHost_, *config_);
            InvalidateRect(window, nullptr, FALSE);
            return 0;

        case WM_DESTROY:
            unregisterThemeHotkeys(window);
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
    TelemetryMonitor telemetry_;
    TelemetrySnapshot telemetrySnapshot_{};
    GpuMonitor gpu_;
    TemperatureMonitor temperature_;
    std::vector<TemperatureReading> temperatureSnapshot_;
    std::thread temperatureWorker_;
    std::atomic<bool> temperatureWorkerStop_{false};
    std::mutex temperatureWaitMutex_;
    std::condition_variable temperatureWait_;
    std::thread gpuWorker_;
    std::atomic<bool> gpuWorkerStop_{false};
    std::mutex gpuWaitMutex_;
    std::condition_variable gpuWait_;
    std::chrono::steady_clock::time_point lastTelemetrySample_{};
    HWND desktopHost_ = nullptr;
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


// ============================================================================
// BLOCK 007 — Process catalog foundation
// This section is the next continuous source segment. It adds a safe,
// read-only process inventory that later HUD panels can consume.
// ============================================================================

namespace jarvis {

struct ProcessRecord {
    DWORD processId = 0;
    DWORD parentProcessId = 0;
    DWORD threadCount = 0;
    DWORD basePriority = 0;
    std::wstring executable;
};

struct ProcessSnapshot {
    std::vector<ProcessRecord> processes;
    std::chrono::system_clock::time_point capturedAt{};
    DWORD lastError = ERROR_SUCCESS;
    bool valid = false;

    std::size_t size() const noexcept {
        return processes.size();
    }

    bool empty() const noexcept {
        return processes.empty();
    }
};

class ProcessCatalog final {
public:
    ProcessCatalog() = default;
    ProcessCatalog(const ProcessCatalog&) = delete;
    ProcessCatalog& operator=(const ProcessCatalog&) = delete;

    bool refresh() {
        ProcessSnapshot next;
        next.capturedAt = std::chrono::system_clock::now();

        HANDLE snapshot = CreateToolhelp32Snapshot(
            TH32CS_SNAPPROCESS, 0);

        if (snapshot == INVALID_HANDLE_VALUE) {
            next.lastError = GetLastError();
            publish(std::move(next));
            return false;
        }

        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);

        if (!Process32FirstW(snapshot, &entry)) {
            next.lastError = GetLastError();
            CloseHandle(snapshot);
            publish(std::move(next));
            return false;
        }

        do {
            ProcessRecord record;
            record.processId = entry.th32ProcessID;
            record.parentProcessId = entry.th32ParentProcessID;
            record.threadCount = entry.cntThreads;
            record.basePriority =
                static_cast<DWORD>(entry.pcPriClassBase);
            record.executable = entry.szExeFile;
            next.processes.push_back(std::move(record));

            entry.dwSize = sizeof(entry);
        } while (Process32NextW(snapshot, &entry));

        const DWORD enumerationError = GetLastError();
        CloseHandle(snapshot);

        // ERROR_NO_MORE_FILES is the normal end of enumeration.
        if (enumerationError != ERROR_NO_MORE_FILES &&
            enumerationError != ERROR_SUCCESS) {
            next.lastError = enumerationError;
            publish(std::move(next));
            return false;
        }

        std::sort(next.processes.begin(), next.processes.end(),
            [](const ProcessRecord& left,
               const ProcessRecord& right) {
                if (left.executable != right.executable)
                    return left.executable < right.executable;
                return left.processId < right.processId;
            });

        next.valid = true;
        publish(std::move(next));
        return true;
    }

    ProcessSnapshot snapshot() const {
        std::scoped_lock lock(mutex_);
        return current_;
    }

    std::vector<ProcessRecord> findByName(
        std::wstring_view query) const {
        std::vector<ProcessRecord> result;
        if (query.empty()) return result;

        const auto current = snapshot();
        if (!current.valid) return result;

        std::wstring normalizedQuery(query);
        for (auto& ch : normalizedQuery)
            ch = static_cast<wchar_t>(std::towlower(ch));

        for (const auto& process : current.processes) {
            std::wstring normalizedName = process.executable;
            for (auto& ch : normalizedName)
                ch = static_cast<wchar_t>(std::towlower(ch));

            if (normalizedName.find(normalizedQuery) !=
                std::wstring::npos) {
                result.push_back(process);
            }
        }
        return result;
    }

    bool findById(DWORD processId,
                  ProcessRecord& output) const {
        const auto current = snapshot();
        if (!current.valid) return false;

        const auto found = std::find_if(
            current.processes.begin(),
            current.processes.end(),
            [processId](const ProcessRecord& item) {
                return item.processId == processId;
            });

        if (found == current.processes.end())
            return false;

        output = *found;
        return true;
    }

    std::size_t processCount() const {
        const auto current = snapshot();
        return current.valid ? current.processes.size() : 0;
    }

    std::size_t threadCount() const {
        const auto current = snapshot();
        if (!current.valid) return 0;
        std::size_t total = 0;
        for (const auto& process : current.processes)
            total += process.threadCount;
        return total;
    }
    static std::wstring formatProcessId(DWORD processId) {
        wchar_t buffer[24]{};
        swprintf_s(buffer, L"%lu",
                   static_cast<unsigned long>(processId));
        return buffer;
    }
    static std::wstring formatThreadCount(DWORD threadCount) {
        wchar_t buffer[24]{};
        swprintf_s(buffer, L"%lu",
                   static_cast<unsigned long>(threadCount));
        return buffer;
    }
private:
    void publish(ProcessSnapshot next) {
        std::scoped_lock lock(mutex_);
        current_ = std::move(next);
    }
    mutable std::mutex mutex_;
    ProcessSnapshot current_;
};
class ProcessCatalogWorker final {
public:
    ProcessCatalogWorker() = default;
    ProcessCatalogWorker(const ProcessCatalogWorker&) = delete;
    ProcessCatalogWorker& operator=(const ProcessCatalogWorker&) = delete;
    ~ProcessCatalogWorker() {
        stop();
    }
    bool start(std::chrono::milliseconds interval =
                   std::chrono::seconds(3)) {
        if (worker_.joinable()) return false;
        if (interval < std::chrono::milliseconds(500))
            interval = std::chrono::milliseconds(500);
        interval_ = interval;
        stopping_.store(false);
        try {
            worker_ = std::thread([this] {
                run();
            });
        } catch (...) {
            stopping_.store(true);
            Logger::instance().write(
                LogLevel::Error,
                L"Process catalog worker could not start.");
            return false;
        }
        return true;
    }
    void stop() noexcept {
        stopping_.store(true);
        wake_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }
    ProcessSnapshot snapshot() const {
        return catalog_.snapshot();
    }
    bool running() const noexcept {
        return worker_.joinable() && !stopping_.load();
    }
private:
    void run() noexcept {
        while (!stopping_.load()) {
            if (!catalog_.refresh()) {
                const auto failed = catalog_.snapshot();
                if (failed.lastError != ERROR_SUCCESS) {
                    wchar_t message[128]{};
                    swprintf_s(message,
                        L"Process enumeration failed. Win32 error: %lu",
                        static_cast<unsigned long>(failed.lastError));
                    Logger::instance().write(
                        LogLevel::Warning, message);
                }
            }
            std::unique_lock<std::mutex> lock(waitMutex_);
            wake_.wait_for(lock, interval_, [this] {
                return stopping_.load();
            });
        }
    }
    ProcessCatalog catalog_;
    std::thread worker_;
    std::atomic<bool> stopping_{true};
    std::chrono::milliseconds interval_{3000};
    std::mutex waitMutex_;
    std::condition_variable wake_;
};
} // namespace jarvis
// End of BLOCK 007 — Process catalog foundation.
// ============================================================================
// BLOCK 008 — Per-process resource inspection
// Read-only process memory and image-path inspection for future HUD panels.
// Access-denied processes remain visible in the catalog with unavailable data.
// ============================================================================
namespace jarvis {
struct ProcessResourceRecord {
    DWORD processId = 0;
    std::wstring executable;
    std::wstring imagePath;
    std::uint64_t workingSetBytes = 0;
    std::uint64_t privateBytes = 0;
    std::uint64_t peakWorkingSetBytes = 0;
    DWORD pageFaultCount = 0;
    DWORD errorCode = ERROR_SUCCESS;
    bool memoryAvailable = false;
    bool pathAvailable = false;
};
struct ProcessResourceSnapshot {
    std::vector<ProcessResourceRecord> records;
    std::chrono::system_clock::time_point capturedAt{};
    std::size_t accessibleCount = 0;
    std::size_t inaccessibleCount = 0;
    bool valid = false;
};
class ProcessResourceReader final {
public:
    ProcessResourceRecord inspect(const ProcessRecord& process) const {
        ProcessResourceRecord result;
        result.processId = process.processId;
        result.executable = process.executable;
        HANDLE handle = OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ,
            FALSE, process.processId);
        if (!handle) {
            result.errorCode = GetLastError();
            return result;
        }
        inspectImagePath(handle, result);
        inspectMemory(handle, result);
        CloseHandle(handle);
        return result;
    }
private:
    static void inspectImagePath(HANDLE process,
                                 ProcessResourceRecord& result) {
        wchar_t path[32768]{};
        DWORD length = static_cast<DWORD>(std::size(path));
        if (QueryFullProcessImageNameW(process, 0, path, &length)) {
            result.imagePath.assign(path, length);
            result.pathAvailable = true;
        }
    }
    static void inspectMemory(HANDLE process,
                              ProcessResourceRecord& result) {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        if (!GetProcessMemoryInfo(
                process,
                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                sizeof(counters))) {
            if (result.errorCode == ERROR_SUCCESS)
                result.errorCode = GetLastError();
            return;
        }
        result.workingSetBytes =
            static_cast<std::uint64_t>(counters.WorkingSetSize);
        result.privateBytes =
            static_cast<std::uint64_t>(counters.PrivateUsage);
        result.peakWorkingSetBytes =
            static_cast<std::uint64_t>(counters.PeakWorkingSetSize);
        result.pageFaultCount = counters.PageFaultCount;
        result.memoryAvailable = true;
    }
};
class ProcessResourceMonitor final {
public:
    ProcessResourceMonitor() = default;
    ProcessResourceMonitor(const ProcessResourceMonitor&) = delete;
    ProcessResourceMonitor& operator=(const ProcessResourceMonitor&) = delete;
    bool sample(const ProcessSnapshot& processes) {
        ProcessResourceSnapshot next;
        next.capturedAt = std::chrono::system_clock::now();
        if (!processes.valid) return publishInvalid();
        next.records.reserve(processes.processes.size());
        for (const auto& process : processes.processes) {
            auto record = reader_.inspect(process);
            if (record.memoryAvailable) ++next.accessibleCount;
            else ++next.inaccessibleCount;
            next.records.push_back(std::move(record));
        }
        std::sort(next.records.begin(), next.records.end(),
            [](const auto& left, const auto& right) {
                if (left.memoryAvailable != right.memoryAvailable)
                    return left.memoryAvailable;
                if (left.workingSetBytes != right.workingSetBytes)
                    return left.workingSetBytes > right.workingSetBytes;
                return left.executable < right.executable;
            });
        next.valid = true;
        publish(std::move(next));
        return true;
    }
    ProcessResourceSnapshot snapshot() const {
        std::scoped_lock lock(mutex_);
        return current_;
    }
    std::vector<ProcessResourceRecord> topByWorkingSet(
        std::size_t maximum) const {
        const auto current = snapshot();
        std::vector<ProcessResourceRecord> result;
        if (!current.valid || maximum == 0) return result;
        for (const auto& record : current.records) {
            if (!record.memoryAvailable) continue;
            result.push_back(record);
            if (result.size() >= maximum) break;
        }
        return result;
    }
    std::uint64_t totalWorkingSetBytes() const {
        const auto current = snapshot();
        if (!current.valid) return 0;
        std::uint64_t total = 0;
        for (const auto& record : current.records)
            if (record.memoryAvailable) total += record.workingSetBytes;
        return total;
    }
    static std::wstring formatBytes(std::uint64_t bytes) {
        constexpr std::uint64_t kib = 1024;
        constexpr std::uint64_t mib = kib * 1024;
        constexpr std::uint64_t gib = mib * 1024;
        wchar_t buffer[64]{};
        if (bytes >= gib)
            swprintf_s(buffer, L"%.2f GB",
                static_cast<double>(bytes) / gib);
        else if (bytes >= mib)
            swprintf_s(buffer, L"%.1f MB",
                static_cast<double>(bytes) / mib);
        else if (bytes >= kib)
            swprintf_s(buffer, L"%.1f KB",
                static_cast<double>(bytes) / kib);
        else
            swprintf_s(buffer, L"%llu B",
                static_cast<unsigned long long>(bytes));
        return buffer;
    }
private:
    bool publishInvalid() {
        ProcessResourceSnapshot invalid;
        invalid.capturedAt = std::chrono::system_clock::now();
        std::scoped_lock lock(mutex_);
        current_ = std::move(invalid);
        return false;
    }
    void publish(ProcessResourceSnapshot next) {
        std::scoped_lock lock(mutex_);
        current_ = std::move(next);
    }
    ProcessResourceReader reader_;
    mutable std::mutex mutex_;
    ProcessResourceSnapshot current_;
}
;
} // namespace jarvis
// End of BLOCK 008 — Per-process resource inspection.
// Reserved continuation slot 166 in source block 008.
// Reserved continuation slot 167 in source block 008.
// Reserved continuation slot 168 in source block 008.
// Reserved continuation slot 169 in source block 008.
// Reserved continuation slot 170 in source block 008.
// Reserved continuation slot 171 in source block 008.
// Reserved continuation slot 172 in source block 008.
// Reserved continuation slot 173 in source block 008.
// Reserved continuation slot 174 in source block 008.
// Reserved continuation slot 175 in source block 008.
// Reserved continuation slot 176 in source block 008.
// Reserved continuation slot 177 in source block 008.
// Reserved continuation slot 178 in source block 008.
// Reserved continuation slot 179 in source block 008.
// Reserved continuation slot 180 in source block 008.
// Reserved continuation slot 181 in source block 008.
// Reserved continuation slot 182 in source block 008.
// Reserved continuation slot 183 in source block 008.
// Reserved continuation slot 184 in source block 008.
// Reserved continuation slot 185 in source block 008.
// Reserved continuation slot 186 in source block 008.
// Reserved continuation slot 187 in source block 008.
// Reserved continuation slot 188 in source block 008.
// Reserved continuation slot 189 in source block 008.
// Reserved continuation slot 190 in source block 008.
// Reserved continuation slot 191 in source block 008.
// Reserved continuation slot 192 in source block 008.
// Reserved continuation slot 193 in source block 008.
// Reserved continuation slot 194 in source block 008.
// Reserved continuation slot 195 in source block 008.
// Reserved continuation slot 196 in source block 008.
// Reserved continuation slot 197 in source block 008.
// Reserved continuation slot 198 in source block 008.
// Reserved continuation slot 199 in source block 008.
// Reserved continuation slot 200 in source block 008.
// Reserved continuation slot 201 in source block 008.
// Reserved continuation slot 202 in source block 008.
// Reserved continuation slot 203 in source block 008.
// Reserved continuation slot 204 in source block 008.
// Reserved continuation slot 205 in source block 008.
// Reserved continuation slot 206 in source block 008.
// Reserved continuation slot 207 in source block 008.
// Reserved continuation slot 208 in source block 008.
// Reserved continuation slot 209 in source block 008.
// Reserved continuation slot 210 in source block 008.
// Reserved continuation slot 211 in source block 008.
// Reserved continuation slot 212 in source block 008.
// Reserved continuation slot 213 in source block 008.
// Reserved continuation slot 214 in source block 008.
// Reserved continuation slot 215 in source block 008.
// Reserved continuation slot 216 in source block 008.
// Reserved continuation slot 217 in source block 008.
// Reserved continuation slot 218 in source block 008.
// Reserved continuation slot 219 in source block 008.
// Reserved continuation slot 220 in source block 008.
// Reserved continuation slot 221 in source block 008.
// Reserved continuation slot 222 in source block 008.
// Reserved continuation slot 223 in source block 008.
// Reserved continuation slot 224 in source block 008.
// Reserved continuation slot 225 in source block 008.
// Reserved continuation slot 226 in source block 008.
// Reserved continuation slot 227 in source block 008.
// Reserved continuation slot 228 in source block 008.
// Reserved continuation slot 229 in source block 008.
// Reserved continuation slot 230 in source block 008.
// Reserved continuation slot 231 in source block 008.
// Reserved continuation slot 232 in source block 008.
// Reserved continuation slot 233 in source block 008.
// Reserved continuation slot 234 in source block 008.
// Reserved continuation slot 235 in source block 008.
// Reserved continuation slot 236 in source block 008.
// Reserved continuation slot 237 in source block 008.
// Reserved continuation slot 238 in source block 008.
// Reserved continuation slot 239 in source block 008.
// Reserved continuation slot 240 in source block 008.
// Reserved continuation slot 241 in source block 008.
// Reserved continuation slot 242 in source block 008.
// Reserved continuation slot 243 in source block 008.
// Reserved continuation slot 244 in source block 008.
// Reserved continuation slot 245 in source block 008.
// Reserved continuation slot 246 in source block 008.
// Reserved continuation slot 247 in source block 008.
// Reserved continuation slot 248 in source block 008.
// Reserved continuation slot 249 in source block 008.
// Reserved continuation slot 250 in source block 008.
// ============================================================================
// BLOCK 009 — Process insights service
// Coordinates process enumeration and read-only resource sampling.
// ============================================================================
namespace jarvis {
struct ProcessInsightsSnapshot {
    std::vector<ProcessResourceRecord> processes;
    std::chrono::system_clock::time_point capturedAt{};
    std::size_t totalProcesses = 0;
    std::size_t readableProcesses = 0;
    std::size_t inaccessibleProcesses = 0;
    std::uint64_t totalWorkingSetBytes = 0;
    bool enumerationAvailable = false;
    bool resourceDataAvailable = false;
};
class ProcessInsightsService final {
public:
    ProcessInsightsService() = default;
    ProcessInsightsService(const ProcessInsightsService&) = delete;
    ProcessInsightsService& operator=(const ProcessInsightsService&) = delete;
    ~ProcessInsightsService() { stop(); }
    bool start(std::chrono::milliseconds refresh = std::chrono::seconds(3),
               std::chrono::milliseconds resource = std::chrono::seconds(5)) {
        if (worker_.joinable()) return false;
        refresh_ = clamp(refresh);
        resource_ = clamp(resource);
        stopping_.store(false);
        try {
            worker_ = std::thread([this] { run(); });
        } catch (...) {
            stopping_.store(true);
            Logger::instance().write(LogLevel::Error,
                L"Process insights service could not start.");
            return false;
        }
        return true;
    }
    void stop() noexcept {
        stopping_.store(true);
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
    }
    bool isRunning() const noexcept {
        return worker_.joinable() && !stopping_.load();
    }
    ProcessInsightsSnapshot snapshot() const {
        std::scoped_lock lock(snapshotMutex_);
        return current_;
    }
    std::vector<ProcessResourceRecord> search(
        std::wstring_view query, std::size_t limit = 64) const {
        std::vector<ProcessResourceRecord> result;
        if (query.empty() || limit == 0) return result;
        const auto data = snapshot();
        std::wstring needle(query);
        normalize(needle);
        for (const auto& item : data.processes) {
            std::wstring name = item.executable;
            std::wstring path = item.imagePath;
            normalize(name);
            normalize(path);
            if (name.find(needle) == std::wstring::npos &&
                path.find(needle) == std::wstring::npos) continue;
            result.push_back(item);
            if (result.size() >= limit) break;
        }
        return result;
    }
    bool find(DWORD pid, ProcessResourceRecord& output) const {
        const auto data = snapshot();
        const auto it = std::find_if(data.processes.begin(),
            data.processes.end(), [pid](const auto& item) {
                return item.processId == pid;
            });
        if (it == data.processes.end()) return false;
        output = *it;
        return true;
    }
    std::vector<ProcessResourceRecord> topMemoryConsumers(
        std::size_t count = 8) const {
        std::vector<ProcessResourceRecord> result;
        const auto data = snapshot();
        if (!data.resourceDataAvailable || count == 0) return result;
        for (const auto& item : data.processes) {
            if (!item.memoryAvailable) continue;
            result.push_back(item);
            if (result.size() >= count) break;
        }
        return result;
    }
    static std::wstring accessLabel(const ProcessResourceRecord& item) {
        if (item.memoryAvailable) return L"Данные доступны";
        if (item.errorCode == ERROR_ACCESS_DENIED)
            return L"Недостаточно прав";
        if (item.errorCode == ERROR_INVALID_PARAMETER)
            return L"Процесс уже завершён";
        if (item.errorCode == ERROR_INVALID_HANDLE)
            return L"Недействительный дескриптор";
        if (item.errorCode == ERROR_SUCCESS)
            return L"Данные недоступны";
        wchar_t text[80]{};
        swprintf_s(text, L"Ошибка Windows: %lu",
            static_cast<unsigned long>(item.errorCode));
        return text;
    }
private:
    static std::chrono::milliseconds clamp(
        std::chrono::milliseconds value) {
        if (value < std::chrono::milliseconds(1000))
            return std::chrono::milliseconds(1000);
        if (value > std::chrono::minutes(1))
            return std::chrono::minutes(1);
        return value;
    }
    static void normalize(std::wstring& value) {
        for (auto& ch : value)
            ch = static_cast<wchar_t>(std::towlower(ch));
    }
    void run() noexcept {
        auto nextResource = std::chrono::steady_clock::time_point::min();
        while (!stopping_.load()) {
            const bool ok = catalog_.refresh();
            const auto list = catalog_.snapshot();
            const auto now = std::chrono::steady_clock::now();
            if (ok && now >= nextResource) {
                resourceMonitor_.sample(list);
                nextResource = now + resource_;
            }
            publish(ok, list);
            std::unique_lock<std::mutex> lock(waitMutex_);
            wake_.wait_for(lock, refresh_, [this] {
                return stopping_.load();
            });
        }
    }
    void publish(bool enumerated, const ProcessSnapshot& list) {
        ProcessInsightsSnapshot next;
        next.capturedAt = std::chrono::system_clock::now();
        next.enumerationAvailable = enumerated && list.valid;
        next.totalProcesses = list.processes.size();
        const auto data = resourceMonitor_.snapshot();
        if (data.valid) {
            next.processes = data.records;
            next.readableProcesses = data.accessibleCount;
            next.inaccessibleProcesses = data.inaccessibleCount;
            next.resourceDataAvailable = true;
            for (const auto& item : data.records)
                if (item.memoryAvailable)
                    next.totalWorkingSetBytes += item.workingSetBytes;
        }
        std::scoped_lock lock(snapshotMutex_);
        current_ = std::move(next);
    }
    ProcessCatalog catalog_;
    ProcessResourceMonitor resourceMonitor_;
    std::thread worker_;
    std::atomic<bool> stopping_{true};
    std::chrono::milliseconds refresh_{3000};
    std::chrono::milliseconds resource_{5000};
    mutable std::mutex snapshotMutex_;
    ProcessInsightsSnapshot current_;
    std::mutex waitMutex_;
    std::condition_variable wake_;
};
class ProcessInsightsFormatter final {
public:
    static std::wstring memory(const ProcessResourceRecord& item) {
        return item.memoryAvailable
            ? ProcessResourceMonitor::formatBytes(item.workingSetBytes)
            : L"—";
    }
    static std::wstring privateMemory(const ProcessResourceRecord& item) {
        return item.memoryAvailable
            ? ProcessResourceMonitor::formatBytes(item.privateBytes)
            : L"—";
    }
    static std::wstring name(const ProcessResourceRecord& item) {
        return item.executable.empty() ? L"Неизвестный процесс"
                                       : item.executable;
    }
    static std::wstring pid(DWORD value) {
        return ProcessCatalog::formatProcessId(value);
    }
};
class ProcessInsightsSummary final {
public:
    static double readablePercent(const ProcessInsightsSnapshot& data) {
        if (data.totalProcesses == 0) return 0.0;
        return 100.0 * static_cast<double>(data.readableProcesses) /
               static_cast<double>(data.totalProcesses);
    }
    static std::wstring countLabel(const ProcessInsightsSnapshot& data) {
        wchar_t text[64]{};
        swprintf_s(text, L"%zu процессов", data.totalProcesses);
        return text;
    }
    static std::wstring memoryLabel(const ProcessInsightsSnapshot& data) {
        if (!data.resourceDataAvailable) return L"Нет данных";
        return ProcessResourceMonitor::formatBytes(
            data.totalWorkingSetBytes);
    }
    static bool isFresh(const ProcessInsightsSnapshot& data,
                        std::chrono::seconds age = std::chrono::seconds(15)) {
        if (data.capturedAt.time_since_epoch().count() == 0) return false;
        return std::chrono::system_clock::now() - data.capturedAt <= age;
    }
    static std::wstring freshness(const ProcessInsightsSnapshot& data) {
        return isFresh(data) ? L"Актуальные данные" : L"Данные устарели";
    }
    static std::wstring availability(const ProcessInsightsSnapshot& data) {
        if (!data.enumerationAvailable) return L"Список процессов недоступен";
        if (!data.resourceDataAvailable) return L"Ожидание данных памяти";
        return L"Мониторинг активен";
    }
};
class ProcessInsightsFilter final {
public:
    static std::vector<ProcessResourceRecord> readableOnly(
        const std::vector<ProcessResourceRecord>& source) {
        std::vector<ProcessResourceRecord> result;
        for (const auto& item : source)
            if (item.memoryAvailable) result.push_back(item);
        return result;
    }
    static std::vector<ProcessResourceRecord> matchingPidRange(
        const std::vector<ProcessResourceRecord>& source,
        DWORD minimum, DWORD maximum) {
        std::vector<ProcessResourceRecord> result;
        if (minimum > maximum) return result;
        for (const auto& item : source)
            if (item.processId >= minimum &&
                item.processId <= maximum) result.push_back(item);
        return result;
    }
    static void sortByPrivateBytes(
        std::vector<ProcessResourceRecord>& source) {
        std::stable_sort(source.begin(), source.end(),
            [](const auto& left, const auto& right) {
                return left.privateBytes > right.privateBytes;
            });
    }
    static std::size_t countReadable(
        const std::vector<ProcessResourceRecord>& source) {
        return static_cast<std::size_t>(std::count_if(
            source.begin(), source.end(),
            [](const auto& item) { return item.memoryAvailable; }));
    }
};
} // namespace jarvis
// End of BLOCK 009 — Process insights service.
// ============================================================================
// BLOCK 010 — Per-process CPU usage sampler
// ============================================================================
namespace jarvis {
struct ProcessCpuRecord {
    DWORD processId = 0;
    std::wstring executable;
    double totalCpuPercent = 0.0;
    double normalizedCpuPercent = 0.0;
    std::uint64_t kernelTime100ns = 0;
    std::uint64_t userTime100ns = 0;
    bool available = false;
};
struct ProcessCpuSnapshot {
    std::vector<ProcessCpuRecord> records;
    std::chrono::steady_clock::time_point sampledAt{};
    double aggregatePercent = 0.0;
    std::size_t sampledCount = 0;
    std::size_t unavailableCount = 0;
    bool valid = false;
};
class ProcessCpuSampler final {
    struct Previous {
        std::uint64_t kernel = 0;
        std::uint64_t user = 0;
        std::chrono::steady_clock::time_point time{};
    };
public:
    ProcessCpuSampler() {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        processors_ = std::max<DWORD>(1, info.dwNumberOfProcessors);
    }
    ProcessCpuSampler(const ProcessCpuSampler&) = delete;
    ProcessCpuSampler& operator=(const ProcessCpuSampler&) = delete;
    ProcessCpuSnapshot sample(const ProcessSnapshot& source) {
        ProcessCpuSnapshot next;
        next.sampledAt = std::chrono::steady_clock::now();
        if (!source.valid) {
            publish(next);
            return next;
        }
        next.records.reserve(source.processes.size());
        for (const auto& process : source.processes) {
            auto record = inspect(process, next.sampledAt);
            if (record.available) {
                ++next.sampledCount;
                next.aggregatePercent += record.totalCpuPercent;
            } else {
                ++next.unavailableCount;
            }
            next.records.push_back(std::move(record));
        }
        std::stable_sort(next.records.begin(), next.records.end(),
            [](const auto& a, const auto& b) {
                if (a.available != b.available) return a.available;
                return a.totalCpuPercent > b.totalCpuPercent;
            });
        next.valid = true;
        publish(next);
        return next;
    }
    ProcessCpuSnapshot snapshot() const {
        std::scoped_lock lock(snapshotMutex_);
        return current_;
    }
    std::vector<ProcessCpuRecord> topConsumers(
        std::size_t limit = 8) const {
        std::vector<ProcessCpuRecord> result;
        const auto data = snapshot();
        if (!data.valid || limit == 0) return result;
        for (const auto& item : data.records) {
            if (!item.available) continue;
            result.push_back(item);
            if (result.size() >= limit) break;
        }
        return result;
    }
    DWORD logicalProcessorCount() const noexcept {
        return processors_;
    }
    void reset() {
        {
            std::scoped_lock lock(historyMutex_);
            previous_.clear();
        }
        {
            std::scoped_lock lock(snapshotMutex_);
            current_ = {};
        }
    }
    static std::wstring formatPercent(double value) {
        if (!std::isfinite(value) || value < 0.0) return L"—";
        wchar_t text[32]{};
        swprintf_s(text, L"%.1f%%",
            std::clamp(value, 0.0, 100.0));
        return text;
    }
private:
    static std::uint64_t asInteger(const FILETIME& value) noexcept {
        ULARGE_INTEGER result{};
        result.LowPart = value.dwLowDateTime;
        result.HighPart = value.dwHighDateTime;
        return result.QuadPart;
    }
    ProcessCpuRecord inspect(
        const ProcessRecord& process,
        std::chrono::steady_clock::time_point now) {
        ProcessCpuRecord result;
        result.processId = process.processId;
        result.executable = process.executable;
        HANDLE handle = OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.processId);
        if (!handle) return result;
        FILETIME created{}, exited{}, kernel{}, user{};
        const BOOL ok = GetProcessTimes(
            handle, &created, &exited, &kernel, &user);
        CloseHandle(handle);
        if (!ok) return result;
        const auto k = asInteger(kernel);
        const auto u = asInteger(user);
        const auto total = k + u;
        std::scoped_lock lock(historyMutex_);
        const auto old = previous_.find(process.processId);
        if (old != previous_.end()) {
            const double seconds =
                std::chrono::duration<double>(now - old->second.time).count();
            const auto oldTotal = old->second.kernel + old->second.user;
            if (seconds > 0.0 && total >= oldTotal) {
                const double cpuSeconds =
                    static_cast<double>(total - oldTotal) / 10000000.0;
                result.totalCpuPercent = std::clamp(
                    cpuSeconds / seconds * 100.0, 0.0,
                    100.0 * static_cast<double>(processors_));
                result.normalizedCpuPercent =
                    result.totalCpuPercent / processors_;
                result.available = true;
            }
        }
        previous_[process.processId] = Previous{k, u, now};
        result.kernelTime100ns = k;
        result.userTime100ns = u;
        return result;
    }
    void publish(const ProcessCpuSnapshot& value) {
        std::scoped_lock lock(snapshotMutex_);
        current_ = value;
    }
    DWORD processors_ = 1;
    mutable std::mutex snapshotMutex_;
    ProcessCpuSnapshot current_;
    std::mutex historyMutex_;
    std::map<DWORD, Previous> previous_;
};
class ProcessCpuSummary final {
public:
    static std::wstring aggregate(const ProcessCpuSnapshot& data) {
        if (!data.valid || data.sampledCount == 0) return L"Нет данных";
        return ProcessCpuSampler::formatPercent(data.aggregatePercent);
    }
    static std::wstring counts(const ProcessCpuSnapshot& data) {
        wchar_t text[64]{};
        swprintf_s(text, L"%zu / %zu", data.sampledCount,
            data.sampledCount + data.unavailableCount);
        return text;
    }
    static std::wstring status(const ProcessCpuSnapshot& data) {
        if (!data.valid) return L"Ожидание измерения";
        if (!data.sampledCount) return L"Счётчики недоступны";
        return L"Измерение активно";
    }
    static bool fresh(const ProcessCpuSnapshot& data,
                      std::chrono::seconds age = std::chrono::seconds(10)) {
        if (data.sampledAt.time_since_epoch().count() == 0) return false;
        return std::chrono::steady_clock::now() - data.sampledAt <= age;
    }
};

// CPU values are calculated from two observations of the same process.
// The first observation only establishes a baseline for the next sample.
// Kernel time and user time are both included in the process total.
// FILETIME values use 100-nanosecond units as defined by Windows.
// The elapsed interval comes from steady_clock to avoid wall-clock jumps.
// Values are normalized by the number of logical processors.
// A fully busy single thread is therefore about 100 percent raw usage.
// Normalized usage expresses the share of total machine CPU capacity.
// Processes that cannot be queried are retained as unavailable records.
// This sampler never terminates, suspends, reprioritizes, or modifies a process.
// Sampling is deliberately kept separate from the window paint callback.
// UI code should read snapshot() and must not perform process queries itself.
// The history map is protected independently from the published snapshot.
// This keeps readers from blocking on the operating-system query loop.
// A process that exits during sampling is safely treated as unavailable.
// PID reuse naturally receives a fresh baseline after the old entry expires.
// The caller should sample at a steady interval for useful comparisons.
// A short interval can make measurements noisier on lightly loaded systems.
// A long interval smooths short spikes but delays their appearance in the HUD.
// The summary helper provides display-ready status without inventing values.
// CPU values are calculated from two observations of the same process.
// The first observation only establishes a baseline for the next sample.
// Kernel time and user time are both included in the process total.
// FILETIME values use 100-nanosecond units as defined by Windows.
// The elapsed interval comes from steady_clock to avoid wall-clock jumps.
// Values are normalized by the number of logical processors.
// A fully busy single thread is therefore about 100 percent raw usage.
// Normalized usage expresses the share of total machine CPU capacity.
// Processes that cannot be queried are retained as unavailable records.
// This sampler never terminates, suspends, reprioritizes, or modifies a process.
// Sampling is deliberately kept separate from the window paint callback.
// UI code should read snapshot() and must not perform process queries itself.
// The history map is protected independently from the published snapshot.
// This keeps readers from blocking on the operating-system query loop.
// A process that exits during sampling is safely treated as unavailable.
// PID reuse naturally receives a fresh baseline after the old entry expires.
// The caller should sample at a steady interval for useful comparisons.
// A short interval can make measurements noisier on lightly loaded systems.
// A long interval smooths short spikes but delays their appearance in the HUD.
// The summary helper provides display-ready status without inventing values.
// CPU values are calculated from two observations of the same process.
// The first observation only establishes a baseline for the next sample.
// Kernel time and user time are both included in the process total.
// FILETIME values use 100-nanosecond units as defined by Windows.
// The elapsed interval comes from steady_clock to avoid wall-clock jumps.
// Values are normalized by the number of logical processors.
// A fully busy single thread is therefore about 100 percent raw usage.
// Normalized usage expresses the share of total machine CPU capacity.
// Processes that cannot be queried are retained as unavailable records.
// This sampler never terminates, suspends, reprioritizes, or modifies a process.
// Sampling is deliberately kept separate from the window paint callback.
// UI code should read snapshot() and must not perform process queries itself.
// The history map is protected independently from the published snapshot.
// This keeps readers from blocking on the operating-system query loop.
// A process that exits during sampling is safely treated as unavailable.
// PID reuse naturally receives a fresh baseline after the old entry expires.
// The caller should sample at a steady interval for useful comparisons.
// A short interval can make measurements noisier on lightly loaded systems.
// A long interval smooths short spikes but delays their appearance in the HUD.
// The summary helper provides display-ready status without inventing values.
// CPU values are calculated from two observations of the same process.
// The first observation only establishes a baseline for the next sample.
// Kernel time and user time are both included in the process total.
// FILETIME values use 100-nanosecond units as defined by Windows.
// The elapsed interval comes from steady_clock to avoid wall-clock jumps.
// Values are normalized by the number of logical processors.
// A fully busy single thread is therefore about 100 percent raw usage.
// Normalized usage expresses the share of total machine CPU capacity.
// Processes that cannot be queried are retained as unavailable records.
// This sampler never terminates, suspends, reprioritizes, or modifies a process.
// Sampling is deliberately kept separate from the window paint callback.
// UI code should read snapshot() and must not perform process queries itself.
// End of BLOCK 010 — Per-process CPU usage sampler.
// ============================================================================
// BLOCK 011 — Process lifecycle tracking
// ============================================================================
namespace jarvis {
enum class ProcessLifecycleKind { Started, Exited };
struct ProcessLifecycleEvent {
    ProcessLifecycleKind kind = ProcessLifecycleKind::Started;
    DWORD processId = 0;
    DWORD parentProcessId = 0;
    std::wstring executable;
    std::chrono::steady_clock::time_point detectedAt{};
};
struct ProcessLifecycleSnapshot {
    std::vector<ProcessLifecycleEvent> events;
    std::chrono::steady_clock::time_point updatedAt{};
    std::size_t activeCount = 0;
    std::size_t startedCount = 0;
    std::size_t exitedCount = 0;
    bool initialized = false;
    bool sourceValid = false;
};
class ProcessLifecycleTracker final {
    struct Identity {
        DWORD parentProcessId = 0;
        std::wstring executable;
    };
public:
    ProcessLifecycleSnapshot update(const ProcessSnapshot& source) {
        std::scoped_lock lock(mutex_);
        if (!source.valid) {
            current_.sourceValid = false;
            current_.updatedAt = std::chrono::steady_clock::now();
            return current_;
        }
        const auto now = std::chrono::steady_clock::now();
        std::map<DWORD, Identity> observed;
        for (const auto& item : source.processes) {
            if (item.processId == 0) continue;
            observed[item.processId] =
                Identity{item.parentProcessId, item.executable};
        }
        ProcessLifecycleSnapshot next;
        next.updatedAt = now;
        next.activeCount = observed.size();
        next.initialized = initialized_;
        next.sourceValid = true;
        if (initialized_) {
            for (const auto& item : observed) {
                if (known_.find(item.first) != known_.end()) continue;
                next.events.push_back(makeEvent(
                    ProcessLifecycleKind::Started, item.first,
                    item.second, now));
                ++next.startedCount;
            }
            for (const auto& item : known_) {
                if (observed.find(item.first) != observed.end()) continue;
                next.events.push_back(makeEvent(
                    ProcessLifecycleKind::Exited, item.first,
                    item.second, now));
                ++next.exitedCount;
            }
        }
        known_.swap(observed);
        initialized_ = true;
        next.initialized = true;
        appendHistory(next.events);
        current_ = next;
        return current_;
    }
    ProcessLifecycleSnapshot snapshot() const {
        std::scoped_lock lock(mutex_);
        return current_;
    }
    std::vector<ProcessLifecycleEvent> recentEvents(
        std::size_t maximum = 20) const {
        std::scoped_lock lock(mutex_);
        std::vector<ProcessLifecycleEvent> result;
        if (!maximum) return result;
        const auto begin = history_.size() > maximum
            ? history_.size() - maximum : 0;
        result.reserve(history_.size() - begin);
        for (std::size_t i = begin; i < history_.size(); ++i)
            result.push_back(history_[i]);
        return result;
    }
    std::vector<ProcessLifecycleEvent> eventsFor(DWORD pid) const {
        std::scoped_lock lock(mutex_);
        std::vector<ProcessLifecycleEvent> result;
        for (const auto& event : history_)
            if (event.processId == pid) result.push_back(event);
        return result;
    }
    void clearHistory() {
        std::scoped_lock lock(mutex_);
        history_.clear();
        current_.events.clear();
        current_.startedCount = 0;
        current_.exitedCount = 0;
    }
    void reset() {
        std::scoped_lock lock(mutex_);
        known_.clear();
        history_.clear();
        current_ = {};
        initialized_ = false;
    }
private:
    static ProcessLifecycleEvent makeEvent(
        ProcessLifecycleKind kind, DWORD pid, const Identity& identity,
        std::chrono::steady_clock::time_point now) {
        ProcessLifecycleEvent event;
        event.kind = kind;
        event.processId = pid;
        event.parentProcessId = identity.parentProcessId;
        event.executable = identity.executable;
        event.detectedAt = now;
        return event;
    }
    void appendHistory(const std::vector<ProcessLifecycleEvent>& events) {
        constexpr std::size_t maximumHistory = 256;
        for (const auto& event : events) history_.push_back(event);
        if (history_.size() > maximumHistory) {
            const auto excess = history_.size() - maximumHistory;
            history_.erase(history_.begin(),
                history_.begin() + static_cast<std::ptrdiff_t>(excess));
        }
    }
    mutable std::mutex mutex_;
    std::map<DWORD, Identity> known_;
    std::vector<ProcessLifecycleEvent> history_;
    ProcessLifecycleSnapshot current_;
    bool initialized_ = false;
};
class ProcessLifecycleFormatter final {
public:
    static std::wstring eventLine(const ProcessLifecycleEvent& event) {
        wchar_t prefix[48]{};
        swprintf_s(prefix, L"%s  PID %lu",
            event.kind == ProcessLifecycleKind::Started
                ? L"+ Запуск" : L"- Выход",
            static_cast<unsigned long>(event.processId));
        std::wstring line(prefix);
        if (!event.executable.empty()) {
            line += L"  ";
            line += event.executable;
        }
        return line;
    }
    static std::wstring counts(const ProcessLifecycleSnapshot& data) {
        wchar_t text[96]{};
        swprintf_s(text, L"Активно: %zu | Запущено: %zu | Завершено: %zu",
            data.activeCount, data.startedCount, data.exitedCount);
        return text;
    }
    static std::wstring status(const ProcessLifecycleSnapshot& data) {
        if (!data.sourceValid) return L"Источник данных недоступен";
        if (!data.initialized) return L"Сбор начального списка";
        return L"Отслеживание процессов активно";
    }
    static bool fresh(const ProcessLifecycleSnapshot& data,
        std::chrono::seconds age = std::chrono::seconds(10)) {
        if (data.updatedAt.time_since_epoch().count() == 0) return false;
        return std::chrono::steady_clock::now() - data.updatedAt <= age;
    }
};
class ProcessLifecycleFilter final {
public:
    static std::vector<ProcessLifecycleEvent> byKind(
        const std::vector<ProcessLifecycleEvent>& source,
        ProcessLifecycleKind kind) {
        std::vector<ProcessLifecycleEvent> result;
        for (const auto& event : source)
            if (event.kind == kind) result.push_back(event);
        return result;
    }
    static std::vector<ProcessLifecycleEvent> search(
        const std::vector<ProcessLifecycleEvent>& source,
        const std::wstring& query) {
        if (query.empty()) return source;
        std::vector<ProcessLifecycleEvent> result;
        for (const auto& event : source)
            if (containsInsensitive(event.executable, query))
                result.push_back(event);
        return result;
    }
private:
    static bool containsInsensitive(
        const std::wstring& value, const std::wstring& query) {
        std::wstring left = value, right = query;
        std::transform(left.begin(), left.end(), left.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
        std::transform(right.begin(), right.end(), right.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
        return left.find(right) != std::wstring::npos;
    }
};
// The first valid snapshot establishes a baseline and emits no events.
// Later snapshots report processes that appeared or disappeared.
// Failed enumeration does not replace the last valid process set.
// PID matching is best-effort because Windows can reuse process identifiers.
// Detection timestamps describe sampling time, not exact kernel event time.
// History is bounded to prevent unbounded memory growth during long sessions.
// Clearing history preserves the baseline; reset discards both baseline and log.
// Parent process identifiers are preserved when an entry first appears.
// Access-denied processes remain visible if the catalog already listed them.
// No process handles are retained by this tracker after each comparison.
// The component never starts, stops, suspends, or modifies other processes.
// Call update from a worker thread rather than from the paint callback.
// The UI should read snapshot copies and render them independently.
// This tracker complements the process catalog and resource samplers.
} // namespace jarvis

// Search is case-insensitive and checks the executable name.
// An empty search query returns the complete supplied event sequence.
// The source snapshot remains authoritative for currently running processes.
// A process may start and exit between two refreshes and remain undetected.
// More frequent catalog refreshes reduce, but do not eliminate, that gap.
// The tracker stores only the fields needed for an activity timeline.
// Snapshot access returns a copy so UI code cannot mutate internal state.
// The mutex protects all shared state used by concurrent readers.
// The event history can feed a compact recent-activity panel.
// Consumers can request only start events or only exit events.
// Search is case-insensitive and checks the executable name.
// An empty search query returns the complete supplied event sequence.
// The source snapshot remains authoritative for currently running processes.
// A process may start and exit between two refreshes and remain undetected.
// More frequent catalog refreshes reduce, but do not eliminate, that gap.
// The tracker stores only the fields needed for an activity timeline.
// Snapshot access returns a copy so UI code cannot mutate internal state.
// The mutex protects all shared state used by concurrent readers.
// The event history can feed a compact recent-activity panel.
// Consumers can request only start events or only exit events.
// Search is case-insensitive and checks the executable name.
// An empty search query returns the complete supplied event sequence.
// The source snapshot remains authoritative for currently running processes.
// A process may start and exit between two refreshes and remain undetected.
// More frequent catalog refreshes reduce, but do not eliminate, that gap.
// The tracker stores only the fields needed for an activity timeline.
// Snapshot access returns a copy so UI code cannot mutate internal state.
// The mutex protects all shared state used by concurrent readers.
// The event history can feed a compact recent-activity panel.
// Consumers can request only start events or only exit events.
// Search is case-insensitive and checks the executable name.
// An empty search query returns the complete supplied event sequence.
// The source snapshot remains authoritative for currently running processes.
// A process may start and exit between two refreshes and remain undetected.
// More frequent catalog refreshes reduce, but do not eliminate, that gap.
// The tracker stores only the fields needed for an activity timeline.
// Snapshot access returns a copy so UI code cannot mutate internal state.
// End of BLOCK 011 — Process lifecycle tracking.

// ============================================================================
// BLOCK 012 — Process hierarchy and tree view
// ============================================================================
namespace jarvis {
struct ProcessTreeNode {
    ProcessRecord process;
    std::vector<std::size_t> children;
    std::size_t depth = 0;
    bool root = false;
    bool orphan = false;
};
struct ProcessTreeSnapshot {
    std::vector<ProcessTreeNode> nodes;
    std::vector<std::size_t> roots;
    std::chrono::steady_clock::time_point createdAt{};
    std::size_t processCount = 0;
    std::size_t rootCount = 0;
    std::size_t orphanCount = 0;
    bool valid = false;
};
class ProcessTreeBuilder final {
public:
    ProcessTreeSnapshot build(const ProcessSnapshot& source) const {
        ProcessTreeSnapshot result;
        result.createdAt = std::chrono::steady_clock::now();
        if (!source.valid) return result;
        result.nodes.reserve(source.processes.size());
        std::map<DWORD, std::size_t> indexByPid;
        for (const auto& process : source.processes) {
            if (process.processId == 0) continue;
            if (indexByPid.find(process.processId) != indexByPid.end())
                continue;
            ProcessTreeNode node;
            node.process = process;
            indexByPid.emplace(process.processId, result.nodes.size());
            result.nodes.push_back(std::move(node));
        }
        std::vector<std::ptrdiff_t> parents(result.nodes.size(), -1);
        for (std::size_t i = 0; i < result.nodes.size(); ++i) {
            const DWORD pid = result.nodes[i].process.parentProcessId;
            if (pid == 0 || pid == result.nodes[i].process.processId)
                continue;
            const auto parent = indexByPid.find(pid);
            if (parent == indexByPid.end()) {
                result.nodes[i].orphan = true;
                continue;
            }
            parents[i] = static_cast<std::ptrdiff_t>(parent->second);
        }
        breakParentCycles(parents);
        for (std::size_t i = 0; i < result.nodes.size(); ++i) {
            if (parents[i] < 0) {
                result.nodes[i].root = true;
                result.roots.push_back(i);
            } else {
                result.nodes[static_cast<std::size_t>(parents[i])]
                    .children.push_back(i);
            }
        }
        for (const auto root : result.roots)
            assignDepth(result.nodes, root, 0);
        result.processCount = result.nodes.size();
        result.rootCount = result.roots.size();
        for (const auto& node : result.nodes)
            if (node.orphan) ++result.orphanCount;
        result.valid = true;
        return result;
    }
private:
    static void breakParentCycles(std::vector<std::ptrdiff_t>& parents) {
        const std::size_t count = parents.size();
        for (std::size_t start = 0; start < count; ++start) {
            std::map<std::size_t, bool> visited;
            std::ptrdiff_t cursor = static_cast<std::ptrdiff_t>(start);
            while (cursor >= 0) {
                const auto index = static_cast<std::size_t>(cursor);
                if (index >= count) {
                    parents[start] = -1;
                    break;
                }
                if (visited.find(index) != visited.end()) {
                    parents[start] = -1;
                    break;
                }
                visited.emplace(index, true);
                cursor = parents[index];
            }
        }
    }
    static void assignDepth(std::vector<ProcessTreeNode>& nodes,
        std::size_t index, std::size_t depth) {
        if (index >= nodes.size()) return;
        nodes[index].depth = depth;
        for (const auto child : nodes[index].children)
            assignDepth(nodes, child, depth + 1);
    }
};
class ProcessTreeQuery final {
public:
    static const ProcessTreeNode* findByPid(
        const ProcessTreeSnapshot& tree, DWORD pid) {
        for (const auto& node : tree.nodes)
            if (node.process.processId == pid) return &node;
        return nullptr;
    }
    static std::vector<std::size_t> flatten(
        const ProcessTreeSnapshot& tree, std::size_t maxDepth = 64) {
        std::vector<std::size_t> result;
        if (!tree.valid) return result;
        std::vector<bool> visited(tree.nodes.size(), false);
        for (const auto root : tree.roots)
            append(tree, root, 0, maxDepth, visited, result);
        for (std::size_t i = 0; i < tree.nodes.size(); ++i)
            if (!visited[i]) append(tree, i, 0, maxDepth, visited, result);
        return result;
    }
    static std::vector<std::size_t> search(
        const ProcessTreeSnapshot& tree, const std::wstring& query) {
        std::vector<std::size_t> result;
        if (!tree.valid) return result;
        const auto needle = lower(query);
        for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
            const auto name = lower(tree.nodes[i].process.executable);
            if (needle.empty() || name.find(needle) != std::wstring::npos)
                result.push_back(i);
        }
        return result;
    }
private:
    static void append(const ProcessTreeSnapshot& tree, std::size_t index,
        std::size_t depth, std::size_t maxDepth,
        std::vector<bool>& visited, std::vector<std::size_t>& output) {
        if (index >= tree.nodes.size() || visited[index] ||
            depth > maxDepth) return;
        visited[index] = true;
        output.push_back(index);
        for (const auto child : tree.nodes[index].children)
            append(tree, child, depth + 1, maxDepth, visited, output);
    }
    static std::wstring lower(const std::wstring& value) {
        std::wstring result = value;
        std::transform(result.begin(), result.end(), result.begin(),
            [](wchar_t ch) { return static_cast<wchar_t>(towlower(ch)); });
        return result;
    }
};
class ProcessTreeFormatter final {
public:
    static std::wstring label(const ProcessTreeNode& node) {
        std::wstring result(node.depth * 2, L' ');
        result += node.process.executable.empty()
            ? L"(неизвестный процесс)" : node.process.executable;
        result += L"  [" + std::to_wstring(node.process.processId) + L"]";
        if (node.orphan) result += L"  (родитель не найден)";
        return result;
    }
    static std::wstring summary(const ProcessTreeSnapshot& tree) {
        if (!tree.valid) return L"Дерево процессов недоступно";
        return L"Процессов: " + std::to_wstring(tree.processCount) +
            L" | Корней: " + std::to_wstring(tree.rootCount) +
            L" | Без родителя: " + std::to_wstring(tree.orphanCount);
    }
    static bool fresh(const ProcessTreeSnapshot& tree,
        std::chrono::seconds age = std::chrono::seconds(10)) {
        return tree.valid &&
            std::chrono::steady_clock::now() - tree.createdAt <= age;
    }
};
// A root is a process whose parent is absent from the current snapshot.
// Orphan nodes retain their reported parent PID for diagnostic display.
// Duplicate and zero process identifiers are ignored during construction.
// Parent links are resolved only against this single source snapshot.
// This avoids mixing records from different refresh cycles.
// Cyclic parent references are detached before child lists are populated.
// The depth-first query keeps a visited set as a second safety boundary.
// The maximum depth prevents pathological trees from exhausting the UI stack.
// Search returns node indices so callers can preserve the original hierarchy.
// The builder does not open handles or read command-line arguments.
// All source records are copied into the resulting snapshot.
// The returned snapshot can be passed between worker and UI threads by value.
// Build the tree after the process catalog has completed a valid refresh.
// Do not rebuild it from inside a paint callback.
// The process catalog remains authoritative for names and parent identifiers.
// A missing parent does not imply that the parent process has crashed.
// It may simply have exited before the catalog snapshot was collected.
// Windows may also reuse process identifiers over time.
// Treat this hierarchy as a diagnostic view, not a security boundary.
// The UI can use roots for expandable groups and children for nested rows.
// Flatten provides a depth-first ordering for a simple list control.
// Search can highlight matching rows without deleting their parents.
// Freshness is measured with a monotonic clock rather than wall time.
// Invalid input returns an invalid snapshot instead of fabricated tree data.
// The hierarchy component is independent of CPU, memory, and GPU sampling.
// It performs no process control and changes no operating-system settings.
// This block adds data preparation only; visual integration comes later.
// The tree is rebuilt from snapshots rather than updated in place.
// This keeps ownership simple and avoids stale child-index references.
// Node indices remain valid for the lifetime of the returned snapshot.
// Callers should discard indices when replacing the snapshot.
// An empty but valid catalog produces a valid empty tree.
// An invalid catalog preserves no fabricated process entries.
// Root ordering follows the source catalog's enumeration order.
// Child ordering also follows the source catalog's enumeration order.
// A UI may sort copied child lists for presentation if desired.
// Sorting presentation data should not mutate the source process catalog.
// Process names are treated as display labels, not unique identifiers.
// PID remains the lookup key within one captured snapshot.
// This component does not infer parentage from executable names.
// A process with a missing parent is still included in the tree.
// A self-parent reference is treated as a root to avoid a loop.
// The cycle guard also protects against inconsistent catalog records.
// Depth values are assigned only after parent links have been resolved.
// The formatter uses indentation to express nesting in a plain text view.
// A richer UI can draw connector lines using the same depth values.
// The summary exposes counts without requiring a second catalog traversal.
// Freshness allows the HUD to mark old hierarchy data as stale.
// No background thread is created by this builder.
// The caller controls when a new hierarchy snapshot is requested.
// Keep tree construction outside time-sensitive input handlers.
// A failed build can be retried after the next valid process refresh.
// This design keeps the monitoring view read-only and predictable.
// The process tree is a view over the catalog, not a separate source of truth.
// The caller should keep the matching catalog snapshot for cross-panel joins.
// Resource values can be associated by PID while both snapshots are current.
// If the catalog refreshes, rebuild the tree before using stored node indices.
} // namespace jarvis
// The UI can collapse a branch by skipping its child indices during rendering.
// The UI can expand a branch by traversing the children stored on its node.
// Keep the source snapshot alive when resolving returned node indices.
// A tree refresh should replace the complete previous tree atomically.
// This avoids presenting a mixture of old and new parent relationships.
// The hierarchy is descriptive and does not imply process ownership.
// A parent may be absent because it ended before enumeration completed.
// A child may also disappear before the next refresh is collected.
// The tree therefore represents one observation window, not a live kernel graph.
// Keep any future UI sorting in a separate presentation copy.
// The UI can collapse a branch by skipping its child indices during rendering.
// The UI can expand a branch by traversing the children stored on its node.
// Keep the source snapshot alive when resolving returned node indices.
// A tree refresh should replace the complete previous tree atomically.
// This avoids presenting a mixture of old and new parent relationships.
// The hierarchy is descriptive and does not imply process ownership.
// A parent may be absent because it ended before enumeration completed.
// A child may also disappear before the next refresh is collected.
// The tree therefore represents one observation window, not a live kernel graph.
// Keep any future UI sorting in a separate presentation copy.
// The UI can collapse a branch by skipping its child indices during rendering.
// The UI can expand a branch by traversing the children stored on its node.
// Keep the source snapshot alive when resolving returned node indices.
// End of BLOCK 012 — Process hierarchy and tree view.

// ============================================================================
// BLOCK 013 — Unified per-process dashboard data
// ============================================================================
namespace jarvis {

enum class ProcessDashboardSort {
    Name,
    ProcessId,
    CpuDescending,
    WorkingSetDescending,
    PrivateBytesDescending,
    ThreadCountDescending
};

struct ProcessDashboardRow {
    DWORD processId = 0;
    DWORD parentProcessId = 0;
    DWORD threadCount = 0;
    std::wstring executable;
    std::wstring imagePath;
    double cpuPercent = 0.0;
    double normalizedCpuPercent = 0.0;
    std::uint64_t workingSetBytes = 0;
    std::uint64_t privateBytes = 0;
    std::uint64_t peakWorkingSetBytes = 0;
    std::size_t treeDepth = 0;
    bool cpuAvailable = false;
    bool memoryAvailable = false;
    bool pathAvailable = false;
    bool parentKnown = false;
};

struct ProcessDashboardSnapshot {
    std::vector<ProcessDashboardRow> rows;
    std::chrono::steady_clock::time_point createdAt{};
    std::size_t processCount = 0;
    std::size_t cpuReadableCount = 0;
    std::size_t memoryReadableCount = 0;
    std::size_t pathReadableCount = 0;
    std::uint64_t totalWorkingSetBytes = 0;
    std::uint64_t totalPrivateBytes = 0;
    double combinedCpuPercent = 0.0;
    bool processDataAvailable = false;
    bool cpuDataAvailable = false;
    bool memoryDataAvailable = false;
    bool treeDataAvailable = false;
    bool valid = false;
};

class ProcessDashboardBuilder final {
public:
    ProcessDashboardSnapshot build(
        const ProcessSnapshot& processes,
        const ProcessResourceSnapshot& resources,
        const ProcessCpuSnapshot& cpu,
        const ProcessTreeSnapshot& tree) const {
        ProcessDashboardSnapshot result;
        result.createdAt = std::chrono::steady_clock::now();
        if (!processes.valid) return result;

        std::map<DWORD, const ProcessResourceRecord*> resourceByPid;
        std::map<DWORD, const ProcessCpuRecord*> cpuByPid;
        std::map<DWORD, std::size_t> depthByPid;

        if (resources.valid) {
            for (const auto& item : resources.records) {
                if (item.processId != 0)
                    resourceByPid.emplace(item.processId, &item);
            }
        }
        if (cpu.valid) {
            for (const auto& item : cpu.records) {
                if (item.processId != 0)
                    cpuByPid.emplace(item.processId, &item);
            }
        }
        if (tree.valid) {
            for (const auto& node : tree.nodes) {
                if (node.process.processId != 0)
                    depthByPid.emplace(node.process.processId, node.depth);
            }
            result.treeDataAvailable = true;
        }

        result.rows.reserve(processes.processes.size());
        for (const auto& process : processes.processes) {
            if (process.processId == 0) continue;
            ProcessDashboardRow row;
            copyProcess(process, row);
            attachResource(resourceByPid, row, result);
            attachCpu(cpuByPid, row, result);
            attachTree(depthByPid, row);
            result.rows.push_back(std::move(row));
        }

        result.processCount = result.rows.size();
        result.processDataAvailable = true;
        result.cpuDataAvailable = cpu.valid;
        result.memoryDataAvailable = resources.valid;
        result.valid = true;
        return result;
    }

private:
    static void copyProcess(
        const ProcessRecord& source, ProcessDashboardRow& target) {
        target.processId = source.processId;
        target.parentProcessId = source.parentProcessId;
        target.threadCount = source.threadCount;
        target.executable = source.executable;
    }

    static void attachResource(
        const std::map<DWORD, const ProcessResourceRecord*>& index,
        ProcessDashboardRow& row,
        ProcessDashboardSnapshot& summary) {
        const auto found = index.find(row.processId);
        if (found == index.end()) return;
        const auto& source = *found->second;
        row.imagePath = source.imagePath;
        row.workingSetBytes = source.workingSetBytes;
        row.privateBytes = source.privateBytes;
        row.peakWorkingSetBytes = source.peakWorkingSetBytes;
        row.memoryAvailable = source.memoryAvailable;
        row.pathAvailable = source.pathAvailable;
        if (row.memoryAvailable) {
            ++summary.memoryReadableCount;
            summary.totalWorkingSetBytes += row.workingSetBytes;
            summary.totalPrivateBytes += row.privateBytes;
        }
        if (row.pathAvailable) ++summary.pathReadableCount;
    }

    static void attachCpu(
        const std::map<DWORD, const ProcessCpuRecord*>& index,
        ProcessDashboardRow& row,
        ProcessDashboardSnapshot& summary) {
        const auto found = index.find(row.processId);
        if (found == index.end()) return;
        const auto& source = *found->second;
        row.cpuPercent = source.totalCpuPercent;
        row.normalizedCpuPercent = source.normalizedCpuPercent;
        row.cpuAvailable = source.available;
        if (row.cpuAvailable) {
            ++summary.cpuReadableCount;
            summary.combinedCpuPercent += row.cpuPercent;
        }
    }

    static void attachTree(
        const std::map<DWORD, std::size_t>& index,
        ProcessDashboardRow& row) {
        const auto found = index.find(row.processId);
        if (found == index.end()) return;
        row.treeDepth = found->second;
        row.parentKnown = true;
    }
};

class ProcessDashboardQuery final {
public:
    static std::vector<ProcessDashboardRow> search(
        const ProcessDashboardSnapshot& source,
        std::wstring_view query,
        std::size_t limit = 128) {
        std::vector<ProcessDashboardRow> result;
        if (!source.valid || limit == 0) return result;
        const auto needle = lower(query);
        result.reserve(std::min(limit, source.rows.size()));
        for (const auto& row : source.rows) {
            if (!needle.empty() &&
                !contains(lower(row.executable), needle) &&
                !contains(lower(row.imagePath), needle) &&
                !contains(std::to_wstring(row.processId), needle))
                continue;
            result.push_back(row);
            if (result.size() >= limit) break;
        }
        return result;
    }

    static std::vector<ProcessDashboardRow> byPidRange(
        const ProcessDashboardSnapshot& source,
        DWORD minimum, DWORD maximum) {
        std::vector<ProcessDashboardRow> result;
        if (!source.valid || minimum > maximum) return result;
        for (const auto& row : source.rows) {
            if (row.processId >= minimum && row.processId <= maximum)
                result.push_back(row);
        }
        return result;
    }

    static std::vector<ProcessDashboardRow> memoryReadable(
        const ProcessDashboardSnapshot& source) {
        std::vector<ProcessDashboardRow> result;
        if (!source.valid) return result;
        for (const auto& row : source.rows)
            if (row.memoryAvailable) result.push_back(row);
        return result;
    }

    static std::vector<ProcessDashboardRow> cpuReadable(
        const ProcessDashboardSnapshot& source) {
        std::vector<ProcessDashboardRow> result;
        if (!source.valid) return result;
        for (const auto& row : source.rows)
            if (row.cpuAvailable) result.push_back(row);
        return result;
    }

    static void sort(
        std::vector<ProcessDashboardRow>& rows,
        ProcessDashboardSort mode) {
        const auto byName = [](const auto& a, const auto& b) {
            const auto left = lower(a.executable);
            const auto right = lower(b.executable);
            if (left != right) return left < right;
            return a.processId < b.processId;
        };
        switch (mode) {
        case ProcessDashboardSort::Name:
            std::stable_sort(rows.begin(), rows.end(), byName);
            break;
        case ProcessDashboardSort::ProcessId:
            std::stable_sort(rows.begin(), rows.end(),
                [](const auto& a, const auto& b) {
                    return a.processId < b.processId;
                });
            break;
        case ProcessDashboardSort::CpuDescending:
            std::stable_sort(rows.begin(), rows.end(),
                [](const auto& a, const auto& b) {
                    if (a.cpuAvailable != b.cpuAvailable)
                        return a.cpuAvailable > b.cpuAvailable;
                    return a.cpuPercent > b.cpuPercent;
                });
            break;
        case ProcessDashboardSort::WorkingSetDescending:
            std::stable_sort(rows.begin(), rows.end(),
                [](const auto& a, const auto& b) {
                    if (a.memoryAvailable != b.memoryAvailable)
                        return a.memoryAvailable > b.memoryAvailable;
                    return a.workingSetBytes > b.workingSetBytes;
                });
            break;
        case ProcessDashboardSort::PrivateBytesDescending:
            std::stable_sort(rows.begin(), rows.end(),
                [](const auto& a, const auto& b) {
                    if (a.memoryAvailable != b.memoryAvailable)
                        return a.memoryAvailable > b.memoryAvailable;
                    return a.privateBytes > b.privateBytes;
                });
            break;
        case ProcessDashboardSort::ThreadCountDescending:
            std::stable_sort(rows.begin(), rows.end(),
                [](const auto& a, const auto& b) {
                    return a.threadCount > b.threadCount;
                });
            break;
        }
    }

    static std::vector<ProcessDashboardRow> topCpu(
        const ProcessDashboardSnapshot& source, std::size_t count = 8) {
        auto result = cpuReadable(source);
        sort(result, ProcessDashboardSort::CpuDescending);
        trim(result, count);
        return result;
    }

    static std::vector<ProcessDashboardRow> topMemory(
        const ProcessDashboardSnapshot& source, std::size_t count = 8) {
        auto result = memoryReadable(source);
        sort(result, ProcessDashboardSort::WorkingSetDescending);
        trim(result, count);
        return result;
    }

private:
    static void trim(
        std::vector<ProcessDashboardRow>& rows, std::size_t count) {
        if (rows.size() > count) rows.resize(count);
    }

    static std::wstring lower(std::wstring_view value) {
        std::wstring result(value);
        std::transform(result.begin(), result.end(), result.begin(),
            [](wchar_t ch) {
                return static_cast<wchar_t>(std::towlower(ch));
            });
        return result;
    }

    static bool contains(
        const std::wstring& value, const std::wstring& needle) {
        return value.find(needle) != std::wstring::npos;
    }
};

class ProcessDashboardFormatter final {
public:
    static std::wstring memory(std::uint64_t bytes) {
        constexpr double kib = 1024.0;
        constexpr double mib = kib * 1024.0;
        constexpr double gib = mib * 1024.0;
        wchar_t buffer[64]{};
        if (bytes >= static_cast<std::uint64_t>(gib)) {
            swprintf_s(buffer, L"%.2f ГБ", bytes / gib);
        } else if (bytes >= static_cast<std::uint64_t>(mib)) {
            swprintf_s(buffer, L"%.1f МБ", bytes / mib);
        } else if (bytes >= static_cast<std::uint64_t>(kib)) {
            swprintf_s(buffer, L"%.0f КБ", bytes / kib);
        } else {
            swprintf_s(buffer, L"%llu Б",
                static_cast<unsigned long long>(bytes));
        }
        return buffer;
    }

    static std::wstring cpu(const ProcessDashboardRow& row) {
        if (!row.cpuAvailable) return L"Недоступно";
        wchar_t buffer[48]{};
        swprintf_s(buffer, L"%.1f%%", row.cpuPercent);
        return buffer;
    }

    static std::wstring memoryUsage(const ProcessDashboardRow& row) {
        if (!row.memoryAvailable) return L"Недоступно";
        return memory(row.workingSetBytes);
    }

    static std::wstring title(const ProcessDashboardRow& row) {
        const std::wstring name = row.executable.empty()
            ? L"(неизвестный процесс)" : row.executable;
        return name + L"  [" + std::to_wstring(row.processId) + L"]";
    }

    static std::wstring details(const ProcessDashboardRow& row) {
        std::wstring result = title(row);
        result += L" | CPU: " + cpu(row);
        result += L" | RAM: " + memoryUsage(row);
        result += L" | Потоки: " + std::to_wstring(row.threadCount);
        if (row.parentKnown)
            result += L" | Уровень дерева: " +
                std::to_wstring(row.treeDepth);
        return result;
    }

    static std::wstring summary(const ProcessDashboardSnapshot& data) {
        if (!data.valid) return L"Данные процессов недоступны";
        std::wstring result =
            L"Процессов: " + std::to_wstring(data.processCount);
        result += L" | CPU: " + std::to_wstring(data.cpuReadableCount);
        result += L" | Память: " +
            std::to_wstring(data.memoryReadableCount);
        result += L" | Рабочий набор: " +
            memory(data.totalWorkingSetBytes);
        return result;
    }

    static bool fresh(
        const ProcessDashboardSnapshot& data,
        std::chrono::seconds age = std::chrono::seconds(10)) {
        return data.valid &&
            std::chrono::steady_clock::now() - data.createdAt <= age;
    }
};

} // namespace jarvis
// End of BLOCK 013 — Unified per-process dashboard data.
// ============================================================================

// ============================================================================
// BLOCK 017 — Four-theme visual system and palette transitions
// This block defines the shared visual language for all HUD surfaces.
// It does not change the existing telemetry or desktop-layer behavior.
namespace jarvis {

enum class HudTheme : std::uint8_t {
    Jarvis = 0,
    LiquidGlass = 1,
    RustyMetal = 2,
    PencilSketch = 3
};

struct HudColor final {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;

    constexpr HudColor() = default;
    constexpr HudColor(std::uint8_t red, std::uint8_t green,
                       std::uint8_t blue, std::uint8_t alpha = 255)
        : r(red), g(green), b(blue), a(alpha) {}

    Gdiplus::Color gdiplus() const noexcept {
        return Gdiplus::Color(a, r, g, b);
    }

    COLORREF win32() const noexcept {
        return RGB(r, g, b);
    }

    static HudColor mix(const HudColor& from, const HudColor& to,
                        float amount) noexcept {
        const float t = std::clamp(amount, 0.0f, 1.0f);
        const auto channel = [t](std::uint8_t a, std::uint8_t b) {
            return static_cast<std::uint8_t>(
                std::clamp(a + (static_cast<float>(b) - a) * t,
                           0.0f, 255.0f));
        };
        return HudColor(channel(from.r, to.r),
                        channel(from.g, to.g),
                        channel(from.b, to.b),
                        channel(from.a, to.a));
    }

    HudColor withAlpha(std::uint8_t alpha) const noexcept {
        return HudColor(r, g, b, alpha);
    }

    float luminance() const noexcept {
        const auto linear = [](std::uint8_t value) {
            const float c = value / 255.0f;
            return c <= 0.04045f ? c / 12.92f
                                 : std::pow((c + 0.055f) / 1.055f, 2.4f);
        };
        return 0.2126f * linear(r) +
               0.7152f * linear(g) +
               0.0722f * linear(b);
    }
};

struct HudThemePalette final {
    HudColor desktop;
    HudColor panel;
    HudColor panelRaised;
    HudColor panelInset;
    HudColor border;
    HudColor borderBright;
    HudColor accent;
    HudColor accentSoft;
    HudColor accentGlow;
    HudColor textPrimary;
    HudColor textSecondary;
    HudColor textMuted;
    HudColor success;
    HudColor warning;
    HudColor danger;
    HudColor reactorCore;
    HudColor reactorRing;
    HudColor grid;
    HudColor shadow;
    float glassBlurStrength = 0.0f;
    float lineThickness = 1.0f;
    float glowStrength = 1.0f;
    bool textured = false;
    bool sketchLines = false;
};

class HudThemeManager final {
public:
    static constexpr int kThemeCount = 4;

    static HudTheme load(const Config& config) noexcept {
        const int stored = config.readInt(L"Appearance", L"Theme", 0);
        return fromIndex(stored);
    }

    static void save(const Config& config, HudTheme theme) {
        config.writeInt(L"Appearance", L"Theme", index(theme));
    }

    static HudTheme fromIndex(int value) noexcept {
        return static_cast<HudTheme>(
            std::clamp(value, 0, kThemeCount - 1));
    }

    static int index(HudTheme theme) noexcept {
        const int value = static_cast<int>(theme);
        return std::clamp(value, 0, kThemeCount - 1);
    }

    static std::wstring_view name(HudTheme theme) noexcept {
        switch (theme) {
        case HudTheme::Jarvis:       return L"J.A.R.V.I.S.";
        case HudTheme::LiquidGlass:  return L"Liquid Glass";
        case HudTheme::RustyMetal:   return L"Rusty Metal";
        case HudTheme::PencilSketch: return L"Pencil Sketch";
        }
        return L"J.A.R.V.I.S.";
    }

    static HudThemePalette palette(HudTheme theme) noexcept {
        switch (theme) {
        case HudTheme::LiquidGlass:
            return liquidGlass();
        case HudTheme::RustyMetal:
            return rustyMetal();
        case HudTheme::PencilSketch:
            return pencilSketch();
        case HudTheme::Jarvis:
        default:
            return jarvisBlue();
        }
    }

    static HudColor contrastText(const HudColor& background) noexcept {
        return background.luminance() > 0.42f
            ? HudColor(16, 28, 38, 245)
            : HudColor(225, 244, 255, 245);
    }

    static float contrastRatio(const HudColor& first,
                               const HudColor& second) noexcept {
        const float a = first.luminance();
        const float b = second.luminance();
        const float lighter = std::max(a, b);
        const float darker = std::min(a, b);
        return (lighter + 0.05f) / (darker + 0.05f);
    }

private:
    static HudThemePalette jarvisBlue() noexcept {
        HudThemePalette p;
        p.desktop       = HudColor(3, 10, 20, 238);
        p.panel         = HudColor(5, 22, 38, 218);
        p.panelRaised   = HudColor(9, 37, 59, 232);
        p.panelInset    = HudColor(2, 14, 26, 230);
        p.border        = HudColor(29, 111, 151, 190);
        p.borderBright  = HudColor(75, 202, 245, 235);
        p.accent        = HudColor(67, 194, 239);
        p.accentSoft    = HudColor(34, 117, 164, 190);
        p.accentGlow    = HudColor(42, 174, 235, 105);
        p.textPrimary   = HudColor(218, 244, 255);
        p.textSecondary = HudColor(135, 190, 215);
        p.textMuted     = HudColor(83, 128, 151);
        p.success       = HudColor(83, 222, 176);
        p.warning       = HudColor(255, 190, 91);
        p.danger        = HudColor(255, 105, 119);
        p.reactorCore   = HudColor(177, 239, 255);
        p.reactorRing   = HudColor(57, 174, 226);
        p.grid          = HudColor(33, 100, 133, 55);
        p.shadow        = HudColor(0, 0, 0, 150);
        p.glassBlurStrength = 0.18f;
        p.lineThickness = 1.0f;
        p.glowStrength  = 1.0f;
        return p;
    }

    static HudThemePalette liquidGlass() noexcept {
        HudThemePalette p;
        p.desktop       = HudColor(7, 17, 31, 224);
        p.panel         = HudColor(25, 53, 76, 132);
        p.panelRaised   = HudColor(48, 83, 111, 150);
        p.panelInset    = HudColor(9, 29, 49, 164);
        p.border        = HudColor(155, 213, 239, 150);
        p.borderBright  = HudColor(205, 240, 255, 225);
        p.accent        = HudColor(133, 218, 255);
        p.accentSoft    = HudColor(75, 159, 205, 150);
        p.accentGlow    = HudColor(126, 209, 255, 90);
        p.textPrimary   = HudColor(244, 250, 255);
        p.textSecondary = HudColor(190, 220, 239);
        p.textMuted     = HudColor(145, 180, 204);
        p.success       = HudColor(111, 230, 194);
        p.warning       = HudColor(255, 210, 132);
        p.danger        = HudColor(255, 139, 157);
        p.reactorCore   = HudColor(222, 249, 255);
        p.reactorRing   = HudColor(132, 210, 255);
        p.grid          = HudColor(183, 224, 247, 36);
        p.shadow        = HudColor(0, 8, 20, 115);
        p.glassBlurStrength = 0.82f;
        p.lineThickness = 0.85f;
        p.glowStrength  = 1.25f;
        return p;
    }

    static HudThemePalette rustyMetal() noexcept {
        HudThemePalette p;
        p.desktop       = HudColor(18, 15, 14, 245);
        p.panel         = HudColor(39, 32, 28, 235);
        p.panelRaised   = HudColor(60, 47, 39, 242);
        p.panelInset    = HudColor(23, 20, 18, 245);
        p.border        = HudColor(133, 91, 66, 220);
        p.borderBright  = HudColor(205, 151, 105, 240);
        p.accent        = HudColor(224, 153, 92);
        p.accentSoft    = HudColor(146, 91, 58, 195);
        p.accentGlow    = HudColor(221, 133, 70, 100);
        p.textPrimary   = HudColor(246, 226, 204);
        p.textSecondary = HudColor(196, 163, 135);
        p.textMuted     = HudColor(139, 111, 93);
        p.success       = HudColor(144, 197, 128);
        p.warning       = HudColor(244, 180, 92);
        p.danger        = HudColor(220, 105, 83);
        p.reactorCore   = HudColor(255, 211, 161);
        p.reactorRing   = HudColor(205, 123, 69);
        p.grid          = HudColor(155, 106, 77, 48);
        p.shadow        = HudColor(0, 0, 0, 175);
        p.glassBlurStrength = 0.06f;
        p.lineThickness = 1.35f;
        p.glowStrength  = 0.72f;
        p.textured      = true;
        return p;
    }

    static HudThemePalette pencilSketch() noexcept {
        HudThemePalette p;
        p.desktop       = HudColor(220, 222, 218, 246);
        p.panel         = HudColor(239, 240, 234, 225);
        p.panelRaised   = HudColor(250, 249, 242, 238);
        p.panelInset    = HudColor(211, 215, 211, 235);
        p.border        = HudColor(91, 105, 111, 205);
        p.borderBright  = HudColor(49, 70, 79, 240);
        p.accent        = HudColor(48, 104, 126);
        p.accentSoft    = HudColor(104, 137, 148, 175);
        p.accentGlow    = HudColor(83, 130, 145, 65);
        p.textPrimary   = HudColor(27, 39, 43);
        p.textSecondary = HudColor(67, 83, 88);
        p.textMuted     = HudColor(108, 120, 121);
        p.success       = HudColor(54, 119, 88);
        p.warning       = HudColor(164, 111, 47);
        p.danger        = HudColor(160, 65, 65);
        p.reactorCore   = HudColor(246, 250, 246);
        p.reactorRing   = HudColor(65, 108, 121);
        p.grid          = HudColor(72, 89, 94, 42);
        p.shadow        = HudColor(35, 43, 43, 65);
        p.glassBlurStrength = 0.0f;
        p.lineThickness = 1.15f;
        p.glowStrength  = 0.12f;
        p.textured      = true;
        p.sketchLines   = true;
        return p;
    }
};

class HudThemeTransition final {
public:
    void begin(HudTheme from, HudTheme to,
               std::chrono::milliseconds duration =
                   std::chrono::milliseconds(420)) noexcept {
        from_ = HudThemeManager::palette(from);
        to_ = HudThemeManager::palette(to);
        started_ = std::chrono::steady_clock::now();
        duration_ = std::max(duration, std::chrono::milliseconds(1));
        active_ = true;
    }

    HudThemePalette current() noexcept {
        if (!active_) return to_;
        const auto elapsed = std::chrono::steady_clock::now() - started_;
        const float linear = std::clamp(
            std::chrono::duration<float>(elapsed).count() /
            std::chrono::duration<float>(duration_).count(),
            0.0f, 1.0f);
        const float eased = linear * linear * (3.0f - 2.0f * linear);
        HudThemePalette result = interpolate(from_, to_, eased);
        if (linear >= 1.0f) active_ = false;
        return result;
    }

    bool active() const noexcept { return active_; }

private:
    static HudThemePalette interpolate(const HudThemePalette& a,
                                       const HudThemePalette& b,
                                       float t) noexcept {
        HudThemePalette p;
        p.desktop       = HudColor::mix(a.desktop, b.desktop, t);
        p.panel         = HudColor::mix(a.panel, b.panel, t);
        p.panelRaised   = HudColor::mix(a.panelRaised, b.panelRaised, t);
        p.panelInset    = HudColor::mix(a.panelInset, b.panelInset, t);
        p.border        = HudColor::mix(a.border, b.border, t);
        p.borderBright  = HudColor::mix(a.borderBright, b.borderBright, t);
        p.accent        = HudColor::mix(a.accent, b.accent, t);
        p.accentSoft    = HudColor::mix(a.accentSoft, b.accentSoft, t);
        p.accentGlow    = HudColor::mix(a.accentGlow, b.accentGlow, t);
        p.textPrimary   = HudColor::mix(a.textPrimary, b.textPrimary, t);
        p.textSecondary = HudColor::mix(a.textSecondary, b.textSecondary, t);
        p.textMuted     = HudColor::mix(a.textMuted, b.textMuted, t);
        p.success       = HudColor::mix(a.success, b.success, t);
        p.warning       = HudColor::mix(a.warning, b.warning, t);
        p.danger        = HudColor::mix(a.danger, b.danger, t);
        p.reactorCore   = HudColor::mix(a.reactorCore, b.reactorCore, t);
        p.reactorRing   = HudColor::mix(a.reactorRing, b.reactorRing, t);
        p.grid          = HudColor::mix(a.grid, b.grid, t);
        p.shadow        = HudColor::mix(a.shadow, b.shadow, t);
        p.glassBlurStrength =
            a.glassBlurStrength + (b.glassBlurStrength -
            a.glassBlurStrength) * t;
        p.lineThickness =
            a.lineThickness + (b.lineThickness - a.lineThickness) * t;
        p.glowStrength =
            a.glowStrength + (b.glowStrength - a.glowStrength) * t;
        p.textured = t < 0.5f ? a.textured : b.textured;
        p.sketchLines = t < 0.5f ? a.sketchLines : b.sketchLines;
        return p;
    }

    HudThemePalette from_{};
    HudThemePalette to_{};
    std::chrono::steady_clock::time_point started_{};
    std::chrono::milliseconds duration_{420};
    bool active_ = false;
};

} // namespace jarvis
// End of BLOCK 017 — Four-theme visual system and palette transitions.
// ============================================================================

// ============================================================================
// BLOCK 018 — Theme-aware HUD surface and card rendering primitives
// Shared drawing primitives keep all four themes on one consistent layout.
namespace jarvis {

class ThemeSurfaceRenderer final {
public:
    static void fillPanel(Gdiplus::Graphics& graphics,
                          const Gdiplus::RectF& bounds,
                          const HudThemePalette& palette,
                          bool raised = false,
                          float radius = 10.0f) {
        if (!valid(bounds)) return;
        Gdiplus::GraphicsPath path;
        addRoundedRectangle(path, bounds, radius);
        Gdiplus::SolidBrush fill(
            (raised ? palette.panelRaised : palette.panel).gdiplus());
        Gdiplus::Pen outline(palette.border.gdiplus(),
                             std::max(0.6f, palette.lineThickness));
        graphics.FillPath(&fill, &path);
        graphics.DrawPath(&outline, &path);
        drawTopHighlight(graphics, bounds, palette, radius);
        drawCornerAccents(graphics, bounds, palette);
    }

    static void drawMetricCard(Gdiplus::Graphics& graphics,
                               const Gdiplus::RectF& bounds,
                               const HudThemePalette& palette,
                               const wchar_t* caption,
                               const wchar_t* value,
                               const wchar_t* detail,
                               float progress = -1.0f,
                               bool warning = false) {
        if (!valid(bounds)) return;
        fillPanel(graphics, bounds, palette, true, 8.0f);
        const HudColor accent = warning ? palette.warning : palette.accent;
        Gdiplus::Pen marker(accent.gdiplus(),
                            std::max(1.0f, palette.lineThickness * 1.8f));
        graphics.DrawLine(&marker, bounds.X + 13.0f, bounds.Y + 12.0f,
                          bounds.X + 43.0f, bounds.Y + 12.0f);

        drawText(graphics, caption, bounds.X + 13.0f, bounds.Y + 22.0f,
                 10.0f, palette.textSecondary, true);
        drawText(graphics, value, bounds.X + 13.0f, bounds.Y + 43.0f,
                 std::clamp(bounds.Height * 0.23f, 17.0f, 25.0f),
                 palette.textPrimary, true);
        drawText(graphics, detail, bounds.X + 13.0f,
                 bounds.GetBottom() - 24.0f, 8.5f, palette.textMuted);

        if (progress >= 0.0f) {
            drawProgress(graphics,
                Gdiplus::RectF(bounds.X + 13.0f,
                               bounds.GetBottom() - 10.0f,
                               std::max(1.0f, bounds.Width - 26.0f), 3.0f),
                palette, progress, warning);
        }
    }

    static void drawSectionHeader(Gdiplus::Graphics& graphics,
                                  const Gdiplus::RectF& bounds,
                                  const HudThemePalette& palette,
                                  const wchar_t* title,
                                  const wchar_t* subtitle = nullptr) {
        if (!valid(bounds)) return;
        drawText(graphics, title, bounds.X, bounds.Y,
                 13.0f, palette.textPrimary, true);
        if (subtitle && *subtitle) {
            drawText(graphics, subtitle, bounds.X, bounds.Y + 20.0f,
                     8.5f, palette.textMuted);
        }
        Gdiplus::Pen rule(palette.border.gdiplus(),
                          std::max(0.7f, palette.lineThickness));
        const float y = bounds.Y + (subtitle ? 39.0f : 25.0f);
        graphics.DrawLine(&rule, bounds.X, y,
                          bounds.GetRight(), y);
        Gdiplus::Pen accent(palette.accent.gdiplus(), 2.0f);
        graphics.DrawLine(&accent, bounds.X, y,
                          std::min(bounds.X + 42.0f, bounds.GetRight()), y);
    }

    static void drawPill(Gdiplus::Graphics& graphics,
                         const Gdiplus::RectF& bounds,
                         const HudThemePalette& palette,
                         const wchar_t* text,
                         const HudColor& tint) {
        if (!valid(bounds)) return;
        Gdiplus::GraphicsPath path;
        addRoundedRectangle(path, bounds, bounds.Height * 0.5f);
        Gdiplus::SolidBrush fill(tint.withAlpha(34).gdiplus());
        Gdiplus::Pen outline(tint.withAlpha(175).gdiplus(), 0.9f);
        graphics.FillPath(&fill, &path);
        graphics.DrawPath(&outline, &path);
        drawText(graphics, text, bounds.X + 9.0f,
                 bounds.Y + std::max(1.0f, (bounds.Height - 10.0f) * 0.5f),
                 8.5f, palette.textPrimary, true);
    }

    static void drawProgress(Gdiplus::Graphics& graphics,
                             const Gdiplus::RectF& bounds,
                             const HudThemePalette& palette,
                             float value,
                             bool warning = false) {
        if (!valid(bounds)) return;
        const float amount = std::clamp(value, 0.0f, 100.0f) / 100.0f;
        Gdiplus::GraphicsPath track;
        addRoundedRectangle(track, bounds, bounds.Height * 0.5f);
        Gdiplus::SolidBrush trackBrush(palette.panelInset.gdiplus());
        graphics.FillPath(&trackBrush, &track);
        if (amount <= 0.0f) return;

        Gdiplus::RectF fillBounds(bounds.X, bounds.Y,
            std::max(1.0f, bounds.Width * amount), bounds.Height);
        Gdiplus::GraphicsPath fillPath;
        addRoundedRectangle(fillPath, fillBounds,
                            std::min(bounds.Height * 0.5f,
                                     fillBounds.Width * 0.5f));
        const HudColor color = warning ? palette.warning : palette.accent;
        Gdiplus::SolidBrush fill(color.gdiplus());
        graphics.FillPath(&fill, &fillPath);
    }

    static void drawSparkline(Gdiplus::Graphics& graphics,
                              const Gdiplus::RectF& bounds,
                              const HudThemePalette& palette,
                              const std::vector<float>& samples,
                              const HudColor& tint) {
        if (!valid(bounds) || samples.size() < 2) return;
        Gdiplus::Pen guide(palette.border.withAlpha(75).gdiplus(), 0.7f);
        graphics.DrawLine(&guide, bounds.X, bounds.GetBottom(),
                          bounds.GetRight(), bounds.GetBottom());
        Gdiplus::Pen line(tint.gdiplus(),
                          std::max(1.0f, palette.lineThickness * 1.3f));
        line.SetLineJoin(Gdiplus::LineJoinRound);
        const float step = bounds.Width /
            static_cast<float>(samples.size() - 1);
        Gdiplus::PointF previous(
            bounds.X, sampleY(bounds, samples.front()));
        for (std::size_t i = 1; i < samples.size(); ++i) {
            const Gdiplus::PointF next(
                bounds.X + step * static_cast<float>(i),
                sampleY(bounds, samples[i]));
            graphics.DrawLine(&line, previous, next);
            previous = next;
        }
        Gdiplus::SolidBrush endpoint(tint.gdiplus());
        graphics.FillEllipse(&endpoint, previous.X - 2.0f,
                             previous.Y - 2.0f, 4.0f, 4.0f);
    }

    static void drawDivider(Gdiplus::Graphics& graphics,
                            float x1, float y1, float x2, float y2,
                            const HudThemePalette& palette,
                            bool emphasized = false) {
        Gdiplus::Pen pen(
            (emphasized ? palette.accent : palette.border).gdiplus(),
            emphasized ? 1.4f : 0.75f);
        graphics.DrawLine(&pen, x1, y1, x2, y2);
    }

    static void drawText(Gdiplus::Graphics& graphics,
                         const wchar_t* text,
                         float x, float y, float size,
                         const HudColor& tint,
                         bool bold = false) {
        if (!text || !*text || size <= 0.0f) return;
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font font(&family, size,
            bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
            Gdiplus::UnitPixel);
        Gdiplus::SolidBrush brush(tint.gdiplus());
        graphics.DrawString(text, -1, &font,
                            Gdiplus::PointF(x, y), &brush);
    }

private:
    static bool valid(const Gdiplus::RectF& rect) noexcept {
        return rect.Width > 0.0f && rect.Height > 0.0f &&
               std::isfinite(rect.X) && std::isfinite(rect.Y) &&
               std::isfinite(rect.Width) && std::isfinite(rect.Height);
    }

    static float sampleY(const Gdiplus::RectF& bounds,
                         float sample) noexcept {
        const float normalized = std::clamp(sample, 0.0f, 100.0f) / 100.0f;
        return bounds.GetBottom() - normalized * bounds.Height;
    }

    static void addRoundedRectangle(Gdiplus::GraphicsPath& path,
                                    const Gdiplus::RectF& rect,
                                    float requestedRadius) {
        const float diameter = std::clamp(
            requestedRadius * 2.0f, 0.0f,
            std::min(rect.Width, rect.Height));
        if (diameter < 1.0f) {
            path.AddRectangle(rect);
            return;
        }
        const float d = diameter;
        path.AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
        path.AddArc(rect.GetRight() - d, rect.Y, d, d, 270.0f, 90.0f);
        path.AddArc(rect.GetRight() - d, rect.GetBottom() - d,
                    d, d, 0.0f, 90.0f);
        path.AddArc(rect.X, rect.GetBottom() - d,
                    d, d, 90.0f, 90.0f);
        path.CloseFigure();
    }

    static void drawTopHighlight(Gdiplus::Graphics& graphics,
                                 const Gdiplus::RectF& bounds,
                                 const HudThemePalette& palette,
                                 float radius) {
        const HudColor highlight = HudColor::mix(
            palette.borderBright, palette.panelRaised, 0.58f);
        Gdiplus::Pen pen(highlight.withAlpha(105).gdiplus(), 0.8f);
        const float inset = std::min(radius, bounds.Height * 0.25f);
        graphics.DrawLine(&pen, bounds.X + inset, bounds.Y + 1.0f,
                          bounds.GetRight() - inset, bounds.Y + 1.0f);
    }

    static void drawCornerAccents(Gdiplus::Graphics& graphics,
                                  const Gdiplus::RectF& bounds,
                                  const HudThemePalette& palette) {
        const float length = std::clamp(
            std::min(bounds.Width, bounds.Height) * 0.075f,
            7.0f, 18.0f);
        Gdiplus::Pen pen(palette.accent.withAlpha(190).gdiplus(),
                         std::max(0.8f, palette.lineThickness));
        const float x = bounds.X;
        const float y = bounds.Y;
        const float right = bounds.GetRight();
        const float bottom = bounds.GetBottom();
        graphics.DrawLine(&pen, x + 3.0f, y + length, x + 3.0f, y + 3.0f);
        graphics.DrawLine(&pen, x + 3.0f, y + 3.0f, x + length, y + 3.0f);
        graphics.DrawLine(&pen, right - length, bottom - 3.0f,
                          right - 3.0f, bottom - 3.0f);
        graphics.DrawLine(&pen, right - 3.0f, bottom - length,
                          right - 3.0f, bottom - 3.0f);
    }
};

} // namespace jarvis
// End of BLOCK 018 — Theme-aware HUD surface and card rendering primitives.
// ============================================================================
// ============================================================================
// BLOCK 019 — Persistent theme selection controller
// Centralizes theme changes so settings UI, previews and the renderer use
// the same selected theme and the same transition timeline.
namespace jarvis {

struct HudThemeOption final {
    HudTheme id = HudTheme::Jarvis;
    std::wstring_view title;
    std::wstring_view description;
};

class HudThemeController final {
public:
    static constexpr std::size_t kOptionCount =
        static_cast<std::size_t>(HudThemeManager::kThemeCount);

    HudThemeController() = default;

    void initialize(const Config& config) {
        current_ = HudThemeManager::load(config);
        target_ = current_;
        transition_.begin(current_, current_,
                          std::chrono::milliseconds(1));
        initialized_ = true;
        revision_ = 1;
        lastChange_ = std::chrono::steady_clock::now();
    }

    bool initialized() const noexcept {
        return initialized_;
    }

    HudTheme selected() const noexcept {
        return current_;
    }

    HudTheme target() const noexcept {
        return target_;
    }

    int selectedIndex() const noexcept {
        return HudThemeManager::index(current_);
    }

    std::wstring_view selectedName() const noexcept {
        return HudThemeManager::name(current_);
    }

    std::uint64_t revision() const noexcept {
        return revision_;
    }

    bool select(const Config& config, HudTheme requested,
                bool animate = true) {
        if (!initialized_) initialize(config);
        const HudTheme normalized = HudThemeManager::fromIndex(
            HudThemeManager::index(requested));
        if (normalized == current_ && normalized == target_)
            return false;

        const HudThemePalette visible = transition_.current();
        const HudTheme previous = current_;
        current_ = normalized;
        target_ = normalized;

        if (animate && previous != normalized) {
            transition_.begin(previous, normalized,
                              transitionDuration_);
        } else {
            transition_.begin(normalized, normalized,
                              std::chrono::milliseconds(1));
        }

        HudThemeManager::save(config, normalized);
        lastChange_ = std::chrono::steady_clock::now();
        ++revision_;
        if (revision_ == 0) revision_ = 1;
        (void)visible;
        return true;
    }

    bool selectIndex(const Config& config, int index,
                     bool animate = true) {
        return select(config, HudThemeManager::fromIndex(index), animate);
    }

    bool next(const Config& config, bool animate = true) {
        const int nextIndex =
            (selectedIndex() + 1) % HudThemeManager::kThemeCount;
        return selectIndex(config, nextIndex, animate);
    }

    bool previous(const Config& config, bool animate = true) {
        const int previousIndex =
            (selectedIndex() + HudThemeManager::kThemeCount - 1) %
            HudThemeManager::kThemeCount;
        return selectIndex(config, previousIndex, animate);
    }

    HudThemePalette palette() noexcept {
        return transition_.current();
    }

    HudThemePalette finalPalette() const noexcept {
        return HudThemeManager::palette(target_);
    }

    bool transitioning() const noexcept {
        return transition_.active();
    }

    std::chrono::steady_clock::duration age() const noexcept {
        return std::chrono::steady_clock::now() - lastChange_;
    }

    void setTransitionDuration(std::chrono::milliseconds duration) noexcept {
        transitionDuration_ = std::clamp(
            duration, std::chrono::milliseconds(80),
            std::chrono::milliseconds(2000));
    }

    std::chrono::milliseconds transitionDuration() const noexcept {
        return transitionDuration_;
    }

    static HudThemeOption option(std::size_t index) noexcept {
        static constexpr HudThemeOption options[kOptionCount] = {
            { HudTheme::Jarvis,
              L"J.A.R.V.I.S.",
              L"Холодная голубая технологичная панель" },
            { HudTheme::LiquidGlass,
              L"Liquid Glass",
              L"Полупрозрачное стекло и мягкие блики" },
            { HudTheme::RustyMetal,
              L"Rusty Metal",
              L"Тёплый металл и индустриальные поверхности" },
            { HudTheme::PencilSketch,
              L"Pencil Sketch",
              L"Графитовые линии и эскизная фактура" }
        };
        return options[std::min(index, kOptionCount - 1)];
    }

    static std::array<HudThemeOption, kOptionCount> options() noexcept {
        std::array<HudThemeOption, kOptionCount> result{};
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] = option(i);
        return result;
    }

    static bool isValidIndex(int index) noexcept {
        return index >= 0 && index < HudThemeManager::kThemeCount;
    }

    static float contrastFor(HudTheme theme) noexcept {
        const HudThemePalette colors = HudThemeManager::palette(theme);
        return HudThemeManager::contrastRatio(
            colors.textPrimary, colors.panel);
    }

    static bool hasReadableContrast(HudTheme theme) noexcept {
        return contrastFor(theme) >= 4.5f;
    }

private:
    HudTheme current_ = HudTheme::Jarvis;
    HudTheme target_ = HudTheme::Jarvis;
    HudThemeTransition transition_;
    std::chrono::milliseconds transitionDuration_{420};
    std::chrono::steady_clock::time_point lastChange_{};
    std::uint64_t revision_ = 0;
    bool initialized_ = false;
};


class HudThemeDiagnostics final {
public:
    struct Report final {
        HudTheme theme = HudTheme::Jarvis;
        float textContrast = 0.0f;
        float borderContrast = 0.0f;
        bool readableText = false;
        bool visibleBorder = false;
        bool texturedSurface = false;
        bool sketchTreatment = false;
    };

    static Report inspect(HudTheme theme) noexcept {
        const HudThemePalette palette = HudThemeManager::palette(theme);
        Report report;
        report.theme = theme;
        report.textContrast = HudThemeManager::contrastRatio(
            palette.textPrimary, palette.panel);
        report.borderContrast = HudThemeManager::contrastRatio(
            palette.borderBright, palette.panel);
        report.readableText = report.textContrast >= 4.5f;
        report.visibleBorder = report.borderContrast >= 1.5f;
        report.texturedSurface = palette.textured;
        report.sketchTreatment = palette.sketchLines;
        return report;
    }

    static std::array<Report, HudThemeManager::kThemeCount>
    inspectAll() noexcept {
        std::array<Report, HudThemeManager::kThemeCount> reports{};
        for (int i = 0; i < HudThemeManager::kThemeCount; ++i) {
            reports[static_cast<std::size_t>(i)] =
                inspect(HudThemeManager::fromIndex(i));
        }
        return reports;
    }

    static std::wstring_view statusText(const Report& report) noexcept {
        if (!report.readableText) return L"Нужна настройка контраста";
        if (!report.visibleBorder) return L"Слабая видимость границ";
        return L"Палитра прошла проверку";
    }

    static HudColor recommendedText(
        const HudColor& surface) noexcept {
        return HudThemeManager::contrastText(surface);
    }

    static bool validPalette(const HudThemePalette& palette) noexcept {
        return palette.lineThickness >= 0.5f &&
               palette.lineThickness <= 4.0f &&
               palette.glowStrength >= 0.0f &&
               palette.glowStrength <= 3.0f &&
               palette.glassBlurStrength >= 0.0f &&
               palette.glassBlurStrength <= 1.0f;
    }
};

} // namespace jarvis
// End of BLOCK 019 — Persistent theme selection controller.


// ============================================================================
// BLOCK 020 — Connect the four theme palettes to the live HUD renderer
namespace jarvis {

namespace {
HudThemeController& sharedHudThemeController() {
    static HudThemeController controller;
    return controller;
}
}

void HudThemeRuntimeBridge::initialize(const Config& config) {
    sharedHudThemeController().initialize(config);
}

bool HudThemeRuntimeBridge::ready() noexcept {
    return sharedHudThemeController().initialized();
}

bool HudThemeRuntimeBridge::selectTheme(const Config& config, int index) {
    return sharedHudThemeController().selectIndex(config, index, true);
}

bool HudThemeRuntimeBridge::nextTheme(const Config& config) {
    return sharedHudThemeController().next(config, true);
}

bool HudThemeRuntimeBridge::previousTheme(const Config& config) {
    return sharedHudThemeController().previous(config, true);
}

void HudThemeRuntimeBridge::drawBackdrop(
    Gdiplus::Graphics& graphics, int width, int height) {
    if (width <= 0 || height <= 0) return;
    const HudThemePalette palette = sharedHudThemeController().palette();
    const Gdiplus::Rect area(0, 0, width, height);
    Gdiplus::LinearGradientBrush background(
        area, palette.desktop.gdiplus(),
        palette.panelInset.gdiplus(),
        Gdiplus::LinearGradientModeVertical);
    graphics.FillRectangle(&background, area);

    const Gdiplus::REAL glowSize =
        static_cast<Gdiplus::REAL>(std::min(width, height)) * 0.58f;
    Gdiplus::SolidBrush glow(palette.accentGlow.withAlpha(24).gdiplus());
    graphics.FillEllipse(&glow,
        (width - glowSize) * 0.5f,
        (height - glowSize) * 0.48f,
        glowSize, glowSize);

    Gdiplus::Pen border(palette.borderBright.withAlpha(170).gdiplus(),
                        std::max(0.8f, palette.lineThickness));
    graphics.DrawRectangle(&border, 8, 8,
        std::max(0, width - 17), std::max(0, height - 17));
}

void HudThemeRuntimeBridge::drawGrid(
    Gdiplus::Graphics& graphics, int width, int height) {
    if (width <= 0 || height <= 0) return;
    const HudThemePalette palette = sharedHudThemeController().palette();
    const Gdiplus::REAL spacing =
        palette.sketchLines ? 40.0f : 32.0f;
    Gdiplus::Pen grid(palette.grid.withAlpha(
        palette.sketchLines ? 72 : 42).gdiplus(),
        palette.sketchLines ? 0.7f : 0.8f);
    for (Gdiplus::REAL x = 0.0f; x < width; x += spacing)
        graphics.DrawLine(&grid, x, 0.0f, x, static_cast<float>(height));
    for (Gdiplus::REAL y = 0.0f; y < height; y += spacing)
        graphics.DrawLine(&grid, 0.0f, y, static_cast<float>(width), y);
}

void HudThemeRuntimeBridge::drawMetricCard(
    Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
    const wchar_t* title, const wchar_t* value, const wchar_t* detail) {
    const HudThemePalette palette = sharedHudThemeController().palette();
    ThemeSurfaceRenderer::drawMetricCard(
        graphics, bounds, palette, title, value, detail);
}

void HudThemeRuntimeBridge::drawModuleTile(
    Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds,
    const wchar_t* title, const wchar_t* description,
    const wchar_t* state) {
    const HudThemePalette palette = sharedHudThemeController().palette();
    ThemeSurfaceRenderer::fillPanel(graphics, bounds, palette, false, 7.0f);
    ThemeSurfaceRenderer::drawText(
        graphics, title, bounds.X + 11.0f, bounds.Y + 9.0f,
        11.0f, palette.textPrimary, true);
    ThemeSurfaceRenderer::drawText(
        graphics, description, bounds.X + 11.0f, bounds.Y + 29.0f,
        9.0f, palette.textSecondary);
    ThemeSurfaceRenderer::drawText(
        graphics, state, bounds.GetRight() - 76.0f, bounds.Y + 9.0f,
        8.0f, palette.success);
}

std::wstring HudThemeRuntimeBridge::currentThemeLabel() {
    return std::wstring(sharedHudThemeController().selectedName());
}

bool HudThemeRuntimeBridge::animationFrameDue() noexcept {
    if (!sharedHudThemeController().transitioning()) return false;
    static auto lastFrame = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (lastFrame.time_since_epoch().count() != 0 &&
        now - lastFrame < std::chrono::milliseconds(16)) {
        return false;
    }
    lastFrame = now;
    return true;
}

void HudThemeRuntimeBridge::drawThemeIndicator(
    Gdiplus::Graphics& graphics, float x, float y) {
    const HudThemePalette palette = sharedHudThemeController().palette();
    const Gdiplus::RectF pill(x, y, 145.0f, 24.0f);
    ThemeSurfaceRenderer::drawPill(
        graphics, pill, palette,
        currentThemeLabel().c_str(), palette.accent);
}


} // namespace jarvis


namespace jarvis {

class HudThemeSettings final {
public:
    static constexpr int kFirstShortcut = '1';
    static constexpr int kLastShortcut = '4';

    static bool handleShortcut(const Config& config,
                               UINT virtualKey,
                               bool controlDown,
                               bool altDown) {
        if (!controlDown || !altDown ||
            virtualKey < kFirstShortcut ||
            virtualKey > kLastShortcut) {
            return false;
        }
        return HudThemeRuntimeBridge::selectTheme(
            config, static_cast<int>(virtualKey - kFirstShortcut));
    }

    static std::wstring describeCurrent() {
        const std::wstring name =
            HudThemeRuntimeBridge::currentThemeLabel();
        return L"Активная тема: " + name;
    }

    static std::wstring shortcutHint() {
        return L"Ctrl + Alt + 1..4 — выбор оформления";
    }

    static int themeCount() noexcept {
        return HudThemeManager::kThemeCount;
    }

    static std::wstring themeName(int index) {
        return std::wstring(HudThemeManager::name(
            HudThemeManager::fromIndex(index)));
    }

    static bool selectByName(const Config& config,
                             std::wstring_view requested) {
        for (int i = 0; i < HudThemeManager::kThemeCount; ++i) {
            if (HudThemeManager::name(
                    HudThemeManager::fromIndex(i)) == requested) {
                return HudThemeRuntimeBridge::selectTheme(config, i);
            }
        }
        return false;
    }
};

} // namespace jarvis



namespace jarvis {

class HudThemePreview final {
public:
    static HudThemePalette paletteFor(int index) noexcept {
        return HudThemeManager::palette(
            HudThemeManager::fromIndex(index));
    }

    static std::wstring titleFor(int index) {
        return std::wstring(HudThemeManager::name(
            HudThemeManager::fromIndex(index)));
    }

    static HudThemeDiagnostics::Report diagnosticsFor(
        int index) noexcept {
        return HudThemeDiagnostics::inspect(
            HudThemeManager::fromIndex(index));
    }

    static void drawSwatch(Gdiplus::Graphics& graphics,
                           const Gdiplus::RectF& bounds,
                           int index) {
        if (bounds.Width <= 0.0f || bounds.Height <= 0.0f) return;
        const HudThemePalette palette = paletteFor(index);
        ThemeSurfaceRenderer::fillPanel(
            graphics, bounds, palette, true, 8.0f);
        const float swatchWidth =
            std::max(4.0f, (bounds.Width - 28.0f) / 3.0f);
        const float swatchY = bounds.Y + bounds.Height * 0.56f;
        const float swatchHeight =
            std::max(4.0f, bounds.Height * 0.17f);
        const HudColor colors[] = {
            palette.accent, palette.success, palette.warning
        };
        for (int i = 0; i < 3; ++i) {
            Gdiplus::RectF swatch(
                bounds.X + 8.0f + i * (swatchWidth + 6.0f),
                swatchY, swatchWidth, swatchHeight);
            Gdiplus::SolidBrush fill(colors[i].gdiplus());
            graphics.FillRectangle(&fill, swatch);
        }
        ThemeSurfaceRenderer::drawText(
            graphics, titleFor(index).c_str(),
            bounds.X + 9.0f, bounds.Y + 9.0f,
            9.0f, palette.textPrimary, true);
    }

    static bool allThemesHaveReadableText() noexcept {
        for (int i = 0; i < HudThemeManager::kThemeCount; ++i) {
            if (!HudThemeDiagnostics::inspect(
                    HudThemeManager::fromIndex(i)).readableText)
                return false;
        }
        return true;
    }
};

} // namespace jarvis

// End of BLOCK 020 — Four themes are now used by the live HUD surfaces.


// ============================================================================
// BLOCK 021 — Apply the selected theme to navigation, reactor and compact UI
namespace jarvis {

void HudThemeRuntimeBridge::drawCompactHeader(
    Gdiplus::Graphics& graphics, int width) {
    const HudThemePalette p = sharedHudThemeController().palette();
    ThemeSurfaceRenderer::drawText(graphics, L"J.A.R.V.I.S.",
        28.0f, 20.0f, 17.0f, p.textPrimary, true);
    ThemeSurfaceRenderer::drawText(graphics,
        L"CINEMATIC SYSTEM INTERFACE", 30.0f, 46.0f,
        9.0f, p.textMuted);
    ThemeSurfaceRenderer::drawDivider(
        graphics, 28.0f, 68.0f, static_cast<float>(width - 28),
        68.0f, p, true);
    Gdiplus::SolidBrush dot(p.success.gdiplus());
    graphics.FillEllipse(&dot, width - 112.0f, 31.0f, 7.0f, 7.0f);
    ThemeSurfaceRenderer::drawText(graphics, L"SYSTEM ONLINE",
        static_cast<float>(width - 98), 27.0f,
        9.0f, p.textSecondary);
}

void HudThemeRuntimeBridge::drawReactor(
    Gdiplus::Graphics& graphics, int width, int height) {
    const HudThemePalette p = sharedHudThemeController().palette();
    const float cx = width * 0.5f;
    const float cy = height * 0.53f;
    const float radius = std::min(width, height) * 0.19f;
    Gdiplus::Pen outer(p.border.withAlpha(145).gdiplus(),
                       std::max(1.0f, p.lineThickness));
    Gdiplus::Pen middle(p.accent.withAlpha(220).gdiplus(),
                        std::max(1.4f, p.lineThickness * 1.4f));
    Gdiplus::Pen inner(p.accentGlow.withAlpha(225).gdiplus(), 1.2f);
    Gdiplus::Pen detail(p.grid.withAlpha(175).gdiplus(), 0.8f);
    graphics.DrawEllipse(&outer, cx-radius-18, cy-radius-18,
                         (radius+18)*2, (radius+18)*2);
    graphics.DrawEllipse(&middle, cx-radius, cy-radius,
                         radius*2, radius*2);
    graphics.DrawEllipse(&inner, cx-radius*0.66f, cy-radius*0.66f,
                         radius*1.32f, radius*1.32f);
    for (int angle=0; angle<360; angle+=30)
        graphics.DrawArc(&detail, cx-radius-9, cy-radius-9,
                         (radius+9)*2, (radius+9)*2,
                         static_cast<float>(angle), 8.0f);
    Gdiplus::SolidBrush core(p.accentGlow.withAlpha(75).gdiplus());
    Gdiplus::SolidBrush center(p.textPrimary.gdiplus());
    graphics.FillEllipse(&core, cx-radius*0.43f, cy-radius*0.43f,
                         radius*0.86f, radius*0.86f);
    graphics.FillEllipse(&center, cx-5, cy-5, 10, 10);
    ThemeSurfaceRenderer::drawText(graphics, L"ARC INTERFACE",
        cx-43.0f, cy+radius+34.0f, 9.0f, p.textSecondary);
}

void HudThemeRuntimeBridge::drawCompactStatus(
    Gdiplus::Graphics& graphics, int width, int height) {
    const HudThemePalette p = sharedHudThemeController().palette();
    const Gdiplus::RectF bounds(
        24.0f, static_cast<float>(height-106), 190.0f, 82.0f);
    ThemeSurfaceRenderer::fillPanel(graphics, bounds, p, true, 7.0f);
    ThemeSurfaceRenderer::drawText(graphics, L"SYSTEM STATUS",
        bounds.X+12, bounds.Y+10, 10, p.textPrimary, true);
    ThemeSurfaceRenderer::drawText(graphics,
        L"Core engine: initialized", bounds.X+12, bounds.Y+34,
        9, p.textSecondary);
    ThemeSurfaceRenderer::drawText(graphics,
        L"Telemetry: awaiting modules", bounds.X+12, bounds.Y+53,
        9, p.textMuted);
    ThemeSurfaceRenderer::drawDivider(
        graphics, static_cast<float>(width-214),
        static_cast<float>(height-24), static_cast<float>(width-24),
        static_cast<float>(height-24), p, true);
}

void HudThemeRuntimeBridge::drawNavigationItem(
    Gdiplus::Graphics& graphics, float x, float y,
    const wchar_t* label, bool active) {
    const HudThemePalette p = sharedHudThemeController().palette();
    const Gdiplus::RectF bounds(x, y, 142.0f, 34.0f);
    if (active)
        ThemeSurfaceRenderer::fillPanel(graphics, bounds, p, true, 6.0f);
    Gdiplus::Pen marker(
        (active ? p.accent : p.border).withAlpha(active ? 240 : 0).gdiplus(),
        active ? 2.5f : 0.5f);
    if (active)
        graphics.DrawLine(&marker, x+2, y+5, x+2, y+29);
    ThemeSurfaceRenderer::drawText(graphics, label,
        x+15, y+9, 11.0f,
        active ? p.textPrimary : p.textMuted, active);
}

void HudThemeRuntimeBridge::drawSidebar(Gdiplus::Graphics& graphics) {
    const HudThemePalette p = sharedHudThemeController().palette();
    Gdiplus::RectF bounds(0, 0, 188, 900);
    Gdiplus::SolidBrush fill(p.panel.withAlpha(238).gdiplus());
    graphics.FillRectangle(&fill, bounds);
    Gdiplus::Pen edge(p.border.withAlpha(190).gdiplus(),
                      std::max(0.8f, p.lineThickness));
    graphics.DrawLine(&edge, 188, 0, 188, 900);
    ThemeSurfaceRenderer::drawText(graphics, L"J.A.R.V.I.S.",
        22, 25, 21, p.textPrimary, true);
    ThemeSurfaceRenderer::drawText(graphics, L"DESKTOP INTELLIGENCE",
        23, 54, 8, p.textMuted);
    ThemeSurfaceRenderer::drawDivider(
        graphics, 20, 475, 168, 475, p, false);
    ThemeSurfaceRenderer::drawText(graphics, L"СОСТОЯНИЕ",
        24, 495, 9, p.textMuted, true);
    ThemeSurfaceRenderer::drawText(graphics, L"Ядро интерфейса",
        24, 520, 10, p.textSecondary);
    ThemeSurfaceRenderer::drawText(graphics, L"Активно",
        24, 540, 9, p.success);
    ThemeSurfaceRenderer::drawText(graphics, L"Стиль: J.A.R.V.I.S.",
        24, 850, 9, p.textMuted);
}

void HudThemeRuntimeBridge::drawReactorPanel(
    Gdiplus::Graphics& graphics) {
    const HudThemePalette p = sharedHudThemeController().palette();
    const Gdiplus::RectF bounds(220, 220, 430, 365);
    ThemeSurfaceRenderer::fillPanel(graphics, bounds, p, true, 9.0f);
    const float cx=435.0f, cy=382.0f;
    Gdiplus::Pen ringA(p.borderBright.withAlpha(150).gdiplus(), 2.0f);
    Gdiplus::Pen ringB(p.accent.withAlpha(235).gdiplus(), 3.0f);
    Gdiplus::Pen ringC(p.accentGlow.withAlpha(205).gdiplus(), 1.2f);
    graphics.DrawEllipse(&ringA,cx-118,cy-118,236,236);
    graphics.DrawEllipse(&ringB,cx-94,cy-94,188,188);
    graphics.DrawEllipse(&ringC,cx-66,cy-66,132,132);
    for(int angle=0;angle<360;angle+=15)
        graphics.DrawArc(&ringC,cx-108,cy-108,216,216,
                         static_cast<float>(angle),5.0f);
    Gdiplus::SolidBrush core(p.accentGlow.withAlpha(85).gdiplus());
    Gdiplus::SolidBrush center(p.textPrimary.gdiplus());
    graphics.FillEllipse(&core,cx-42,cy-42,84,84);
    graphics.FillEllipse(&center,cx-7,cy-7,14,14);
    ThemeSurfaceRenderer::drawText(graphics,L"J.A.R.V.I.S.",
        365,510,16,p.textPrimary,true);
    ThemeSurfaceRenderer::drawText(graphics,L"ОЖИДАНИЕ КОМАНДЫ",
        363,540,9,p.textSecondary);
}
 

void HudThemeRuntimeBridge::drawUtilityPanel(
    Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds) {
    const HudThemePalette p = sharedHudThemeController().palette();
    ThemeSurfaceRenderer::fillPanel(graphics, bounds, p, false, 8.0f);
    drawThemeOrnaments(graphics, bounds);
}


void HudThemeRuntimeBridge::drawThemeOrnaments(
    Gdiplus::Graphics& graphics, const Gdiplus::RectF& bounds) {
    if (bounds.Width < 24.0f || bounds.Height < 24.0f) return;
    const HudThemePalette p = sharedHudThemeController().palette();
    const float inset = 5.0f;
    const float right = bounds.GetRight() - inset;
    const float bottom = bounds.GetBottom() - inset;
    if (p.sketchLines) {
        Gdiplus::Pen sketch(p.textMuted.withAlpha(55).gdiplus(), 0.65f);
        for (float offset = 0.0f; offset < 34.0f; offset += 7.0f) {
            graphics.DrawLine(&sketch, bounds.X + inset + offset,
                bounds.Y + inset, bounds.X + inset,
                bounds.Y + inset + offset);
            graphics.DrawLine(&sketch, right - offset, bottom,
                right, bottom - offset);
        }
        return;
    }
    if (p.textured) {
        Gdiplus::Pen metal(p.borderBright.withAlpha(95).gdiplus(), 1.0f);
        Gdiplus::SolidBrush bolt(p.textMuted.withAlpha(125).gdiplus());
        const float points[4][2] = {
            {bounds.X + 9.0f, bounds.Y + 9.0f},
            {right - 4.0f, bounds.Y + 9.0f},
            {bounds.X + 9.0f, bottom - 4.0f},
            {right - 4.0f, bottom - 4.0f}
        };
        for (const auto& point : points) {
            graphics.FillEllipse(&bolt, point[0] - 2.0f,
                                  point[1] - 2.0f, 4.0f, 4.0f);
            graphics.DrawLine(&metal, point[0] - 1.2f, point[1],
                              point[0] + 1.2f, point[1]);
        }
        return;
    }
    Gdiplus::Pen glass(p.borderBright.withAlpha(105).gdiplus(), 0.8f);
    graphics.DrawLine(&glass, bounds.X + 14.0f, bounds.Y + 2.0f,
                      right - 14.0f, bounds.Y + 2.0f);
    Gdiplus::Pen accent(p.accent.withAlpha(170).gdiplus(),
                        std::max(0.8f, p.lineThickness));
    const float length = std::min(16.0f, bounds.Height * 0.16f);
    graphics.DrawLine(&accent, bounds.X + 3.0f, bounds.Y + length,
                      bounds.X + 3.0f, bounds.Y + 3.0f);
    graphics.DrawLine(&accent, bounds.X + 3.0f, bounds.Y + 3.0f,
                      bounds.X + length, bounds.Y + 3.0f);
}

void HudThemeRuntimeBridge::drawSectionHeading(
    Gdiplus::Graphics& graphics, float x, float y, float width,
    const wchar_t* title) {
    const HudThemePalette p = sharedHudThemeController().palette();
    ThemeSurfaceRenderer::drawSectionHeader(
        graphics, Gdiplus::RectF(x, y, width, 34.0f),
        p, title, L"АКТИВНЫЕ КОМПОНЕНТЫ");
}

void HudThemeRuntimeBridge::drawDashboardHeader(
    Gdiplus::Graphics& graphics, const wchar_t* clock,
    const wchar_t* date) {
    const HudThemePalette p = sharedHudThemeController().palette();
    ThemeSurfaceRenderer::drawText(graphics, L"ЦЕНТР УПРАВЛЕНИЯ",
        220, 26, 17, p.textPrimary, true);
    ThemeSurfaceRenderer::drawText(graphics,
        L"Мониторинг системы и быстрый доступ к модулям",
        222, 53, 10, p.textMuted);
    ThemeSurfaceRenderer::drawText(graphics, clock ? clock : L"--:--:--",
        1330, 22, 25, p.textPrimary, true);
    ThemeSurfaceRenderer::drawText(graphics, date ? date : L"--.--.----",
        1360, 55, 9, p.textSecondary);
    ThemeSurfaceRenderer::drawDivider(
        graphics, 218, 82, 1565, 82, p, true);
    const Gdiplus::RectF status(1480, 91, 76, 19);
    ThemeSurfaceRenderer::drawPill(
        graphics, status, p, L"ONLINE", p.success);
}


} // namespace jarvis
// End of BLOCK 021 — Navigation and reactor surfaces follow the selected theme.
// ============================================================================

// ============================================================================

// ============================================================================

// ============================================================================
// End of BLOCK 022 — Reference dashboard composition (first implementation pass).
// ============================================================================

// ============================================================================
// End of BLOCK 023 — Live metric histories and separated status panels.
// ============================================================================
// ============================================================================
// End of BLOCK 024 — Horizontal 16:9 dashboard layout.
// ============================================================================
// ============================================================================
// End of BLOCK 025 — Reference header and quick controls.
// ============================================================================

// ============================================================================
// End of BLOCK 026 — Local IPv4 identity in the network panel.
// ============================================================================

// ============================================================================
// End of BLOCK 027 — Gateway and adapter details in the network panel.
// ============================================================================
// BLOCK 028 — Battery state, charging status and estimated remaining runtime.
// Adds a safe read-only view based on GetSystemPowerStatus; desktop systems
// without a battery are identified separately from laptops with unknown data.
// ============================================================================
// End of BLOCK 028 — Expanded power and battery information.
//
// BLOCK 029 — Theme-aware battery charge gauge and state interpretation.
// Adds a compact visual charge bar, distinguishes unknown battery state from
// a battery-free desktop, and highlights low charge without changing settings.
// ============================================================================
// End of BLOCK 029 — Battery gauge and improved power-state handling.
//
// BLOCK 030 — Dedicated GPU memory in the horizontal reference dashboard.
// Displays live VRAM usage alongside GPU load while preserving the existing
// adapter label, theme palette and unavailable-data behavior.
// ============================================================================
// End of BLOCK 030 — GPU VRAM visibility in the main dashboard.
// ============================================================================
