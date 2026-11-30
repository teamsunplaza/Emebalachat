#include "dpi.hpp"
#include "diag_logger.hpp"

// The newer DPI exports (SetProcessDpiAwarenessContext, GetDpiForWindow,
// shcore GetDpiForMonitor/SetProcessDpiAwareness) are resolved through
// GetProcAddress at runtime so the binary still loads on older Windows 10
// builds (boring-technology stability rule); local declarations below avoid
// SDK-header include-order dependencies.
#include <windows.h>
#include <mutex>
#include <unordered_map>

// DPI_AWARENESS_CONTEXT / shcore prototypes we need at compile time without
// forcing <shcore.h> include-order dependencies on every TU.
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
typedef HANDLE DPI_AWARENESS_CONTEXT;
#define DPI_AWARENESS_CONTEXT_UNAWARE ((DPI_AWARENESS_CONTEXT)-1)
#define DPI_AWARENESS_CONTEXT_SYSTEM_AWARE ((DPI_AWARENESS_CONTEXT)-2)
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE ((DPI_AWARENESS_CONTEXT)-3)
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)-4)
#endif

// MDT_EFFECTIVE_DPI == 0 from knownfolders.h/shcore.h; declaring the enum
// locally avoids the include chain (the values are ABI-fixed by Microsoft).
enum monitor_dpi_type_local { MDT_EFFECTIVE_DPI_LOCAL = 0 };

namespace emebalachat {
namespace ui {

// 261129_0200 debug-fix test seam (see WindowDpi): per-window DPI override,
// set/cleared only by test suites around a synthetic WM_DPICHANGED. Empty in
// production, so WindowDpi is unchanged for every live path.
namespace {
std::mutex g_dpi_override_mu;
std::unordered_map<HWND, UINT> g_dpi_overrides;

const UINT* WindowDpiOverride(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_dpi_override_mu);
    const auto it = g_dpi_overrides.find(hwnd);
    return it == g_dpi_overrides.end() ? nullptr : &it->second;
}
}  // namespace

void SetWindowDpiOverrideForTesting(HWND hwnd, UINT dpi) {
    std::lock_guard<std::mutex> lock(g_dpi_override_mu);
    g_dpi_overrides[hwnd] = dpi;
}

void ClearWindowDpiOverrideForTesting(HWND hwnd) {
    std::lock_guard<std::mutex> lock(g_dpi_override_mu);
    g_dpi_overrides.erase(hwnd);
}

namespace {

// GetDpiForMonitor(HMONITOR, MONITOR_DPI_TYPE, UINT*, UINT*) via shcore.
typedef HRESULT(WINAPI* GetDpiForMonitorFn)(HMONITOR, int, UINT*, UINT*);

GetDpiForMonitorFn ResolveGetDpiForMonitor() {
    static GetDpiForMonitorFn fn = []() -> GetDpiForMonitorFn {
        HMODULE shcore = ::LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!shcore) {
            return nullptr;
        }
        return reinterpret_cast<GetDpiForMonitorFn>(
            ::GetProcAddress(shcore, "GetDpiForMonitor"));
    }();
    return fn;
}

// 261029_0001 U-I (R1-21): EnumDisplayMonitors callback state. One work area
// per attached monitor, plus the index of the one flagged
// MONITORINFOF_PRIMARY (the fallback target when a stranded window is
// equidistant from several displays).
struct MonitorCollectContext {
    std::vector<RECT>* areas;
    size_t* primary_index;
};

BOOL CALLBACK CollectMonitorWorkAreaProc(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* ctx = reinterpret_cast<MonitorCollectContext*>(lp);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(MONITORINFO);
    if (!::GetMonitorInfoW(hmon, &mi)) {
        return TRUE; // enumerated but not queryable: skip this display
    }
    if ((mi.dwFlags & MONITORINFOF_PRIMARY) && ctx->primary_index &&
        *ctx->primary_index == kNoWorkArea) {
        *ctx->primary_index = ctx->areas->size();
    }
    ctx->areas->push_back(mi.rcWork);
    return TRUE;
}

} // namespace

bool EnsurePerMonitorV2ProcessDpiAwareness() {
    // 1. Win10 1703+: user32!SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)
    typedef BOOL(WINAPI* SetCtxFn)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    auto set_ctx = user32
        ? reinterpret_cast<SetCtxFn>(::GetProcAddress(user32, "SetProcessDpiAwarenessContext"))
        : nullptr;
    if (set_ctx && set_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        return true;
    }
    // A previous awareness call (or a manifest) may already have locked the
    // process context: ERROR_ACCESS_DENIED (5) means "awareness already set".
    // Trust GetProcessDpiAwareness below to judge the effective state.

    // 2. Win8.1+: shcore!SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE=2)
    HMODULE shcore = ::LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (shcore) {
        typedef HRESULT(WINAPI* SetAwareFn)(int);
        auto set_aware = reinterpret_cast<SetAwareFn>(::GetProcAddress(shcore, "SetProcessDpiAwareness"));
        if (set_aware) {
            // S_OK(0)=success, S_FALSE(1)=already set, E_ACCESSDENIED=locked.
            const HRESULT hr = set_aware(2 /*PROCESS_PER_MONITOR_DPI_AWARE*/);
            if (SUCCEEDED(hr)) {
                return true;
            }
        }
    }

    // 3. Legacy fallback: system-DPI-aware. Better than unaware, still not PM.
    typedef BOOL(WINAPI* GetProcAwareFn)(HANDLE, int*);
    auto get_aware = shcore
        ? reinterpret_cast<GetProcAwareFn>(::GetProcAddress(shcore, "GetProcessDpiAwareness"))
        : nullptr;
    if (get_aware) {
        int awareness = 0;
        // 0=unaware,1=system,2=per-monitor(V1),3=per-monitorV2(undocumented)
        if (SUCCEEDED(get_aware(nullptr, &awareness)) && awareness >= 1) {
            DIAG_F("UI/DPI/001: awareness locked at pre-set value %d (manifest or earlier call)\n",
                    awareness);
            return awareness >= 2;
        }
    }
    ::SetProcessDPIAware();
    DIAG_F("UI/DPI/002: per-monitor awareness unavailable; degraded to system-aware\n");
    return false;
}

UINT MonitorDpiAtPoint(POINT pt) {
    HMONITOR hMon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (hMon) {
        if (GetDpiForMonitorFn fn = ResolveGetDpiForMonitor()) {
            UINT dpi_x = 0, dpi_y = 0;
            if (SUCCEEDED(fn(hMon, MDT_EFFECTIVE_DPI_LOCAL, &dpi_x, &dpi_y)) && dpi_x >= 96) {
                return dpi_x;
            }
        }
        // Pre-shcore fallback: CreateDC on the monitor's device name gives that
        // monitor's own device DC (per-monitor LOGPIXELS). GetDC cannot take an
        // HMONITOR (that was the bug class this sweep is meant to catch).
        MONITORINFOEXW mie = {};
        mie.cbSize = sizeof(MONITORINFOEXW);
        if (::GetMonitorInfoW(hMon, &mie)) {
            if (HDC hdc = ::CreateDCW(L"DISPLAY", mie.szDevice, nullptr, nullptr)) {
                const INT logpx = ::GetDeviceCaps(hdc, LOGPIXELSX);
                ::DeleteDC(hdc);
                if (logpx >= 96) {
                    return static_cast<UINT>(logpx);
                }
            }
        }
    }
    if (HDC hdc = ::GetDC(nullptr)) {
        const INT logpx = ::GetDeviceCaps(hdc, LOGPIXELSX);
        ::ReleaseDC(nullptr, hdc);
        if (logpx >= 96) {
            return static_cast<UINT>(logpx);
        }
    }
    return kDpiBase;
}

UINT WindowDpi(HWND hwnd) {
    if (!hwnd) {
        return kDpiBase;
    }
    // 261129_0200 debug-fix test seam: a per-window DPI override so a suite
    // can drive the REAL WM_DPICHANGED re-measure path (RestyleHub relayout)
    // headlessly, where no 144-DPI monitor exists. Empty in production; the
    // tests set it in a scoped guard around the synthetic WM_DPICHANGED.
    if (const UINT* override = WindowDpiOverride(hwnd)) {
        return *override;
    }
    typedef UINT(WINAPI* GetDpiForWindowFn)(HWND);
    static GetDpiForWindowFn fn = [] {
        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        return user32 ? reinterpret_cast<GetDpiForWindowFn>(::GetProcAddress(user32, "GetDpiForWindow"))
                      : nullptr;
    }();
    if (fn) {
        const UINT dpi = fn(hwnd);
        if (dpi >= 96) {
            return dpi;
        }
    }
    RECT r = {};
    if (::GetWindowRect(hwnd, &r)) {
        POINT center = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
        return MonitorDpiAtPoint(center);
    }
    return kDpiBase;
}

std::vector<RECT> MonitorWorkAreas(size_t* primary_index) {
    std::vector<RECT> areas;
    size_t primary = kNoWorkArea;
    MonitorCollectContext ctx{ &areas, &primary };
    ::EnumDisplayMonitors(nullptr, nullptr, CollectMonitorWorkAreaProc,
                          reinterpret_cast<LPARAM>(&ctx));
    if (primary_index) {
        *primary_index = primary;
    }
    return areas;
}

} // namespace ui
} // namespace emebalachat
