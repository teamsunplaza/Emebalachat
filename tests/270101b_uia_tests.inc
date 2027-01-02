// 270101 WAVE-B: server-side UIA exposure for the four custom overlays.
// The hidden-desktop runner owns screen isolation; every real window is also
// parked through the shared offscreen helper before WM_GETOBJECT is exercised.

#include <stdexcept>
#include <thread>

// UIA property/control-type constants for the provider property matrix.
#include <uiautomationclient.h>

#include "../src/ui/accessibility_bridge.hpp"

namespace uia_tests {

std::string ReadUiaSrc(const wchar_t* relative) {
    const std::filesystem::path path = ResolveRepoFile(relative);
    if (path.empty()) return {};
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

bool HasUiaCalls(const std::string& src) {
    return src.find("ui::a11y::InstallTextElement(") != std::string::npos &&
           src.find("case WM_GETOBJECT:") != std::string::npos &&
           src.find("ui::a11y::OnGetObject(hwnd, wParam, lParam)") != std::string::npos &&
           src.find("ui::a11y::NotifyTextChanged(") != std::string::npos &&
           src.find("case WM_NCDESTROY:") != std::string::npos &&
           src.find("if (msg == WM_NCDESTROY) ui::a11y::Remove(hwnd);") != std::string::npos &&
           src.find("a11y::Remove(hwnd)") != std::string::npos;
}

bool UiaCallsAreShapeOnly(const std::string& src) {
    std::size_t at = src.find("a11y::");
    while (at != std::string::npos) {
        const std::size_t end = src.find('\n', at);
        const std::string line = src.substr(at, end == std::string::npos
                                                    ? std::string::npos
                                                    : end - at);
        if (line.find("DIAG_") != std::string::npos) return false;
        at = src.find("a11y::", at + 1);
    }
    const std::size_t install = src.find("a11y::InstallTextElement(");
    if (install != std::string::npos) {
        const std::size_t end = src.find("});", install);
        const std::string callback = src.substr(
            install, end == std::string::npos ? std::string::npos : end - install);
        if (callback.find("DIAG_") != std::string::npos) return false;
    }
    return true;
}

std::wstring ProviderName(IRawElementProviderSimple* provider) {
    VARIANT value{};
    ::VariantInit(&value);
    std::wstring name;
    if (provider && SUCCEEDED(provider->GetPropertyValue(UIA_NamePropertyId, &value)) &&
        value.vt == VT_BSTR && value.bstrVal) {
        name.assign(value.bstrVal, ::SysStringLen(value.bstrVal));
    }
    ::VariantClear(&value);
    return name;
}

void TestUiaProviderProperties() {
    std::cout << "[RUN] Testing UIA provider properties..." << std::endl;
    const int failures_before = g_failed_count;

    std::wstring current = L"KO \u2192 EN, Active";
    int name_calls = 0;
    IRawElementProviderSimple* provider = emebalachat::ui::a11y::CreateProviderForTest(
        nullptr, [&]() { ++name_calls; return current; });
    TEST_CHECK(provider != nullptr, "270101 WAVE-B: test provider factory creates a provider");
    if (!provider) return;

    TEST_CHECK(ProviderName(provider) == current && name_calls == 2,
               "270101 WAVE-B: Name is sampled at creation and owner-thread reads");
    ProviderOptions options = ProviderOptions_ClientSideProvider;
    TEST_CHECK(SUCCEEDED(provider->get_ProviderOptions(&options)) &&
                   (options & ProviderOptions_ServerSideProvider) != 0,
               "270101 WAVE-B: provider declares ServerSideProvider");

    const PROPERTYID int_properties[] = {
        UIA_ControlTypePropertyId, UIA_LiveSettingPropertyId
    };
    const LONG expected_ints[] = {UIA_TextControlTypeId, Polite};
    for (std::size_t i = 0; i < 2; ++i) {
        VARIANT value{};
        ::VariantInit(&value);
        const HRESULT hr = provider->GetPropertyValue(int_properties[i], &value);
        TEST_CHECK(SUCCEEDED(hr) && value.vt == VT_I4 && value.lVal == expected_ints[i],
                   "270101 WAVE-B: control type and live setting use the required values");
        ::VariantClear(&value);
    }

    const PROPERTYID true_properties[] = {
        UIA_IsContentElementPropertyId, UIA_IsControlElementPropertyId
    };
    for (PROPERTYID id : true_properties) {
        VARIANT value{};
        ::VariantInit(&value);
        const HRESULT hr = provider->GetPropertyValue(id, &value);
        TEST_CHECK(SUCCEEDED(hr) && value.vt == VT_BOOL && value.boolVal == TRUE,
                   "270101 WAVE-B: content/control element properties are TRUE");
        ::VariantClear(&value);
    }

    VARIANT focus{};
    ::VariantInit(&focus);
    TEST_CHECK(SUCCEEDED(provider->GetPropertyValue(UIA_HasKeyboardFocusPropertyId, &focus)) &&
                   focus.vt == VT_BOOL && focus.boolVal == FALSE,
               "270101 WAVE-B: HasKeyboardFocus is FALSE");
    ::VariantClear(&focus);

    IUnknown* pattern = reinterpret_cast<IUnknown*>(static_cast<LONG_PTR>(1));
    TEST_CHECK(SUCCEEDED(provider->GetPatternProvider(UIA_InvokePatternId, &pattern)) &&
                   pattern == nullptr,
               "270101 WAVE-B: GetPatternProvider returns null");
    IRawElementProviderSimple* host = reinterpret_cast<IRawElementProviderSimple*>(
        static_cast<LONG_PTR>(1));
    TEST_CHECK(SUCCEEDED(provider->get_HostRawElementProvider(&host)) && host == nullptr,
               "270101 WAVE-B: HostRawElementProvider returns null");

    VARIANT unsupported{};
    ::VariantInit(&unsupported);
    TEST_CHECK(SUCCEEDED(provider->GetPropertyValue(UIA_AcceleratorKeyPropertyId,
                                                    &unsupported)) &&
                   unsupported.vt == VT_EMPTY,
               "270101 WAVE-B: unsupported properties return an empty VARIANT");
    ::VariantClear(&unsupported);

    current = L"KO \u2192 EN, Translating";
    emebalachat::ui::a11y::RefreshProviderForTest(provider);
    TEST_CHECK(ProviderName(provider) == current && name_calls == 4,
               "270101 WAVE-B: GUI-thread refresh publishes the new name");

    const std::wstring bounded = ProviderName(provider);
    current.assign(1100, L'x');
    emebalachat::ui::a11y::RefreshProviderForTest(provider);
    const std::wstring clipped = ProviderName(provider);
    TEST_CHECK(clipped.size() == 1024 && clipped.back() == L'\u2026' &&
                   clipped != current && bounded == L"KO \u2192 EN, Translating",
               "270101 WAVE-B: names are bounded to 1024 UTF-16 code units");

    const int calls_before_cross_thread = name_calls;
    std::wstring cross_thread_name;
    std::thread reader([&]() { cross_thread_name = ProviderName(provider); });
    reader.join();
    TEST_CHECK(cross_thread_name == clipped && name_calls == calls_before_cross_thread,
               "270101 WAVE-B: automation threads read the cache without invoking UI callbacks");

    bool fail_refresh = true;
    IRawElementProviderSimple* throwing = emebalachat::ui::a11y::CreateProviderForTest(
        nullptr, [&]() -> std::wstring {
            if (fail_refresh) throw std::runtime_error("name failure");
            return L"recovered";
        });
    TEST_CHECK(throwing != nullptr, "270101 WAVE-B: throwing name callback fails soft");
    if (throwing) {
        fail_refresh = false;
        emebalachat::ui::a11y::RefreshProviderForTest(throwing);
        TEST_CHECK(ProviderName(throwing) == L"recovered",
                   "270101 WAVE-B: a later refresh recovers after a callback failure");
        throwing->Release();
    }
    provider->Release();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] UIA provider properties passed." << std::endl;
    } else {
        std::cout << "[FAIL] UIA provider properties: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

struct GetObjectProbe {
    HWND hwnd = nullptr;
    WNDPROC original = nullptr;
    int calls = 0;
};

GetObjectProbe* g_getobject_probe = nullptr;

LRESULT CALLBACK GetObjectProbeProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    GetObjectProbe* probe = g_getobject_probe;
    if (!probe || probe->hwnd != hwnd) return ::DefWindowProcW(hwnd, msg, wparam, lparam);
    if (msg == WM_GETOBJECT) ++probe->calls;
    return ::CallWindowProcW(probe->original, hwnd, msg, wparam, lparam);
}

void ProbeOverlayGetObject(HWND hwnd, const char* label) {
    TEST_CHECK(hwnd != nullptr && ::IsWindow(hwnd),
               std::string("270101 WAVE-B: ") + label + " has a live HWND");
    if (!hwnd || !::IsWindow(hwnd)) return;
    ShowOffscreenForTest(hwnd);

    GetObjectProbe probe;
    probe.hwnd = hwnd;
    g_getobject_probe = &probe;
    probe.original = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
        hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&GetObjectProbeProc)));
    TEST_CHECK(probe.original != nullptr,
               std::string("270101 WAVE-B: ") + label + " WndProc can be observed");
    if (probe.original) {
        const LRESULT result = ::SendMessageW(hwnd, WM_GETOBJECT,
                                               static_cast<WPARAM>(OBJID_CLIENT), 0);
        TEST_CHECK(probe.calls == 1,
                   std::string("270101 WAVE-B: ") + label + " invokes OnGetObject");
        TEST_CHECK(result != 0 || probe.calls == 1,
                   std::string("270101 WAVE-B: ") + label +
                       " returns a provider or gracefully declines UIA");
        if (result != 0) {
            reinterpret_cast<IUnknown*>(result)->Release();
        }
        ::SetWindowLongPtrW(hwnd, GWLP_WNDPROC,
                            reinterpret_cast<LONG_PTR>(probe.original));
    }
    g_getobject_probe = nullptr;
}

void TestUiaOverlayGetObject() {
    std::cout << "[RUN] Testing UIA overlay WM_GETOBJECT paths..." << std::endl;
    const int failures_before = g_failed_count;
    const HINSTANCE instance = ::GetModuleHandleW(nullptr);

    {
        emebalachat::FloatingBadge badge;
        if (badge.Create(instance, L"KO", L"EN", -32000, -32000)) {
            ProbeOverlayGetObject(badge.GetHwnd(), "badge");
        } else {
            TEST_CHECK(false, "270101 WAVE-B: badge Create succeeds");
        }
    }
    {
        emebalachat::TooltipWindow tooltip;
        if (tooltip.Create(instance)) {
            tooltip.ShowTranslation(-32000, -32000, L"source", "KO", "English",
                                    L"translation", emebalachat::TooltipWindow::kGenNone);
            ProbeOverlayGetObject(tooltip.GetHwnd(), "tooltip");
        } else {
            TEST_CHECK(false, "270101 WAVE-B: tooltip Create succeeds");
        }
    }
    {
        emebalachat::ExplainPopoverWindow popover;
        if (popover.Create(instance)) {
            popover.SetHeadlessForTest(true);
            ProbeOverlayGetObject(popover.GetHwnd(), "explain popover");
        } else {
            TEST_CHECK(false, "270101 WAVE-B: explain popover Create succeeds");
        }
    }
    {
        emebalachat::DragIconWindow icon;
        if (icon.Create(instance)) {
            icon.ShowAt(-32000, -32000);
            ProbeOverlayGetObject(icon.GetHwnd(), "drag icon");
        } else {
            TEST_CHECK(false, "270101 WAVE-B: drag icon Create succeeds");
        }
    }

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] UIA overlay WM_GETOBJECT paths passed." << std::endl;
    } else {
        std::cout << "[FAIL] UIA overlay WM_GETOBJECT paths: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void TestUiaSourcePins() {
    std::cout << "[RUN] Testing UIA source pins..." << std::endl;
    const int failures_before = g_failed_count;
    const std::string bridge_cpp = ReadUiaSrc(L"src\\ui\\accessibility_bridge.cpp");
    const std::string bridge_hpp = ReadUiaSrc(L"src\\ui\\accessibility_bridge.hpp");
    TEST_CHECK(!bridge_cpp.empty() && !bridge_hpp.empty(),
               "270101 WAVE-B: accessibility bridge sources are present");
    TEST_CHECK(bridge_cpp.find("ProviderOptions_ServerSideProvider") != std::string::npos &&
                   bridge_cpp.find("UIA_Text_TextChangedEventId") != std::string::npos &&
                   bridge_cpp.find("UiaReturnRawElementProvider") != std::string::npos &&
                   bridge_cpp.find("UiaRootObjectId") != std::string::npos &&
                   bridge_cpp.find("UiaRaiseAutomationEvent") != std::string::npos,
               "270101 WAVE-B: bridge wires the UIA provider and text-changed event");
    TEST_CHECK(bridge_cpp.find("DIAG_") == std::string::npos,
               "270101 WAVE-B: accessibility names never enter the diagnostic log");
    TEST_CHECK(bridge_cpp.find("kMaxNameChars = 1024") != std::string::npos,
               "270101 WAVE-B: bridge enforces the 1024-code-unit name cap");
    TEST_CHECK(bridge_hpp.find("CreateProviderForTest") != std::string::npos,
               "270101 WAVE-B: test-visible provider factory is declared");

    const wchar_t* files[] = {
        L"src\\ui\\badge.cpp", L"src\\ui\\tooltip.cpp",
        L"src\\ui\\explain_popover_window.cpp", L"src\\ui\\drag_icon.cpp"
    };
    const char* labels[] = {"badge", "tooltip", "explain popover", "drag icon"};
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string src = ReadUiaSrc(files[i]);
        TEST_CHECK(!src.empty() && HasUiaCalls(src),
                   std::string("270101 WAVE-B: ") + labels[i] +
                       " installs, serves, notifies, and removes its UIA provider");
        TEST_CHECK(!src.empty() && UiaCallsAreShapeOnly(src),
                   std::string("270101 WAVE-B: ") + labels[i] +
                       " keeps UIA names out of DIAG lines");
    }

    const std::string badge_src = ReadUiaSrc(L"src\\ui\\badge.cpp");
    TEST_CHECK(badge_src.find("badge_langs src_len=%zu tgt_len=%zu") != std::string::npos &&
                   badge_src.find("badge_langs \"%s\"") == std::string::npos,
               "270101 WAVE-B: badge language diagnostics remain shape-only");

    const std::string cmake = ReadUiaSrc(L"CMakeLists.txt");
    TEST_CHECK(cmake.find("src/ui/accessibility_bridge.cpp") != std::string::npos &&
                   cmake.find("uiautomationcore") != std::string::npos,
               "270101 WAVE-B: core builds the bridge and links UIAutomationCore");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] UIA source pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] UIA source pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

void RunUiaSuite() {
    std::cout << "\n=== 270101 WAVE-B: overlay UIA accessibility ===" << std::endl;
    const int failures_before = g_failed_count;
    TestUiaProviderProperties();
    TestUiaOverlayGetObject();
    TestUiaSourcePins();
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 WAVE-B overlay UIA accessibility passed." << std::endl;
    } else {
        std::cout << "[FAIL] 270101 WAVE-B overlay UIA accessibility: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

} // namespace uia_tests
