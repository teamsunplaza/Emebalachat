#pragma once

// ---------------------------------------------------------------------------
// telemetry_consent_dialog (261226_0001 Wave 4a Unit G, T4a telemetry,
// blueprint §4.5 + decisions.md 2026-12-26 D1)
//
// The one-time NEUTRAL consent modal (Model C, locked):
//   * equal-weight buttons: [Don't Share] (left, DEFAULT FOCUS) and
//     [Share Anonymous Stats] (right);
//   * dismissing via X / Esc / Don't Share returns Declined (never re-asks);
//   * the live JSON preview button fills an inline read-only field with the
//     EXACT output of the same BuildTelemetryPayload() the sender uses (the
//     caller supplies the provider, which is CollectTelemetryPayloadInput ->
//     BuildTelemetryPayload);
//   * links: preview, source on GitHub, privacy policy (compile-time URLs);
//   * PIPA/GDPR disclosure line + fine print (Cloudflare processor, 3-month
//     retention, Analytics Engine event timestamp honesty, no IP/UA/ID hash).
//
// Also hosts the standalone "Exact JSON to be sent" preview dialog shared by
// the Hub Tab 4 Preview button.
// ---------------------------------------------------------------------------

#include <windows.h>

#include <functional>
#include <string>

namespace emebalachat {

class TemplateBuilder;

enum class TelemetryConsentChoice { Declined, Granted };

// In-dialog control ids (unique inside THIS dialog only).
inline constexpr WORD kIdTelemetryConsentBody = 4960;
inline constexpr WORD kIdTelemetryConsentPreview = 4961;
inline constexpr WORD kIdTelemetryConsentSource = 4962;
inline constexpr WORD kIdTelemetryConsentPrivacy = 4963;
inline constexpr WORD kIdTelemetryConsentJson = 4964;
inline constexpr WORD kIdTelemetryConsentLegal = 4965;
inline constexpr WORD kIdTelemetryConsentFinePrint = 4966;
// IDCANCEL = [Don't Share] (BS_DEFPUSHBUTTON), IDOK = [Share Anonymous Stats].

// 9 template items: body edit, 3 link buttons, inline JSON edit (hidden
// until Preview is clicked), legal static, fine-print static, 2 buttons.
inline constexpr WORD kTelemetryConsentItemCount = 9;
void BuildTelemetryConsentTemplate(TemplateBuilder& tb);

// Modal one-time consent dialog (nested DialogBoxIndirectParamW loop on the
// GUI thread). Returns Granted ONLY when the user clicked Share; X, Esc and
// Don't Share return Declined. A creation failure returns Declined (fail
// closed: nothing is sent).
TelemetryConsentChoice ShowTelemetryConsentDialog(
    HWND parent, std::function<std::string()> payload_preview);

// The "Exact JSON to be sent" preview dialog (one read-only multiline edit +
// Close). Shared by the modal and the Hub Tab 4 Preview button.
inline constexpr WORD kTelemetryPreviewItemCount = 2;
inline constexpr WORD kIdTelemetryPreviewJson = 4970;
inline constexpr WORD kIdTelemetryPreviewClose = 4971;
void BuildTelemetryPreviewTemplate(TemplateBuilder& tb);
void ShowTelemetryPreviewDialog(HWND parent, const std::string& json);

// ---- headless test seams (hidden windows, zero screen intrusion) -----------

HWND CreateTelemetryConsentDialogForTest(std::function<std::string()> payload_preview);
void CloseTelemetryConsentDialogForTest();
bool ClickTelemetryConsentPreviewForTest(HWND dlg);
std::wstring ReadTelemetryConsentJsonForTest(HWND dlg);
HWND CreateTelemetryPreviewDialogForTest(const std::string& json);
void CloseTelemetryPreviewDialogForTest();

} // namespace emebalachat
