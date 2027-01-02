#include "accessibility_bridge.hpp"

#include <uiautomationclient.h>
#include <uiautomationcoreapi.h>

#include <atomic>
#include <map>
#include <mutex>
#include <new>
#include <utility>

namespace emebalachat::ui::a11y {
namespace {

constexpr std::size_t kMaxNameChars = 1024;

std::wstring BoundedName(const std::wstring& name) {
    if (name.size() <= kMaxNameChars) return name;
    std::wstring bounded = name.substr(0, kMaxNameChars - 1);
    if (!bounded.empty() && bounded.back() >= 0xD800 && bounded.back() <= 0xDBFF) {
        bounded.pop_back();
    }
    bounded.push_back(L'\u2026');
    return bounded;
}

class TextElementProvider final : public IRawElementProviderSimple {
public:
    explicit TextElementProvider(NameProvider name) : name_provider_(std::move(name)) {
        Refresh();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IRawElementProviderSimple)) {
            AddRef();
            *object = static_cast<IRawElementProviderSimple*>(this);
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ref_count_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* options) override {
        if (!options) return E_INVALIDARG;
        *options = ProviderOptions_ServerSideProvider;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown** pattern) override {
        if (!pattern) return E_INVALIDARG;
        *pattern = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property_id,
                                               VARIANT* value) override {
        if (!value) return E_INVALIDARG;
        ::VariantInit(value);
        switch (property_id) {
            case UIA_NamePropertyId: {
                BSTR name = nullptr;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (::GetCurrentThreadId() == owner_thread_id_) RefreshLocked();
                    name = ::SysAllocStringLen(name_.c_str(), static_cast<UINT>(name_.size()));
                }
                if (!name) return E_OUTOFMEMORY;
                value->vt = VT_BSTR;
                value->bstrVal = name;
                return S_OK;
            }
            case UIA_ControlTypePropertyId:
                value->vt = VT_I4;
                value->lVal = UIA_TextControlTypeId;
                return S_OK;
            case UIA_IsContentElementPropertyId:
            case UIA_IsControlElementPropertyId:
                value->vt = VT_BOOL;
                value->boolVal = TRUE;
                return S_OK;
            case UIA_HasKeyboardFocusPropertyId:
                value->vt = VT_BOOL;
                value->boolVal = FALSE;
                return S_OK;
            case UIA_LiveSettingPropertyId:
                value->vt = VT_I4;
                value->lVal = Polite;
                return S_OK;
            default:
                return S_OK;
        }
    }

    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(
        IRawElementProviderSimple** host) override {
        if (!host) return E_INVALIDARG;
        *host = nullptr;
        return S_OK;
    }

    void Refresh() {
        std::lock_guard<std::mutex> lock(mutex_);
        RefreshLocked();
    }

    void DetachName() {
        std::lock_guard<std::mutex> lock(mutex_);
        name_provider_ = NameProvider{};
        std::wstring{}.swap(name_);
    }

private:
    void RefreshLocked() {
        if (!name_provider_) return;
        try {
            name_ = BoundedName(name_provider_());
        } catch (...) {
            // 270101 WAVE-B: keep the last good accessible name.
        }
    }

    std::atomic<ULONG> ref_count_{1};
    std::mutex mutex_;
    const DWORD owner_thread_id_ = ::GetCurrentThreadId();
    NameProvider name_provider_;
    std::wstring name_;
};

struct ProviderRegistry {
    std::mutex mutex;
    std::map<HWND, TextElementProvider*> providers;

    ~ProviderRegistry() {
        for (auto& entry : providers) entry.second->Release();
    }
};

ProviderRegistry& Registry() {
    static ProviderRegistry registry;
    return registry;
}

TextElementProvider* FindProvider(HWND hwnd) {
    auto& registry = Registry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const auto it = registry.providers.find(hwnd);
    if (it == registry.providers.end()) return nullptr;
    it->second->AddRef();
    return it->second;
}

} // namespace

void InstallTextElement(HWND hwnd, NameProvider name) {
    if (!hwnd || !name) return;
    TextElementProvider* provider = static_cast<TextElementProvider*>(
        CreateProviderForTest(hwnd, std::move(name)));
    if (!provider) return;
    try {
        auto& registry = Registry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        const auto inserted = registry.providers.emplace(hwnd, provider);
        if (!inserted.second) provider->Release();
    } catch (...) {
        provider->Release();
    }
}

LRESULT OnGetObject(HWND hwnd, WPARAM wparam, LPARAM lparam) {
    if (!hwnd) return 0;
    if (LOWORD(wparam) != OBJID_CLIENT &&
        lparam != static_cast<LPARAM>(OBJID_CLIENT) &&
        lparam != static_cast<LPARAM>(UiaRootObjectId)) {
        return ::DefWindowProcW(hwnd, WM_GETOBJECT, wparam, lparam);
    }
    TextElementProvider* provider = FindProvider(hwnd);
    if (!provider) return ::DefWindowProcW(hwnd, WM_GETOBJECT, wparam, lparam);
    const LRESULT result = ::UiaReturnRawElementProvider(hwnd, wparam, lparam, provider);
    provider->Release();
    return result;
}

void NotifyTextChanged(HWND hwnd) {
    TextElementProvider* provider = FindProvider(hwnd);
    if (!provider) return;
    provider->Refresh();
    if (::UiaClientsAreListening()) {
        ::UiaRaiseAutomationEvent(provider, UIA_Text_TextChangedEventId);
    }
    provider->Release();
}

void Remove(HWND hwnd) {
    if (!hwnd) return;
    TextElementProvider* provider = nullptr;
    {
        auto& registry = Registry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        const auto it = registry.providers.find(hwnd);
        if (it == registry.providers.end()) return;
        provider = it->second;
        registry.providers.erase(it);
    }
    provider->DetachName();
    provider->Release();
}

IRawElementProviderSimple* CreateProviderForTest(HWND, NameProvider name) {
    if (!name) return nullptr;
    try {
        return new (std::nothrow) TextElementProvider(std::move(name));
    } catch (...) {
        return nullptr;
    }
}

void RefreshProviderForTest(IRawElementProviderSimple* provider) {
    if (provider) static_cast<TextElementProvider*>(provider)->Refresh();
}

} // namespace emebalachat::ui::a11y
