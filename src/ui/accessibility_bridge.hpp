#pragma once

#include <functional>
#include <string>
#include <windows.h>
#include <uiautomationcore.h>

namespace emebalachat::ui::a11y {

using NameProvider = std::function<std::wstring()>;

// 270101 WAVE-B: call once after the overlay HWND exists. The bridge samples
// name on the overlay's owner thread at install/notify/property-read time and
// serves that cache to automation clients on other threads, so UIA never reads
// overlay-owned mutable state cross-thread.
void InstallTextElement(HWND hwnd, NameProvider name);
LRESULT OnGetObject(HWND hwnd, WPARAM wparam, LPARAM lparam);
void NotifyTextChanged(HWND hwnd);
void Remove(HWND hwnd);

// 270101 WAVE-B: test-visible factory for direct IRawElementProviderSimple
// property checks and explicit cache-refresh/failure tests.
IRawElementProviderSimple* CreateProviderForTest(HWND hwnd, NameProvider name);
void RefreshProviderForTest(IRawElementProviderSimple* provider);

} // namespace emebalachat::ui::a11y
