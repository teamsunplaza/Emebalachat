#include "tray.hpp"
#include "ui/tray_command_model.hpp"
#include "ui/theme.hpp"
#include "ui/window_chrome.hpp" // 261128_0001: native dark tray menu (ordinal 135/136, gated)
#include "../diag_logger.hpp"
#include "asset_loader.hpp"
#include "../config.hpp"
#include "../i18n.hpp"
#include "../unicode_utils.hpp"
#include "language_search_palette.hpp" // 261116_0003 P6: the deferred picker open + ghost predicate
// 261116_0003 P9b-3 U4a: the badge fold composes from the manager dialog's OWN
// public landmarks (kBadgeSupportedPrefix / kBadgeUnsupportedPrefix /
// kBadgeMarkerSeparator / kListBadgeSeparator) so the menu rows and the
// manager list can never drift apart.
#include "user_language_manager_dialog.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>
#include <vector>

namespace emebalachat {

namespace {

enum TrayMenuId : UINT {
    ID_TRAY_STATUS = 2001,
    ID_TRAY_ENGINE_GOOGLE = 2010,
    ID_TRAY_ENGINE_LOCAL = 2011,
    ID_TRAY_ENGINE_OPENAI = 2012,
    ID_TRAY_ENGINE_USER_GGUF = 2013,
    ID_TRAY_BROWSE_GGUF = 2014,
    ID_TRAY_MANAGE_GGUF = 2015,
    ID_TRAY_ENGINE_LOAD_SETTINGS = 2016,
    ID_TRAY_OPENAI_SETTINGS = 2017,
    ID_TRAY_SETTINGS_HUB = 2018,
    ID_TRAY_SWAP = 2020,
    ID_TRAY_AUTOSEND = 2030,
    ID_TRAY_BACK_TRANSLATE = 2035,
    ID_TRAY_SOUND = 2040,
    ID_TRAY_BADGE = 2050,
    ID_TRAY_START_WITH_WINDOWS = 2055,
    ID_TRAY_CHEATSHEET = 2060,
    ID_TRAY_ABOUT = 2065,
    ID_TRAY_EXIT = 2070,
    ID_TRAY_UILANG_AUTO = 2300,
    ID_TRAY_UILANG_SEARCH = 2301,
    ID_TRAY_THEME_FLUENT = SystemTray::kCmdThemeFluent,
    ID_TRAY_THEME_EDITORIAL = SystemTray::kCmdThemeEditorial,
    ID_TRAY_THEME_MONOLITH = SystemTray::kCmdThemeMonolith,
    ID_TRAY_DRAG_SWAP = 2600,
    ID_TRAY_USER_LANG_ADD = kTrayUserLangBandEnd,
    ID_TRAY_USER_LANG_MANAGE = kTrayUserLangBandEnd + 1,
};

static_assert(ID_TRAY_UILANG_SEARCH == ID_TRAY_UILANG_AUTO + 1 &&
                  ID_TRAY_UILANG_SEARCH + 1 <= SystemTray::kCmdThemeFluent,
              "tray UI-language rows must be contiguous and stay below the theme band");
static_assert(ID_TRAY_OPENAI_SETTINGS > ID_TRAY_ENGINE_LOAD_SETTINGS &&
                  ID_TRAY_SETTINGS_HUB > ID_TRAY_OPENAI_SETTINGS &&
                  ID_TRAY_SETTINGS_HUB < ID_TRAY_SWAP,
              "the V10F rows must fill the free 2017..2019 window");
static_assert(ID_TRAY_USER_LANG_ADD == kTrayUserLangBandEnd &&
                  ID_TRAY_USER_LANG_MANAGE == ID_TRAY_USER_LANG_ADD + 1 &&
                  ID_TRAY_USER_LANG_MANAGE < 2900 &&
                  ID_TRAY_USER_LANG_MANAGE < kTrayFixedTopLevelCeiling,
              "tray fixed ids must stay below the dynamic allocation range");

} // namespace

// 261209_0001 U1: every actionable row receives its identity here, before
// AppendMenuW. Duplicate fixed ids are reissued dynamically so row uniqueness
// does not depend on dispatch order.
UINT TrayCommandTable::Issue(const TrayCommand& command, UINT preferred_id) {
    UINT id = preferred_id;
    if (id != 0 && id < kTrayDynamicCommandBase && !Contains(id)) {
        commands_.reserve(commands_.size() + 1);
        issued_ids_.reserve(issued_ids_.size() + 1);
        commands_.push_back(command);
        issued_ids_.push_back(id);
        return id;
    }
    if (id != 0 && Contains(id)) {
        DIAG_LOG("UI", "tray_command_duplicate_fixed id=%lu", id);
    }
    while (next_dynamic_ < kTrayDynamicCommandCeiling && Contains(next_dynamic_)) {
        ++next_dynamic_;
    }
    if (next_dynamic_ >= kTrayDynamicCommandCeiling) {
        DIAG_LOG("UI", "tray_command_exhausted next=%lu", next_dynamic_);
        return 0;
    }
    id = next_dynamic_++;
    commands_.reserve(commands_.size() + 1);
    issued_ids_.reserve(issued_ids_.size() + 1);
    commands_.push_back(command);
    issued_ids_.push_back(id);
    return id;
}

UINT TrayCommandTable::IssueFixed(UINT id, const TrayCommand& command) {
    return Issue(command, id);
}

UINT TrayCommandTable::IssueDynamic(const TrayCommand& command) {
    return Issue(command, 0);
}

const TrayCommand* TrayCommandTable::Find(UINT id) const noexcept {
    if (id == 0) {
        return nullptr;
    }
    std::size_t index = 0;
    while (index < issued_ids_.size()) {
        if (issued_ids_[index] == id) {
            return &commands_[index];
        }
        ++index;
    }
    return nullptr;
}

bool TrayCommandTable::Contains(UINT id) const noexcept {
    return Find(id) != nullptr;
}

UINT TrayMenuPlan::AddAction(TrayCommandTable& commands, const TrayCommand& command,
                             std::string label, UINT flags, UINT preferred_id) {
    const UINT id = commands.IssueFixed(preferred_id, command);
    if (id == 0) {
        return 0;
    }
    TrayMenuRow row;
    row.kind = TrayMenuRow::Kind::Action;
    row.id = id;
    row.flags = flags;
    row.label = std::move(label);
    row.command = command;
    rows.push_back(std::move(row));
    return id;
}

void TrayMenuPlan::AddSeparator() {
    TrayMenuRow row;
    row.kind = TrayMenuRow::Kind::Separator;
    rows.push_back(std::move(row));
}

void TrayMenuPlan::AddHeader(std::string label) {
    TrayMenuRow row;
    row.kind = TrayMenuRow::Kind::Header;
    row.label = std::move(label);
    rows.push_back(std::move(row));
}

bool TrayMenuPlan::AppendTo(HMENU menu) const {
    if (menu == nullptr) {
        return false;
    }
    std::vector<UINT> ids;
    ids.reserve(rows.size());
    for (const TrayMenuRow& row : rows) {
        const UINT_PTR value = row.kind == TrayMenuRow::Kind::Action
            ? static_cast<UINT_PTR>(row.id) : 0;
        if (row.kind != TrayMenuRow::Kind::Action) {
            // 261209_0001 fix-list-1 T-02: the caller records this refusal with
            // shape-only flags and GLE; no user text reaches the diagnostic.
            ::SetLastError(ERROR_SUCCESS);
            if (::AppendMenuW(menu, row.kind == TrayMenuRow::Kind::Separator
                                   ? MF_SEPARATOR : MF_STRING | MF_DISABLED,
                              value, ToUtf16(row.label).c_str()) == FALSE) {
                return false;
            }
            continue;
        }
        if (row.kind == TrayMenuRow::Kind::Action) {
            ::SetLastError(ERROR_SUCCESS);
            if (row.id == 0 || std::find(ids.begin(), ids.end(), row.id) != ids.end() ||
                ::AppendMenuW(menu, row.flags, value, ToUtf16(row.label).c_str()) == FALSE) {
                return false;
            }
            ids.push_back(row.id);
        }
    }
    return true;
}

TrayMenuPlan BuildTrayLanguageMenuPlan(TrayCommandTable& commands,
                                       const LanguageMenuView& merged,
                                       std::string_view current,
                                       std::string_view current_raw,
                                       const language_palette::PickerInit& picker,
                                       const TrayLanguageGhost& ghost,
                                       std::string_view probe_engine,
                                       std::string_view probe_model,
                                       std::function<bool(const UserLanguage&)> in_flight) {
    TrayMenuPlan plan;
    TrayCommand search;
    search.kind = TrayCommand::Kind::OpenPicker;
    search.context = picker.surface == language_palette::PickerSurface::TrayTooltip
        ? LanguageContext::Drag : LanguageContext::Type;
    search.role = picker.role;
    search.picker = picker;
    plan.AddAction(commands, search, ToUtf8(I18n::Get(StringId::MenuSearchLangs)), MF_STRING);
    plan.AddSeparator();

    if (ghost.kind == TrayLanguageGhost::Kind::Registry && !ghost.code.empty()) {
        TrayCommand ghost_command;
        ghost_command.kind = TrayCommand::Kind::Noop;
        plan.AddAction(commands, ghost_command,
                       ToUtf8(ToUtf16(ghost.code) + L" - " +
                              I18n::GetLanguageDisplayName(ghost.code)),
                       MF_STRING | MF_GRAYED | MF_CHECKED);
    } else if (ghost.kind == TrayLanguageGhost::Kind::User) {
        TrayCommand ghost_command;
        ghost_command.kind = TrayCommand::Kind::Noop;
        plan.AddAction(commands, ghost_command, ghost.label,
                       MF_STRING | MF_GRAYED | MF_CHECKED);
    }

    const UserLanguage* current_user = CurrentUserLanguageRow(merged, current_raw);
    const bool user_row_checked = current_user != nullptr;
    if (!merged.user_group.empty()) {
        plan.AddHeader(ToUtf8(I18n::Get(StringId::UserLangsGroup)));
        for (const LanguageMenuRow& row : merged.user_group) {
            if (row.user == nullptr) {
                continue;
            }
            TrayCommand command;
            command.kind = TrayCommand::Kind::SelectLanguage;
            command.context = picker.surface == language_palette::PickerSurface::TrayTooltip
                ? LanguageContext::Drag : LanguageContext::Type;
            command.role = picker.role;
            command.payload = UserLanguageStoredName(*row.user);
            command.recent_code = row.user->code;
            const std::wstring text = ToUtf16(FormatUserLanguageMenuLabel(*row.user)) +
                UserLanguageMenuBadgeSuffix(*row.user, probe_engine, probe_model,
                                            in_flight && in_flight(*row.user));
            plan.AddAction(commands, command, ToUtf8(text), MF_STRING |
                           (row.user == current_user ? MF_CHECKED : MF_UNCHECKED));
        }
        plan.AddSeparator();
    }
    // 261209_0001 U1: AUTO is a source-only setting (the P6 contract already
    // pairs include_auto=true with the two SOURCE menus at the view level).
    // The plan builder re-asserts the invariant so a future caller can never
    // render an AUTO row on a target menu even with a mismatched view.
    const bool target_role = picker.role == language_palette::PickerRole::Target;
    for (const LanguageInfo* row : merged.registry) {
        if (row == nullptr || (target_role && row->code == "AUTO")) {
            continue;
        }
        TrayCommand command;
        command.kind = TrayCommand::Kind::SelectLanguage;
        command.context = picker.surface == language_palette::PickerSurface::TrayTooltip
            ? LanguageContext::Drag : LanguageContext::Type;
        command.role = picker.role;
        command.payload = row->name_en;
        command.recent_code = row->code;
        plan.AddAction(commands, command,
                       ToUtf8(ToUtf16(row->code) + L" - " +
                                  I18n::GetLanguageDisplayName(row->code)),
                       MF_STRING | (IsRegistryMenuRowCurrent(row->code, current,
                                                              current_raw,
                                                              user_row_checked)
                                        ? MF_CHECKED : MF_UNCHECKED));
    }
    return plan;
}

// 261209_0001 U1: fixed rows keep their legacy ids unless another row already
// claimed the id. The returned id is the only value allowed into AppendMenuW.
TrayCommand FixedTrayCommand(UINT id) {
    TrayCommand command;
    switch (id) {
        case ID_TRAY_STATUS: command.kind = TrayCommand::Kind::ToggleActive; break;
        case ID_TRAY_ENGINE_GOOGLE: command.kind = TrayCommand::Kind::SelectEngine; command.engine_index = 0; break;
        case ID_TRAY_ENGINE_LOCAL: command.kind = TrayCommand::Kind::SelectEngine; command.engine_index = 1; break;
        case ID_TRAY_ENGINE_OPENAI: command.kind = TrayCommand::Kind::SelectEngine; command.engine_index = 2; break;
        case ID_TRAY_ENGINE_USER_GGUF: command.kind = TrayCommand::Kind::SelectEngine; command.engine_index = 3; break;
        case ID_TRAY_MANAGE_GGUF: command.kind = TrayCommand::Kind::OpenGgufManager; break;
        case ID_TRAY_ENGINE_LOAD_SETTINGS: command.kind = TrayCommand::Kind::OpenEngineLoadSettings; break;
        case ID_TRAY_OPENAI_SETTINGS: command.kind = TrayCommand::Kind::OpenOpenAiSettings; break;
        case ID_TRAY_SETTINGS_HUB: command.kind = TrayCommand::Kind::OpenSettingsHub; break;
        case ID_TRAY_SWAP: command.kind = TrayCommand::Kind::SwapType; break;
        case ID_TRAY_DRAG_SWAP: command.kind = TrayCommand::Kind::SwapDrag; break;
        case ID_TRAY_AUTOSEND: command.kind = TrayCommand::Kind::ToggleAutoSend; break;
        case ID_TRAY_BACK_TRANSLATE: command.kind = TrayCommand::Kind::ToggleBackTranslate; break;
        case ID_TRAY_SOUND: command.kind = TrayCommand::Kind::ToggleSound; break;
        case ID_TRAY_BADGE: command.kind = TrayCommand::Kind::ToggleBadge; break;
        case ID_TRAY_START_WITH_WINDOWS: command.kind = TrayCommand::Kind::ToggleStartWithWindows; break;
        case ID_TRAY_CHEATSHEET: command.kind = TrayCommand::Kind::OpenCheatSheet; break;
        case ID_TRAY_ABOUT: command.kind = TrayCommand::Kind::OpenAbout; break;
        case ID_TRAY_EXIT: command.kind = TrayCommand::Kind::Exit; break;
        case ID_TRAY_USER_LANG_ADD: command.kind = TrayCommand::Kind::OpenUserLangAdd; break;
        case ID_TRAY_USER_LANG_MANAGE: command.kind = TrayCommand::Kind::OpenUserLangManage; break;
        // 261209_0001 U1 fix: the file-scope aliases, not SystemTray::kCmdTheme*
        // (those are class members and unresolvable in this free function).
        case ID_TRAY_THEME_FLUENT: command.kind = TrayCommand::Kind::SelectTheme; command.payload = "fluent"; break;
        case ID_TRAY_THEME_EDITORIAL: command.kind = TrayCommand::Kind::SelectTheme; command.payload = "editorial"; break;
        case ID_TRAY_THEME_MONOLITH: command.kind = TrayCommand::Kind::SelectTheme; command.payload = "monolith"; break;
        default: command.kind = TrayCommand::Kind::None; break;
    }
    return command;
}

// 261116_0003 P9b-2: one "내 언어" row label. Native name first, the English
// name in parentheses only when the entry carries one; no code prefix (that is
// what distinguishes a user row from the registry rows' "CODE - display" form).
std::string FormatUserLanguageMenuLabel(const UserLanguage& language) {
    std::string label = language.native_name;
    if (!language.english_name.empty()) {
        label += " (";
        label += language.english_name;
        label += ")";
    }
    // 261116_0003 P9b-2 fix R14-05: every consumer passes this label to
    // AppendMenuW, which consumes '&' as the mnemonic marker. A user-typed
    // name containing '&' must render the literal character, else the row
    // reads textually different from the sanitized stored name (a crafted
    // name could even shadow a registry row's text while dispatching its
    // own payload). Double the marker for the menu API; the stored name and
    // the UserLanguageStoredName dispatch payload stay byte-identical.
    std::string menu_label;
    menu_label.reserve(label.size());
    for (const char ch : label) {
        menu_label.push_back(ch);
        if (ch == '&') {
            menu_label.push_back('&');
        }
    }
    return menu_label;
}

// 261116_0003 P9b-3 U4a: the ONE shared "내 언어" row badge fold — the contract
// lives on the declaration (tray.hpp). This is the ONLY body; all six menu
// surfaces (the tray's four submenus through build_language_menu and the
// tooltip's two dropdowns) compose label + suffix through it. The display
// states mirror the manager dialog's row fold exactly, from that module's OWN
// public landmarks, so the menu rows and the manager list can never drift.
std::wstring UserLanguageMenuBadgeSuffix(const UserLanguage& language,
                                         std::string_view probe_engine_id,
                                         std::string_view probe_model,
                                         bool in_flight) {
    namespace uld = user_language_manager_dialog;
    // No-probe engine context (D6: Google is publisher-declared; D7 + Auto:
    // UserLanguageEngineId returns "") — the row carries no verdict suffix.
    if (probe_engine_id.empty()) {
        return {};
    }
    // Runtime-only Checking (U3's in-flight set; the persisted slot never
    // holds Checking — ParseProbeStatusToken maps it to Unknown).
    if (in_flight) {
        return std::wstring(uld::kListBadgeSeparator) + I18n::Get(StringId::UserLangProbeChecking);
    }
    // The SAME key construction the U3 runner writes with: a different model
    // half here would address a DIFFERENT cache slot on purpose (D6 caches
    // per engine + model + language).
    const UserLanguageProbe* probe =
        FindUserLanguageProbe(language, probe_engine_id, probe_model);
    if (probe == nullptr) {
        return {}; // Unknown: nothing judged yet (D6 draws no badge)
    }
    switch (DisplayUserLanguageProbeStatus(*probe)) {
        case UserLanguageProbeStatus::Supported:
            return std::wstring(uld::kListBadgeSeparator) + uld::kBadgeSupportedPrefix +
                   I18n::Get(StringId::UserLangProbeSupported);
        case UserLanguageProbeStatus::Unsupported:
            return std::wstring(uld::kListBadgeSeparator) + uld::kBadgeUnsupportedPrefix +
                   I18n::Get(StringId::UserLangProbeUnsupported);
        case UserLanguageProbeStatus::Checking:
            // A persisted slot can still READ Checking (only the LOAD path maps
            // it to Unknown, config.cpp ParseProbeStatusToken); render it like
            // the runtime state, exactly as the manager fold does — never a
            // sixth look.
            return std::wstring(uld::kListBadgeSeparator) + I18n::Get(StringId::UserLangProbeChecking);
        case UserLanguageProbeStatus::UserOverridden: {
            // DisplayUserLanguageProbeStatus returns UserOverridden only when
            // override_status is a real answer (config.cpp), so the direction
            // is always one of the two verdicts; the marker rides the marker
            // separator (D6: the user is the final authority).
            const bool supported =
                probe->override_status == UserLanguageProbeStatus::Supported;
            return std::wstring(uld::kListBadgeSeparator) +
                   (supported ? uld::kBadgeSupportedPrefix : uld::kBadgeUnsupportedPrefix) +
                   I18n::Get(supported ? StringId::UserLangProbeSupported
                                       : StringId::UserLangProbeUnsupported) +
                   uld::kBadgeMarkerSeparator + I18n::Get(StringId::UserLangOverrideActive);
        }
        case UserLanguageProbeStatus::Unknown:
        default:
            return {};
    }
}

// 261116_0003 P9b-2 fix R14-02: the shared pin-to-row resolution. The contract
// lives on the declaration (tray.hpp); this is the ONE body every surface
// calls, so no surface can re-derive the match.
const UserLanguage* CurrentUserLanguageRow(const LanguageMenuView& merged,
                                           std::string_view pinned_raw) {
    if (pinned_raw.empty()) {
        return nullptr;
    }
    // Arm 1 (spelling) across the whole rendered group first: a pin that
    // literally carries one of an entry's own spellings names that entry, even
    // when another entry's code happens to resolve from the same text. The
    // single-entry vector keeps FindUserLanguage the only definition of the
    // spelling set (the suite pins the equivalence on an all-entries view).
    for (const LanguageMenuRow& row : merged.user_group) {
        const UserLanguage* entry = row.user;
        if (entry == nullptr || entry->native_name.empty()) {
            continue;
        }
        if (FindUserLanguage(std::vector<UserLanguage>{*entry}, pinned_raw) != nullptr) {
            return entry;
        }
    }
    // Arm 2 (resolved code): the planner's registry-first canonicalization
    // rewrites a pick to the registry spelling, so this is the arm that makes
    // "Korean" light a native-only KO entry's row. An unresolvable pin
    // normalizes to AUTO, which no stored entry may carry (config.cpp rejects
    // it at parse), so the guard also keeps that sentinel out of the match.
    const std::string resolved_code = NormalizeLanguageCode(pinned_raw);
    if (resolved_code.empty() || resolved_code == "AUTO") {
        return nullptr;
    }
    for (const LanguageMenuRow& row : merged.user_group) {
        const UserLanguage* entry = row.user;
        if (entry == nullptr || entry->code.empty()) {
            continue;
        }
        if (entry->code == resolved_code) {
            return entry;
        }
    }
    return nullptr;
}

// 261116_0003 P9b-2: the user half of the pinned-absent ghost. The registry
// half stays the shared palette predicate; the caller gates this half on the
// registry half's PRE-SUPPRESSION null (fix R14-01, at the menu build), and
// the helper itself answers one question from the authoritative merge: is the
// pinned entry offered anywhere in this view at all.
const UserLanguage* PinnedAbsentUserLanguage(const LanguageMenuView& merged,
                                             const std::vector<UserLanguage>& user_languages,
                                             std::string_view pinned_name) {
    const UserLanguage* pinned = FindUserLanguage(user_languages, pinned_name);
    if (pinned == nullptr) {
        return nullptr; // the pin names no registered entry: not a user ghost
    }
    const bool has_code = !pinned->code.empty();
    for (const LanguageMenuRow& row : merged.user_group) {
        if (row.user == pinned) {
            return nullptr; // offered as a "내 언어" row: not absent
        }
        // 261116_0003 P9b-2 fix R14-04: the merge dedupes the group by resolved
        // code and keeps only the FIRST entry of a duplicate code, so the
        // pinned entry can be the dropped twin while the language is still
        // offered as the surviving entry's row. A group row with the same code
        // is the same language: not absent.
        if (has_code && row.user != nullptr && row.user->code == pinned->code) {
            return nullptr; // offered as another entry's "내 언어" row
        }
    }
    if (has_code) {
        for (const LanguageInfo* row : merged.registry) {
            if (row != nullptr && row->code == pinned->code) {
                return nullptr; // offered through its resolved registry row
            }
        }
    }
    return pinned;
}

SystemTray::SystemTray() = default;

SystemTray::~SystemTray() {
    Destroy();
}

HICON SystemTray::CreateStatusIcon(bool active) {
    constexpr int size = 32;
    HDC hScreenDC = ::GetDC(nullptr);
    HDC hMemDC = ::CreateCompatibleDC(hScreenDC);

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size; // Top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* pixels = nullptr;
    HBITMAP hColorBmp = ::CreateDIBSection(hMemDC, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
    HBITMAP hOldBmp = static_cast<HBITMAP>(::SelectObject(hMemDC, hColorBmp));

    // Clear transparent
    memset(pixels, 0, size * size * sizeof(uint32_t));

    // W6/C3 (session 260910_0007): decode through asset_loader's single WIC
    // pixel pipeline. The old hand-rolled decoder here grabbed GetFrame(0) of
    // Emebala_Chat_Appicon.ico - the 16x16 LOWEST frame of the 7-frame DP-1
    // container (16/24/32/48/64/128/256, verified against the shipped asset) -
    // and upscaled it 2x to 32x32, so the tray rendered a blurry blown-up icon.
    // LoadWicIconPixels applies the same largest-frame selection the D2D
    // LoadWicBitmap path already used, then HighQualityCubic-scales the largest
    // frame DOWN to the 32x32 premultiplied-BGRA build buffer below. The
    // state-dot overlay and inactive-dim loops are untouched: they operate on
    // the 32x32 buffer, whose coordinate space is unchanged (the dot still
    // addresses the bottom-right corner in 32px space; Shell_NotifyIcon's
    // SM_CXSMICON downscale semantics are unchanged since the HICON stays
    // 32x32).
    bool loaded_icon = false;
    std::wstring iconPath = FindAppIconPath();
    if (!iconPath.empty()) {
        std::vector<uint32_t> basePixels;
        if (SUCCEEDED(LoadWicIconPixels(iconPath, static_cast<UINT>(size), basePixels)) &&
            basePixels.size() == static_cast<size_t>(size) * size) {
            memcpy(pixels, basePixels.data(), basePixels.size() * sizeof(uint32_t));
            loaded_icon = true;
        }
    }

    const auto& theme = ui::GetActiveTheme();
    auto smoothstep_coverage = [](float edge, float dist, float feather) noexcept -> float {
        const float half_f = feather * 0.5f;
        if (dist <= edge - half_f) return 1.0f;
        if (dist >= edge + half_f) return 0.0f;
        const float t = (dist - (edge - half_f)) / feather;
        return 1.0f - (t * t * (3.0f - 2.0f * t));
    };

    if (loaded_icon) {
        // If inactive, desaturate / dim icon slightly so paused state is immediately clear
        if (!active) {
            for (int i = 0; i < size * size; ++i) {
                uint32_t px = pixels[i];
                uint32_t a = (px >> 24) & 0xFF;
                if (a == 0) continue;
                uint32_t r = (px >> 16) & 0xFF;
                uint32_t g = (px >> 8) & 0xFF;
                uint32_t b = px & 0xFF;
                uint32_t gray = (r * 299 + g * 587 + b * 114) / 1000;
                uint32_t out_r = (r + gray * 2) / 3;
                uint32_t out_g = (g + gray * 2) / 3;
                uint32_t out_b = (b + gray * 2) / 3;
                uint32_t out_a = (a * 190) / 255;
                pixels[i] = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
            }
        }

        // Status badge overlay at bottom-right corner with sub-pixel smoothstep coverage
        // (1.2f feathering ramp at both inner_r and outer_r) and active theme colors.
        const float dot_cx = 24.5f;
        const float dot_cy = 24.5f;
        const float outer_r = 5.5f;
        const float inner_r = 4.0f;
        const float feather = 1.2f;
        const uint32_t status_rgb = active ? theme.state_ready : theme.state_off;
        (void)theme.state_busy;
        const uint32_t border_rgb = theme.surface_canvas;

        const float sr = static_cast<float>((status_rgb >> 16) & 0xFF);
        const float sg = static_cast<float>((status_rgb >> 8) & 0xFF);
        const float sb = static_cast<float>(status_rgb & 0xFF);
        const float br = static_cast<float>((border_rgb >> 16) & 0xFF);
        const float bg = static_cast<float>((border_rgb >> 8) & 0xFF);
        const float bb = static_cast<float>(border_rgb & 0xFF);

        for (int y = 18; y < size; ++y) {
            for (int x = 18; x < size; ++x) {
                const float dx = static_cast<float>(x) - dot_cx;
                const float dy = static_cast<float>(y) - dot_cy;
                float dist = std::sqrt(static_cast<float>(dx * dx + dy * dy));

                const float outer_cov = smoothstep_coverage(outer_r, dist, feather);
                if (outer_cov <= 0.0f) {
                    continue;
                }
                const float inner_cov = smoothstep_coverage(inner_r, dist, feather);

                // Mix inner status fill with outer border rim using inner_cov
                const float fg_r = sr * inner_cov + br * (1.0f - inner_cov);
                const float fg_g = sg * inner_cov + bg * (1.0f - inner_cov);
                const float fg_b = sb * inner_cov + bb * (1.0f - inner_cov);

                // Alpha-composite over existing premultiplied-BGRA icon pixel
                const uint32_t dst = pixels[y * size + x];
                const float dst_a = static_cast<float>((dst >> 24) & 0xFF) / 255.0f;
                const float dst_r = static_cast<float>((dst >> 16) & 0xFF);
                const float dst_g = static_cast<float>((dst >> 8) & 0xFF);
                const float dst_b = static_cast<float>(dst & 0xFF);

                const float inv_a = 1.0f - outer_cov;
                const float out_a = outer_cov + dst_a * inv_a;
                const uint32_t out_a8 = static_cast<uint32_t>(std::clamp(out_a * 255.0f + 0.5f, 0.0f, 255.0f));
                const uint32_t out_r8 = static_cast<uint32_t>(std::clamp(fg_r * outer_cov + dst_r * inv_a + 0.5f, 0.0f, 255.0f));
                const uint32_t out_g8 = static_cast<uint32_t>(std::clamp(fg_g * outer_cov + dst_g * inv_a + 0.5f, 0.0f, 255.0f));
                const uint32_t out_b8 = static_cast<uint32_t>(std::clamp(fg_b * outer_cov + dst_b * inv_a + 0.5f, 0.0f, 255.0f));

                pixels[y * size + x] = (out_a8 << 24) | (out_r8 << 16) | (out_g8 << 8) | out_b8;
            }
        }
    } else {
        // Fallback: geometric status ring if app icon asset cannot be found
        const uint32_t ring_rgb = active ? theme.state_ready : theme.state_off;
        const uint32_t inner_rgb = theme.surface_canvas;

        const float rr = static_cast<float>((ring_rgb >> 16) & 0xFF);
        const float rg = static_cast<float>((ring_rgb >> 8) & 0xFF);
        const float rb = static_cast<float>(ring_rgb & 0xFF);
        const float ir = static_cast<float>((inner_rgb >> 16) & 0xFF);
        const float ig = static_cast<float>((inner_rgb >> 8) & 0xFF);
        const float ib = static_cast<float>(inner_rgb & 0xFF);

        const float cx = (size - 1) / 2.0f;
        const float cy = (size - 1) / 2.0f;
        const float outerR = 13.0f;
        const float innerR = 8.5f;
        const float feather = 1.2f;

        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float dx = static_cast<float>(x) - cx;
                const float dy = static_cast<float>(y) - cy;
                float dist = std::sqrt(static_cast<float>(dx * dx + dy * dy));

                const float outer_cov = smoothstep_coverage(outerR, dist, feather);
                if (outer_cov <= 0.0f) {
                    continue;
                }
                const float inner_cov = smoothstep_coverage(innerR, dist, feather);
                const float fg_r = ir * inner_cov + rr * (1.0f - inner_cov);
                const float fg_g = ig * inner_cov + rg * (1.0f - inner_cov);
                const float fg_b = ib * inner_cov + rb * (1.0f - inner_cov);

                const uint32_t out_a8 = static_cast<uint32_t>(std::clamp(outer_cov * 255.0f + 0.5f, 0.0f, 255.0f));
                const uint32_t out_r8 = static_cast<uint32_t>(std::clamp(fg_r * outer_cov + 0.5f, 0.0f, 255.0f));
                const uint32_t out_g8 = static_cast<uint32_t>(std::clamp(fg_g * outer_cov + 0.5f, 0.0f, 255.0f));
                const uint32_t out_b8 = static_cast<uint32_t>(std::clamp(fg_b * outer_cov + 0.5f, 0.0f, 255.0f));
                pixels[y * size + x] = (out_a8 << 24) | (out_r8 << 16) | (out_g8 << 8) | out_b8;
            }
        }
    }

    ::SelectObject(hMemDC, hOldBmp);
    ::DeleteDC(hMemDC);
    ::ReleaseDC(nullptr, hScreenDC);

    // Create 1-bit mask bitmap for icon
    HBITMAP hMaskBmp = ::CreateBitmap(size, size, 1, 1, nullptr);

    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmMask = hMaskBmp;
    ii.hbmColor = hColorBmp;

    HICON hIcon = ::CreateIconIndirect(&ii);

    ::DeleteObject(hColorBmp);
    ::DeleteObject(hMaskBmp);

    return hIcon;
}

// ---- W1 (R1-22, session 261029_0001): pure tip / status-row composition ----
namespace {

// Caps a composed string at max_chars, backing off a dangling high surrogate
// (a cut must never split a surrogate pair) and marking the cut with "…".
// Used only as the last resort: ComposeTrayTip drops whole optional segments
// before it falls back to this.
std::wstring TruncateWithEllipsis(std::wstring text, size_t max_chars) {
    if (text.size() <= max_chars) {
        return text;
    }
    size_t keep = max_chars ? max_chars - 1 : 0; // room for the ellipsis
    if (keep > 0 && text[keep - 1] >= 0xD800 && text[keep - 1] <= 0xDBFF) {
        --keep; // the next code unit was the low half of that pair
    }
    text.resize(keep);
    text += L'\u2026';
    return text;
}

// Narrow ASCII view of the engine stem for the token comparisons below.
std::string AsciiUpper(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return out;
}

} // namespace

std::string TrayEngineLabel(std::string_view active_engine) {
    std::string stem(active_engine);
    // Strip the descriptive parenthetical ("Hy-MT2-1.8B (Shared Host)" ->
    // "Hy-MT2-1.8B") - the szTip budget cannot carry the full stem.
    const size_t paren = stem.find(" (");
    if (paren != std::string::npos) {
        stem.resize(paren);
    }
    // R2-5 (261029_0001): the hook-thread refreshes push an EMPTY view (the
    // engine segment is authoritative on the GUI thread), so this mapping is
    // NOT a hook-path token translator any more - it serves the legacy/GUI
    // stems that still arrive as a raw token, and passes a display stem
    // through unchanged.
    const std::string token = AsciiUpper(stem);
    if (token == "LOCAL") return "Local";
    if (token == "GOOGLE" || token == "AUTO") return "Google Translate";
    if (token == "OPENAI") return "OpenAI Compatible";
    if (token == "USER_GGUF") return "User model";
    return stem; // already a display stem (or empty: no engine segment)
}

std::wstring ComposeTrayTip(const TrayTipParts& parts) {
    std::wstring core(parts.title);
    if (!parts.state.empty()) {
        core += L" (";
        core += parts.state;
        core += L")";
    }
    if (!parts.engine.empty()) {
        core += L" - ";
        core += parts.engine;
    }
    if (!parts.src_display.empty() || !parts.tgt_display.empty()) {
        core += L" \u00B7 "; // " · "
        core += parts.src_display;
        core += L" \u2192 "; // " → "
        core += parts.tgt_display;
    }
    if (parts.auto_send && !parts.auto_send_label.empty()) {
        std::wstring full = core;
        full += L" \u00B7 ";
        full += parts.auto_send_label;
        if (full.size() <= kTrayTipMaxChars) {
            return full;
        }
        // Overflow: the auto-send tail is the only optional segment, so it is
        // the first thing dropped (documented order, pinned by the tests).
    }
    if (core.size() <= kTrayTipMaxChars) {
        return core;
    }
    DIAG_LOG("UI", "tray_tip_truncated len=%zu cap=%zu",
             core.size(), kTrayTipMaxChars);
    return TruncateWithEllipsis(std::move(core), kTrayTipMaxChars);
}

std::wstring ComposeTrayStatusLabel(std::wstring_view state_label,
                                    std::wstring_view src_display,
                                    std::wstring_view tgt_display) {
    std::wstring out(state_label);
    if (src_display.empty() && tgt_display.empty()) {
        return out;
    }
    out += L" \u00B7 ";
    out += src_display;
    out += L" \u2192 ";
    out += tgt_display;
    return out;
}

// 261209_0001 U8: ONE tip composition for BOTH the locked UpdateStatus path
// (last_tip_ store) and the GUI-side ApplyPendingStatus (nid_.szTip), so the
// stored test seam and the shell surface can never drift. Pure with respect to
// the tray object: it reads only the snapshot it is given (the I18n lookups
// are the same localized reads the pre-U8 UpdateStatus performed, now fed a
// coherent by-value snapshot instead of the live members).
std::wstring ComposeTrayTipForSnapshot(const TrayDisplaySnapshot& snapshot) {
    const std::wstring state_label = snapshot.active ? I18n::Get(StringId::BadgeActive)
                                                     : I18n::Get(StringId::BadgePaused);
    return ComposeTrayTip(TrayTipParts{
        I18n::Get(StringId::TooltipTitle), state_label,
        ToUtf16(TrayEngineLabel(snapshot.active_engine)),
        I18n::GetLanguageDisplayName(snapshot.src_code),
        I18n::GetLanguageDisplayName(snapshot.tgt_code),
        I18n::Get(StringId::MenuAutoSend), snapshot.auto_send});
}

// ---- W2 (R1-22): one swap policy for both language pairs ----
LanguageSwapPlan PlanLanguageSwap(std::string_view cur_source,
                                  std::string_view cur_target,
                                  std::string_view system_language_code) {
    const std::string cur_src_norm = NormalizeLanguageCode(cur_source);
    const std::string cur_tgt_norm = NormalizeLanguageCode(cur_target);

    LanguageSwapPlan plan;
    if (cur_src_norm == "AUTO") {
        // Auto Detect -> English becomes English -> <OS native>: the concrete
        // old target moves to the source, and the target becomes the user's OS
        // language (or the other of EN/KO so the swap always reverses).
        const LanguageInfo* const p_tgt = FindLanguageByCode(cur_tgt_norm);
        plan.source = p_tgt ? p_tgt->name_en : std::string(cur_target);

        std::string sys_norm = NormalizeLanguageCode(system_language_code);
        if (sys_norm == "AUTO" || sys_norm.empty()) {
            sys_norm = "KO";
        }
        if (cur_tgt_norm == sys_norm) {
            plan.target = (sys_norm == "EN") ? "Korean" : "English";
        } else {
            const LanguageInfo* const p_sys = FindLanguageByCode(sys_norm);
            plan.target = p_sys ? p_sys->name_en : "Korean";
        }
    } else {
        // Two concrete languages swap directly.
        plan.source = std::string(cur_target);
        plan.target = std::string(cur_source);
    }
    return plan;
}

// ---- V10F (261122_0002 P3-C1): the recent-TARGET-language MRU -------------
// The contract lives on the declarations (tray.hpp). Both helpers are pure:
// no window, no config write, no I18n call, so the order/dedupe/cap rules and
// the "only rows the live view offers" filter are unit-testable headlessly.
void RememberRecentLanguage(std::vector<std::string>& list, std::string_view code) {
    // NormalizeLanguageCode is the ONE spelling authority (config.cpp): it
    // maps a code, an English name or a native name onto the registry code and
    // every unresolvable token onto "AUTO". AUTO is source-only, so it is the
    // sentinel that drops instead of an entry that records.
    const std::string normalized = NormalizeLanguageCode(code);
    if (normalized.empty() || normalized == "AUTO") {
        return;
    }
    // Move-to-front: the second use of a language must not duplicate its row.
    list.erase(std::remove(list.begin(), list.end(), normalized), list.end());
    list.insert(list.begin(), normalized);
    if (list.size() > kTrayRecentLanguageCapacity) {
        list.resize(kTrayRecentLanguageCapacity);
    }
}

std::vector<TrayRecentLanguageRow> BuildRecentLanguageRows(
    const std::vector<std::string>& recent_codes,
    const std::vector<const LanguageInfo*>& target_view,
    std::size_t capacity) {
    std::vector<TrayRecentLanguageRow> rows;
    if (capacity == 0) {
        return rows;
    }
    rows.reserve((std::min)(capacity, recent_codes.size()));
    for (const std::string& stored : recent_codes) {
        if (rows.size() >= capacity) {
            break;
        }
        const std::string code = NormalizeLanguageCode(stored);
        if (code.empty() || code == "AUTO") {
            continue;
        }
        bool duplicated = false;
        for (const TrayRecentLanguageRow& row : rows) {
            if (row.code == code) {
                duplicated = true;
                break;
            }
        }
        if (duplicated) {
            continue;
        }
        // The row must be drawable AND dispatchable: the target view is the
        // SAME merge the pair's 도착 언어 submenu renders, so a language the
        // active engine cannot serve as a target never becomes a dead row.
        const LanguageInfo* offered = nullptr;
        for (const LanguageInfo* entry : target_view) {
            if (entry != nullptr && entry->code == code) {
                offered = entry;
                break;
            }
        }
        if (offered == nullptr) {
            continue;
        }
        rows.push_back(TrayRecentLanguageRow{offered->code, offered->name_en});
    }
    return rows;
}

// 261209_0001 U1 fix-list-1 T-01/T-02/T-03: one owner for every HMENU created
// during this build. The root is destroyed once; every unattached child is
// destroyed once separately, including an OOM or append-refusal path before it
// reaches the root. A child rejected by AppendMenu(MF_POPUP) is destroyed and
// removed here, so cleanup never double-destroys a handle. Diagnostics carry
// flags and error codes only, never menu labels or command payloads.
class TrayMenuHandles {
public:
    TrayMenuHandles() = default;
    TrayMenuHandles(const TrayMenuHandles&) = delete;
    TrayMenuHandles& operator=(const TrayMenuHandles&) = delete;

    ~TrayMenuHandles() {
        for (const OwnedMenu& owned : menus_) {
            if (owned.handle != nullptr && owned.handle != root_ && !owned.attached) {
                ::DestroyMenu(owned.handle);
            }
        }
        if (root_ != nullptr) {
            ::DestroyMenu(root_);
        }
    }

    HMENU Create() {
        HMENU menu = ::CreatePopupMenu();
        if (menu == nullptr) {
            DIAG_LOG("UI", "tray_menu_create_failed gle=%lu",
                     static_cast<unsigned long>(::GetLastError()));
            return nullptr;
        }
        try {
            menus_.push_back(OwnedMenu{menu, false});
        } catch (...) {
            ::DestroyMenu(menu);
            throw;
        }
        if (root_ == nullptr) {
            root_ = menu;
        }
        return menu;
    }

    bool AppendMenu(HMENU menu, UINT flags, UINT_PTR value, const wchar_t* text) {
        ::SetLastError(ERROR_SUCCESS);
        if (::AppendMenuW(menu, flags, value, text) != FALSE) {
            return true;
        }
        DIAG_LOG("UI", "tray_menu_append_failed flags=%lu gle=%lu", flags,
                 static_cast<unsigned long>(::GetLastError()));
        return false;
    }

    bool AppendPopup(HMENU parent, HMENU child, const wchar_t* text) {
        ::SetLastError(ERROR_SUCCESS);
        if (::AppendMenuW(parent, MF_POPUP, reinterpret_cast<UINT_PTR>(child), text) != FALSE) {
            for (OwnedMenu& owned : menus_) {
                if (owned.handle == child) {
                    owned.attached = true;
                    break;
                }
            }
            return true;
        }
        const DWORD gle = ::GetLastError();
        const auto owned = std::find_if(menus_.begin(), menus_.end(),
            [child](const OwnedMenu& entry) { return entry.handle == child; });
        if (owned != menus_.end()) {
            ::DestroyMenu(child);
            menus_.erase(owned);
        }
        DIAG_LOG("UI", "tray_menu_append_popup_failed gle=%lu",
                 static_cast<unsigned long>(gle));
        return false;
    }

private:
    struct OwnedMenu {
        HMENU handle;
        bool attached;
    };
    HMENU root_ = nullptr;
    std::vector<OwnedMenu> menus_;
};

bool SystemTray::Create(HWND hOwner, HINSTANCE hInstance, const Callbacks& callbacks) {
    hOwner_ = hOwner;
    hInstance_ = hInstance;
    callbacks_ = callbacks;
    if (callbacks_.on_select_theme && !on_theme_select_) {
        on_theme_select_ = callbacks_.on_select_theme;
    }
    // 261209_0001 U8: the create thread owns the shell surface from here on
    // (UpdateStatus applies synchronously when it runs on this thread) and a
    // re-created tray starts with an empty pending slot.
    {
        std::lock_guard<std::mutex> lk(display_mu_);
        gui_thread_id_ = ::GetCurrentThreadId();
        destroyed_ = false;
        pending_valid_ = false;
    }

    hCurrentIcon_ = CreateStatusIcon(is_active_);

    // 261128_0001 (chrome wiring): process-wide dark app mode for the NATIVE
    // tray menu — uxtheme ordinal 135 SetPreferredAppMode(ForceDark), called
    // ONCE here (Create runs once at startup). Build-gated (>= 18362) and
    // null-checked inside, so pre-1903 builds keep the current light menu
    // (designer §4.3). Owner draw is deliberately NOT used: accessibility /
    // DPI stay with the OS-rendered native menu.
    ui::chrome::EnableDarkAppMode();

    memset(&nid_, 0, sizeof(NOTIFYICONDATAW));
    nid_.cbSize = sizeof(NOTIFYICONDATAW);
    nid_.hWnd = hOwner_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = hCurrentIcon_;

    // R6 Phase 5 sweep (plan §5.3): the initial tip was a hardcoded English
    // literal ("Emebala Chat (Active) - KO -> EN"). Build it from the same
    // localized pieces UpdateStatus uses, against the initial state members,
    // so the very first hover already honors the active UI locale. (Create()
    // runs after I18n::Initialize in wWinMain.)
    // W1 (R1-22): same composer, so the first hover already carries the engine
    // + auto-send segments the later UpdateStatus tips carry.
    const std::wstring engine_label = ToUtf16(TrayEngineLabel(active_engine_));
    const std::wstring src_label = I18n::GetLanguageDisplayName(src_code_);
    const std::wstring tgt_label = I18n::GetLanguageDisplayName(tgt_code_);
    const std::wstring auto_send_label = I18n::Get(StringId::MenuAutoSend);
    const std::wstring tip = ComposeTrayTip(TrayTipParts{
        I18n::Get(StringId::TooltipTitle),
        I18n::Get(StringId::BadgeActive),
        engine_label,
        src_label,
        tgt_label,
        auto_send_label,
        auto_send_});
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);

    return ::Shell_NotifyIconW(NIM_ADD, &nid_) == TRUE;
}

// R6 Phase 6: mirror of the persisted config.ui_language for the submenu
// check mark. The context menu itself rebuilds on every ShowContextMenu, so
// no invalidation is required here.
// 261209_0001 U8: locked store; a still-pending status snapshot is patched so
// an in-flight hook refresh can never resurrect a stale UI-language value at
// the next apply.
void SystemTray::SetUiLanguage(std::string_view persisted_code) {
    std::lock_guard<std::mutex> lk(display_mu_);
    ui_language_ = persisted_code;
    if (pending_valid_) {
        pending_.ui_language = ui_language_;
    }
}

// 261209_0001 U8 (W1 test seam definition; declared in tray.hpp): the tip
// UpdateStatus last composed, stored as a locked copy. The returned view
// addresses a per-thread copy — valid until this thread's NEXT TipTextForTest
// call — so a reader thread (the writer/reader stress in
// tray_display_snapshot_tests) can never race a writer's last_tip_ store.
std::wstring_view SystemTray::TipTextForTest() const {
    std::lock_guard<std::mutex> lk(display_mu_);
    thread_local std::wstring tip_copy;
    tip_copy = last_tip_;
    return tip_copy;
}

void SystemTray::SetOnThemeSelectCallback(ThemeSelectCallback cb) {
    on_theme_select_ = std::move(cb);
    callbacks_.on_select_theme = on_theme_select_;
}

void SystemTray::SetUiTheme(std::string_view theme_key) {
    std::lock_guard<std::mutex> lk(display_mu_);
    ui_theme_ = ui::ThemeIdToKey(ui::ParseThemeId(theme_key));
    if (pending_valid_) {
        pending_.ui_theme = ui_theme_;
    }
}

// 261108_0002 (WS3): mirror of AppConfig::back_translation_enabled for the
// "역번역 플로팅 표시" check mark (same lazy-rebuild contract as
// SetUiLanguage - ShowContextMenu re-reads this on every open).
// 261209_0001 U8: locked store + pending patch (same contract as
// SetUiLanguage).
void SystemTray::SetBackTranslationEnabled(bool enabled) {
    std::lock_guard<std::mutex> lk(display_mu_);
    back_translation_enabled_ = enabled;
    if (pending_valid_) {
        pending_.back_translation_enabled = enabled;
    }
}

// V10F (261122_0002 P3-C1): the settings-hub seam. Pure state store, exactly
// like the ui-language / back-translation setters above: no HWND, no shell, so
// it is safe on a non-Created tray (main.cpp wires it once at startup, before
// the message loop, and the row it feeds is only built on menu open).
void SystemTray::SetOpenSettingsHubCallback(std::function<void()> cb) {
    open_settings_hub_ = std::move(cb);
}

// V10F (P3-C1): the external half of the recent-language MRU (see tray.hpp).
// Same pure store: the rule lives in RememberRecentLanguage.
// 261209_0001 U8: locked — the menu build takes its own locked copy, and this
// seam can run on the GUI thread at any time relative to it.
void SystemTray::NoteRecentLanguage(const std::string& code) {
    std::lock_guard<std::mutex> lk(display_mu_);
    RememberRecentLanguage(recent_languages_, code);
}

void SystemTray::RefreshTheme() {
    {
        std::lock_guard<std::mutex> lk(display_mu_);
        ui_theme_ = ui::ThemeIdToKey(ui::GetActiveThemeId());
        if (pending_valid_) {
            pending_.ui_theme = ui_theme_;
        }
    }
    if (hCurrentIcon_) {
        ::DestroyIcon(hCurrentIcon_);
    }
    hCurrentIcon_ = CreateStatusIcon(is_active_);
    nid_.hIcon = hCurrentIcon_;
    if (nid_.hWnd) {
        ::Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
}

void SystemTray::Destroy() {
    // 261209_0001 U8: lock; flag teardown; drop any pending snapshot WITHOUT
    // applying it (the shell icon is about to be deleted, so a late GUI apply
    // must not NIM_MODIFY a deleted icon); detach nid_ from the window under
    // the lock. The shell calls themselves happen after the unlock — Destroy
    // runs on the GUI thread at shutdown, and nid_ is GUI-owned, so the local
    // copy below is race-free.
    NOTIFYICONDATAW nid_to_delete = nid_;
    const bool have_shell_icon = (nid_.hWnd != nullptr);
    {
        std::lock_guard<std::mutex> lk(display_mu_);
        destroyed_ = true;
        pending_valid_ = false;
        nid_.hWnd = nullptr;
    }
    if (have_shell_icon) {
        ::Shell_NotifyIconW(NIM_DELETE, &nid_to_delete);
    }
    if (hCurrentIcon_) {
        ::DestroyIcon(hCurrentIcon_);
        hCurrentIcon_ = nullptr;
    }
}

void SystemTray::SetEngineMenuResolver(std::function<EngineMenuView()> resolver) {
    resolver_ = std::move(resolver);
}

// 261209_0001 U8 (errata 14.4): builds the incoming snapshot from the NEWEST
// coherent state — a still-pending snapshot wins over the committed members —
// so a hook-thread burst preserves the GUI-resolved engine stem (and the
// ui_language/ui_theme/back-translation the caller does not carry) even when
// the GUI apply has not run yet. Caller must hold display_mu_.
TrayDisplaySnapshot SystemTray::CurrentDisplaySnapshotLocked() const {
    TrayDisplaySnapshot snapshot;
    snapshot.active = is_active_;
    snapshot.active_engine = active_engine_;
    snapshot.src_code = src_code_;
    snapshot.tgt_code = tgt_code_;
    snapshot.drag_src_code = drag_src_code_;
    snapshot.drag_tgt_code = drag_tgt_code_;
    snapshot.auto_send = auto_send_;
    snapshot.sound_enabled = sound_enabled_;
    snapshot.badge_visible = badge_visible_;
    snapshot.back_translation_enabled = back_translation_enabled_;
    snapshot.ui_language = ui_language_;
    snapshot.ui_theme = ui_theme_;
    return snapshot;
}

void SystemTray::UpdateStatus(
    bool active,
    std::string_view active_engine,
    std::string_view src_code,
    std::string_view tgt_code,
    std::string_view drag_src_code,
    std::string_view drag_tgt_code,
    bool auto_send,
    bool sound_enabled,
    bool badge_visible
) {
    // 261209_0001 U8: cross-thread producers (the hook/fx F9 / Ctrl+Shift+Enter
    // / Ctrl+F9 refresh paths) and the GUI refresh_tray() funnel into ONE
    // discipline:
    //   1. Build an immutable-by-value snapshot, preserving the fields
    //      UpdateStatus does not carry (errata 14.4: an EMPTY active_engine
    //      keeps the current stem - the R2-5 contract; ui_language/ui_theme/
    //      back_translation keep the current values).
    //   2. Store it in the mutex-guarded pending slot as the single latest
    //      value (latest-wins coalescing: N rapid refreshes leave exactly one
    //      pending snapshot).
    //   3. Wake the GUI thread: synchronous ApplyPendingStatus when already
    //      on it, else a value-free PostMessageW. The pending snapshot is NOT
    //      cleared on a failed post, so nothing is lost (the next refresh or
    //      apply replays it).
    // UpdateStatus therefore never touches the notification icon data, the
    // current icon handle or the shell notification API from a worker thread
    // (the pre-U8 synchronous explorer.exe icon RPC was exactly the
    // cross-thread Win32-handle violation this unit removes).
    TrayDisplaySnapshot snapshot;
    std::wstring tip;
    std::string log_engine;
    bool icon_changed = false;
    HWND wake_hwnd = nullptr;
    bool wake_on_gui = false;
    {
        std::lock_guard<std::mutex> lk(display_mu_);
        const TrayDisplaySnapshot committed = CurrentDisplaySnapshotLocked();
        icon_changed = (committed.active != active);
        snapshot = pending_valid_ ? pending_ : committed;
        snapshot.active = active;
        if (!active_engine.empty()) {
            snapshot.active_engine = std::string(active_engine);
        }
        snapshot.src_code = std::string(src_code);
        snapshot.tgt_code = std::string(tgt_code);
        // REQ-025: drag pair feeds ONLY the "번역툴팁" submenu check marks; the
        // hover tip below intentionally keeps displaying the type pair.
        snapshot.drag_src_code = std::string(drag_src_code);
        snapshot.drag_tgt_code = std::string(drag_tgt_code);
        snapshot.auto_send = auto_send;
        snapshot.sound_enabled = sound_enabled;
        snapshot.badge_visible = badge_visible;
        // errata 14.4: ui_language / ui_theme / back_translation_enabled are
        // NOT UpdateStatus arguments; they ride the base snapshot unchanged.
        // Snapshot + tip composition read the same locked state, so a reader
        // can never observe a tip pairing one call's engine with another
        // call's pair codes.
        tip = ComposeTrayTipForSnapshot(snapshot);
        if (destroyed_) {
            // Post-shutdown refresh: the shell icon is gone; keep the stored
            // tip/members at their last live value (same end state as the old
            // NIM_MODIFY into a deleted icon).
            return;
        }
        pending_ = std::move(snapshot);
        pending_valid_ = true;
        last_tip_ = tip;
        wake_hwnd = hOwner_;
        wake_on_gui = (::GetCurrentThreadId() == gui_thread_id_);
        // The diagnostic below reads the string_view arguments and this local
        // copy only — never the members — so nothing here leaks the lock.
        log_engine = pending_.active_engine;
    }
    if (diag::ContentLoggingEnabled()) {
        DIAG_LOG("UI", "tray_update active=%d engine=%s src=%s tgt=%s drag_src=%s drag_tgt=%s auto_send=%d icon_changed=%d",
                 active ? 1 : 0, log_engine.c_str(),
                 std::string(src_code).c_str(), std::string(tgt_code).c_str(),
                 std::string(drag_src_code).c_str(), std::string(drag_tgt_code).c_str(),
                 auto_send ? 1 : 0, icon_changed ? 1 : 0);
    } else {
        DIAG_LOG("UI", "tray_update active=%d engine=%s src_len=%zu tgt_len=%zu drag_src_len=%zu drag_tgt_len=%zu auto_send=%d icon_changed=%d",
                 active ? 1 : 0, log_engine.c_str(),
                 src_code.size(), tgt_code.size(),
                 drag_src_code.size(), drag_tgt_code.size(),
                 auto_send ? 1 : 0, icon_changed ? 1 : 0);
    }
    if (wake_on_gui) {
        // refresh_tray() on the GUI thread: the tip/checks are current the
        // moment UpdateStatus returns (the pre-U8 synchronous behavior).
        ApplyPendingStatus();
        return;
    }
    if (wake_hwnd) {
        if (!::PostMessageW(wake_hwnd, WM_TRAY_APPLY_STATUS, 0, 0)) {
            // Post failure retains pending_: the next refresh or GUI-side
            // apply still picks the snapshot up (latest-wins; nothing lost).
            DIAG_LOG("UI", "tray_status_wakeup_post_failed gle=%lu",
                     static_cast<unsigned long>(::GetLastError()));
        }
    }
}

// 261209_0001 U8: the GUI-thread commit of the pending snapshot (the
// WM_TRAY_APPLY_STATUS consumer; also invoked synchronously from a GUI-thread
// UpdateStatus and at the top of ShowContextMenu so a menu never renders a
// stale row). Sole owner of nid_/hCurrentIcon_/Shell_NotifyIcon.
void SystemTray::ApplyPendingStatus() {
    TrayDisplaySnapshot snapshot;
    std::wstring tip;
    bool icon_changed = false;
    {
        std::lock_guard<std::mutex> lk(display_mu_);
        if (!pending_valid_) {
            return; // coalesced wake-up or a late post after Destroy: no-op.
        }
        snapshot = std::move(pending_);
        pending_valid_ = false;
        // The shell tip is recomposed from the SAME committed snapshot (not
        // the drained members), so nid_.szTip and last_tip_ stay in lockstep.
        tip = ComposeTrayTipForSnapshot(snapshot);
        icon_changed = (is_active_ != snapshot.active);
        is_active_ = snapshot.active;
        active_engine_ = snapshot.active_engine;
        src_code_ = std::move(snapshot.src_code);
        tgt_code_ = std::move(snapshot.tgt_code);
        drag_src_code_ = std::move(snapshot.drag_src_code);
        drag_tgt_code_ = std::move(snapshot.drag_tgt_code);
        auto_send_ = snapshot.auto_send;
        sound_enabled_ = snapshot.sound_enabled;
        badge_visible_ = snapshot.badge_visible;
        back_translation_enabled_ = snapshot.back_translation_enabled;
        ui_language_ = std::move(snapshot.ui_language);
        // The theme member is owned by the theme setters / dispatch; a status
        // snapshot carries the base value only, so apply it verbatim.
        ui_theme_ = std::move(snapshot.ui_theme);
    }
    // ---- shell side (GUI thread only; nid_/HICON ownership lives here) ----
    if (icon_changed) {
        if (hCurrentIcon_) {
            ::DestroyIcon(hCurrentIcon_);
        }
        hCurrentIcon_ = CreateStatusIcon(is_active_);
        nid_.hIcon = hCurrentIcon_;
    }
    // W1 (R1-22): the hover tip answers "which engine / which pair / is
    // auto-send on?" without opening any submenu. Composition (and the szTip
    // 128-wchar budget) lives in the pure ComposeTrayTip helper so both the
    // drop order and the cap are unit-tested headlessly; the engine segment
    // uses the SHORT token because the localized MenuEngine* rows are full
    // sentences (research §8 residual risk 1).
    // Defensive: ComposeTrayTip already caps at kTrayTipMaxChars, _TRUNCATE
    // keeps the copy safe even if that invariant is ever broken.
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    if (nid_.hWnd) {
        ::Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
}

// 261209_0001 U8: the whole build below reads ONLY the locked snapshot copies
// declared here. The locals intentionally keep the legacy member spellings
// (is_active_, src_code_, ui_language_, ...) so the menu code is unchanged
// line-for-line and the pinned structural tokens keep matching; every one of
// them is a by-value copy taken under display_mu_ — the live members are
// never read here. C4458 (local hides class member) is suppressed for exactly
// this scope.
#pragma warning(push)
#pragma warning(disable: 4458)
void SystemTray::ShowContextMenu() {
    // A menu never renders a stale row: commit the newest pending status
    // FIRST (the hook/fx wake-up may still be in flight), then copy.
    ApplyPendingStatus();
    TrayDisplaySnapshot snap;
    std::vector<std::string> recent_languages;
    {
        std::lock_guard<std::mutex> lk(display_mu_);
        snap = CurrentDisplaySnapshotLocked();
        recent_languages = recent_languages_;
    }
    const bool is_active_ = snap.active;
    const std::string src_code_ = snap.src_code;
    const std::string tgt_code_ = snap.tgt_code;
    const std::string drag_src_code_ = snap.drag_src_code;
    const std::string drag_tgt_code_ = snap.drag_tgt_code;
    const bool auto_send_ = snap.auto_send;
    const bool sound_enabled_ = snap.sound_enabled;
    const bool badge_visible_ = snap.badge_visible;
    const bool back_translation_enabled_ = snap.back_translation_enabled;
    const std::string ui_language_ = snap.ui_language;
    // (active_engine_ / ui_theme_ are deliberately NOT shadowed: the menu
    // build never reads them — the engine submenu derives at open and the
    // theme rows read the active theme id — and the SelectTheme dispatch
    // writes the member explicitly under the lock.)

    TrayMenuHandles menu_handles;
    HMENU hMenu = menu_handles.Create();
    if (!hMenu) return;

    // 261209_0001 U1: every actionable row is registered before it is appended.
    TrayCommandTable commands;
    const auto append_legacy_fixed = [&](HMENU menu, UINT flags, UINT id, const wchar_t* text) {
        const UINT issued = commands.IssueFixed(id, FixedTrayCommand(id));
        if (issued == 0) {
            DIAG_LOG("UI", "tray_command_issue_failed preferred_id=%lu", id);
            return false;
        }
        return menu_handles.AppendMenu(menu, flags, issued, text);
    };
    const auto append_fixed = append_legacy_fixed;
    const auto append_typed_fixed = [&](HMENU menu, UINT flags, UINT id,
                                        const wchar_t* text, const TrayCommand& command) {
        const UINT issued = commands.IssueFixed(id, command);
        if (issued == 0) {
            DIAG_LOG("UI", "tray_command_issue_failed preferred_id=%lu", id);
            return false;
        }
        return menu_handles.AppendMenu(menu, flags, issued, text);
    };
    const auto append_dynamic = [&](HMENU menu, UINT flags, const TrayCommand& command,
                                    const wchar_t* text) {
        const UINT issued = commands.IssueDynamic(command);
        if (issued == 0) {
            DIAG_LOG("UI", "tray_command_issue_failed preferred_id=0");
            return false;
        }
        return menu_handles.AppendMenu(menu, flags, issued, text);
    };
    const auto fail = [](const char* stage) {
        DIAG_LOG("UI", "tray_menu_build_failed stage=%s", stage);
    };

    // ---- F0. status + pair summary (top row) ----------------------------
    // W1 (R1-22): the top row carries the TYPE pair as well, so the pair is
    // readable without hovering the icon or opening any submenu:
    // "상태: 활성 (F9: 일시 정지) · 자동 감지 → 영어" (research shape
    // "상태: … · KO → EN"; display names via GetLanguageDisplayName, zero new
    // i18n keys).
    // V10F (261122_0002 P3-C1, UX-1 Option B): this is row F0 of the ten-row
    // slim menu. Everything below is built FIRST (the submenus are handles) and
    // appended in VISUAL order, because a menu's display order is its append
    // order while the build order has to satisfy data dependencies (the engine
    // view feeds the language views, which feed the pair submenus).
    const std::wstring statusLabel = ComposeTrayStatusLabel(
        is_active_ ? I18n::Get(StringId::MenuStatusActive)
                   : I18n::Get(StringId::MenuStatusPaused),
        I18n::GetLanguageDisplayName(src_code_),
        I18n::GetLanguageDisplayName(tgt_code_));
    if (!append_fixed(hMenu, MF_STRING | (is_active_ ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_STATUS, statusLabel.c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendMenu(hMenu, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }

    // ---- F6. settings container (created here, filled by the blocks below)
    // V10F (UX-1 Option B): the six legacy settings commands - the UI-language
    // submenu, the theme submenu, the three toggles (sound / badge /
    // autostart) - plus the two "내 언어" dialog rows collapse into ONE
    // submenu. Every pre-V10F command id survives verbatim (the four ids
    // pinned by tests included); only their DEPTH changed. The container's
    // first row is the settings-hub entry main.cpp wave B wires through
    // SetOpenSettingsHubCallback.
    //
    // 261122_0002 Phase-3 i18n micro-pass: the dedicated MenuSettings id
    // ("환경설정" / "Settings") landed in all 89 tables, so both the container
    // title and the hub row draw it (the P3-C1 I18N REQUEST is closed).
    HMENU hSettingsMenu = menu_handles.Create();
    if (!hSettingsMenu) { fail("create"); return; }
    {
        std::wstring hubLabel = I18n::Get(StringId::MenuSettings);
        hubLabel += L"\u2026";
        if (!append_fixed(hSettingsMenu, MF_STRING, ID_TRAY_SETTINGS_HUB, hubLabel.c_str())) {
            fail("append");
            return;
        }
        if (!menu_handles.AppendMenu(hSettingsMenu, MF_SEPARATOR, 0, nullptr)) {
            fail("append");
            return;
        }
    }

    // ---- F3. engine submenu (built here, appended in visual order) ------
    // REQ-056 (derive-at-open): the submenu's config-derived values are
    // resolved NOW, at menu build time, from main.cpp (the single authority)
    // — the tray keeps no cached copies, so no push path can go stale (the
    // 260922 session's F9 stem-clobber and check-mark bugs both lived in those
    // caches). Without a resolver the defaults render Google checked, keep the
    // single-view ghost (is_auto false) and show no user-model entry (engine
    // submenu degenerates to built-ins + manager).
    const EngineMenuView view = resolver_ ? resolver_() : EngineMenuView{};
    const int pref = view.preferred_engine;
    // 261116_0003 P6a fix round r2 (PR6-07): index 0 covers BOTH "google" and
    // "auto", but only an explicitly persisted "auto" lets the router serve a
    // HyMt2-only pin (a persisted "google" latches active_type_ = Google in
    // RefreshActiveEngine, engine.cpp:313-315, and Translate() consults the
    // plan only under active == LocalLlama, engine.cpp:685-691). The token
    // therefore scopes the composed ghost gate below to auto.
    const bool is_auto = view.is_auto;
    // 261116_0003 P6a fix round r4 (PR6-19): the availability half, the
    // router's OWN HostCouldServeFor (engine.cpp:288-290) = enabled + the host
    // binary present. Its binary half is a LIVE probe while the router's local
    // leg is the LATCHED active_type_ (refreshed only in RefreshActiveEngine,
    // engine.cpp:304), so a binary that appears after the last refresh reads
    // TRUE here while Auto still routes Google and the ghost stays suppressed
    // in that window (the one divergence direction, scoped in tray.hpp's
    // rationale). Under auto with the host absent at the last refresh the
    // router picks Google (engine.cpp:357-359) and never consults the routing
    // plan, so a HyMt2-only pin is honored by NO leg and the truthful ghost
    // must SHOW.
    // (Copied into a local because the language-menu lambda's own `view`
    // parameter — the registry language view — shadows this EngineMenuView.)
    const bool local_host_available = view.local_host_available;
    const std::string user_model_stem = view.user_model_stem;
    HMENU hEngineMenu = menu_handles.Create();
    if (!hEngineMenu) { fail("create"); return; }
    // REQ-045 P4-3 + REQ-046 P4-2 (Rev2 §B-3): flat 4-way check (0 = Google,
    // 1 = Local, 2 = OpenAI, 3 = 사용자 선택(.gguf)). The nested POPUP from
    // REQ-045 P4-5 is replaced by a CHECKABLE engine entry (the state the
    // user actually selects) plus a separate always-active file-picker row.
    if (!append_fixed(hEngineMenu, MF_STRING | (pref == 0 ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_ENGINE_GOOGLE, I18n::Get(StringId::MenuEngineGoogle).c_str())) {
        fail("append");
        return;
    }
    const std::wstring local_engine_label = FormatLocalEngineMenuLabel(
        I18n::Get(StringId::MenuEngineLocal), view.local_model_identity);
    if (!append_fixed(hEngineMenu, MF_STRING | (pref == 1 ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_ENGINE_LOCAL, local_engine_label.c_str())) {
        fail("append");
        return;
    }
    if (!append_fixed(hEngineMenu, MF_STRING | (pref == 2 ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_ENGINE_OPENAI, I18n::Get(StringId::MenuEngineOpenAi).c_str())) {
        fail("append");
        return;
    }

    // REQ-047 U1 (designer 164500 §1.2 Layer 3, decision #1): visual boundary
    // between the "built-in engines" group (Google / Built-in Local / OpenAI)
    // and the "user-provided model" group below. A separator is NOT a menu
    // item — the 4-way radio contract (REQ-046) and the 2010~2014 ID band
    // are untouched.
    if (!menu_handles.AppendMenu(hEngineMenu, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }

    // REQ-050 (user items 3-1 + 3-2): the checkable 사용자 선택(.gguf) entry
    // is appended ONLY while a user model is registered — the stem the
    // resolver just derived (REQ-056; main.cpp resolves it from the registry
    // at this moment) non-empty. Nothing registered -> the submenu shows just
    // the manager row below. While registered, the " - <stem>" suffix rides
    // the label REGARDLESS of the checked engine: the old code appended the
    // suffix only at pref==3, so switching to another engine made the entry
    // read like nothing was registered. The frozen REQ-046 radio contract is
    // untouched (same ID, same 4-way check mark, conditional append), and the
    // localized "(미등록)" placeholder is gone together with the always-append
    // entry.
    if (!user_model_stem.empty()) {
        std::wstring user_gguf_label = I18n::Get(StringId::MenuEngineUserGguf);
        user_gguf_label += L" - " + ToUtf16(user_model_stem);
        if (!append_fixed(hEngineMenu,
                     MF_STRING | (pref == 3 ? MF_CHECKED : MF_UNCHECKED),
                     ID_TRAY_ENGINE_USER_GGUF, user_gguf_label.c_str())) {
            fail("append");
            return;
        }
    }
    // REQ-050: the former two plain rows — "다른 .gguf 모델 등록…"
    // (ID_TRAY_BROWSE_GGUF) and "모델 관리…" (ID_TRAY_MANAGE_GGUF) — are merged
    // into ONE manager row. The manager window offers both add methods
    // ([파일에서 추가…] routes into the exact file-picker registration
    // pipeline; [Hugging Face에서 추가…] downloads from a resolve URL) above
    // the registered-model list (rename/delete). PLAIN item (it opens a
    // dialog; no check geometry), sitting below the separator in the
    // user-model group. With no model registered this row is the ONLY
    // user-model entry in the submenu (REQ-050 3-1); main.cpp's INV-B3 guard
    // keeps the deferred manager open as a defensive path for a config/stem
    // desync (deferred via WM_APP+0x501 like this row's dispatch below).
    if (!append_fixed(hEngineMenu, MF_STRING, ID_TRAY_MANAGE_GGUF,
                 I18n::Get(StringId::MenuManageGgufModels).c_str())) {
        fail("append");
        return;
    }
    // REQ-060: the load-mode settings row sits BELOW the manager row (the
    // mockup-tray-menu.png order). PLAIN entry row — no check mark by design
    // (it opens a dialog; the 4-way radio contract is untouched).
    if (!append_fixed(hEngineMenu, MF_STRING, ID_TRAY_ENGINE_LOAD_SETTINGS,
                 I18n::Get(StringId::EngineLoadSettingsMenuRow).c_str())) {
        fail("append");
        return;
    }
    // V10F (261122_0002 P3-C1, UX-1 Option B): the OpenAI row SPLIT. The radio
    // item above (ID_TRAY_ENGINE_OPENAI, frozen id + check mark) is now the
    // INSTANT engine switch; this PLAIN row is the settings dialog, so a user
    // who already has a profile can switch without a modal and a user who
    // wants to edit the base URL / key / model still has a one-click path.
    // Reuses StringId::OpenAiSettingsAction ("OpenAI 호환 엔진 설정…", the
    // tray/settings entry id the REQ-045 batch landed), so no new string and
    // no new id band: 2017 sits in the free 2017..2019 window. Unset callback
    // falls back to on_select_engine(2) in the dispatch below, i.e. exactly
    // today's behavior, so this row is live before wave B splits the radio.
    if (!append_fixed(hEngineMenu, MF_STRING, ID_TRAY_OPENAI_SETTINGS,
                 I18n::Get(StringId::OpenAiSettingsAction).c_str())) {
        fail("append");
        return;
    }
    // V10F (UX-1 Option B): the engine row is appended to hMenu in VISUAL order
    // with the rest of the slim menu (see the append block below) - the
    // submenu handle is built here because the language views below read
    // `pref` and the resolver view.

    // 2b. R6 Phase 6 (plan §5.4) + 261119_0001 U4 (UI-language-89 phase 2,
    // architect-pick.md "Search-row command ID" + "Current-locale signal in
    // closed menu"): the UI-language submenu is a TWO-ROW launcher now — the
    // flat endonym band is retired (89 locales can never fit it, and its
    // would-be 2301..2389 range collided with the theme band 2381..2383):
    //   [✓] Auto        ID_TRAY_UILANG_AUTO, logic UNCHANGED: the check mark
    //                   tracks the PERSISTED config value (ui_language_), not
    //                   the resolved locale, so "auto" stays visibly selected
    //                   while it follows the OS language;
    //   ─── separator ───
    //   검색…           ID_TRAY_UILANG_SEARCH, the SAME label idiom as the four
    //                   translation "검색…" rows (StringId::MenuSearchLangs, so
    //                   zero new i18n keys): it opens the shared searchable
    //                   picker through the REQ-047 D3 deferred open dispatched
    //                   below. The UI-locale pool, its search, its AUTO row and
    //                   its ordering all live in the picker.
    // The submenu TITLE carries the active locale's endonym — "UI 언어 (한국어)"
    // while a concrete selector locale is active, and the plain title for
    // auto/empty and for any unknown persisted value (never a row the selector
    // does not offer). The endonym is DATA (UiLocaleEntry::native_name), so no
    // new StringId is involved, and the lookup reuses the selector list plus
    // the exact equality test the retired per-row check marks used.
    HMENU hUiLangMenu = menu_handles.Create();
    if (!hUiLangMenu) { fail("create"); return; }
    const bool autoChecked = (ui_language_ == "auto" || ui_language_.empty());
    language_palette::PickerInit ui_lang_req;
    ui_lang_req.surface = language_palette::PickerSurface::TrayUiLanguage;
    ui_lang_req.role = language_palette::PickerRole::Source;
    ui_lang_req.engine = LanguageEngine::Auto;
    ui_lang_req.source_code =
        I18n::LocaleToString(I18n::StringToLocale(autoChecked ? "auto" : ui_language_));
    // 261209_0001 U9: ui_lang_req.user_languages is deliberately left EMPTY -
    // the UI-locale picker never offers the translation user-language rows.

    std::wstring uiLangTitle = I18n::Get(StringId::MenuUiLanguage);
    for (const UiLocaleEntry& entry : GetSupportedUiLocales()) {
        if (!autoChecked && ui_language_ == I18n::LocaleToString(entry.locale)) {
            uiLangTitle += L" (";
            uiLangTitle += entry.native_name;
            uiLangTitle += L")";
            break;
        }
    }
    {
        TrayCommand ui_auto;
        ui_auto.kind = TrayCommand::Kind::SetUiLanguage;
        ui_auto.payload = "auto";
        if (!append_typed_fixed(hUiLangMenu, MF_STRING | (autoChecked ? MF_CHECKED : MF_UNCHECKED),
                           ID_TRAY_UILANG_AUTO, I18n::Get(StringId::MenuUiLanguageAuto).c_str(), ui_auto)) {
            fail("append");
            return;
        }
        if (!menu_handles.AppendMenu(hUiLangMenu, MF_SEPARATOR, 0, nullptr)) {
            fail("append");
            return;
        }
        TrayCommand ui_search;
        ui_search.kind = TrayCommand::Kind::OpenPicker;
        ui_search.picker = ui_lang_req;
        if (!append_typed_fixed(hUiLangMenu, MF_STRING, ID_TRAY_UILANG_SEARCH,
                           I18n::Get(StringId::MenuSearchLangs).c_str(), ui_search)) {
            fail("append");
            return;
        }
    }
    // V10F (UX-1 Option B): the UI-language submenu is a row of the settings
    // container now (row F6), not of the top level. Its build block above is
    // byte-identical - only the parent menu changed, so every P6-U4 pin over
    // the Auto/separator/검색… shape and the endonym title still reads true.
    if (!menu_handles.AppendPopup(hSettingsMenu, hUiLangMenu, uiLangTitle.c_str())) {
        fail("append");
        return;
    }

    // 2c. UI Theme selector submenu (Fluent Craft / Warm Editorial / Refined Monolith)
    const I18nStrings i18n_ = I18n::GetThemeStrings();
    HMENU hThemeMenu = menu_handles.Create();
    if (!hThemeMenu) { fail("create"); return; }
    {
        const ui::ThemeId activeThemeId = ui::GetActiveThemeId();
        if (!append_fixed(hThemeMenu,
                     MF_STRING | (activeThemeId == ui::ThemeId::Fluent ? MF_CHECKED : MF_UNCHECKED),
                     kCmdThemeFluent, i18n_.theme_fluent.c_str())) {
            fail("append");
            return;
        }
        if (!append_fixed(hThemeMenu,
                     MF_STRING | (activeThemeId == ui::ThemeId::Editorial ? MF_CHECKED : MF_UNCHECKED),
                     kCmdThemeEditorial, i18n_.theme_editorial.c_str())) {
            fail("append");
            return;
        }
        if (!append_fixed(hThemeMenu,
                     MF_STRING | (activeThemeId == ui::ThemeId::Monolith ? MF_CHECKED : MF_UNCHECKED),
                     kCmdThemeMonolith, i18n_.theme_monolith.c_str())) {
            fail("append");
            return;
        }
    }
    // V10F (UX-1 Option B): the theme picker joins the settings container
    // (row F6). The three kCmdTheme* command ids are untouched, so the theme
    // dispatch arm below and main.cpp's apply_theme_change wiring are too.
    if (!menu_handles.AppendPopup(hSettingsMenu, hThemeMenu, i18n_.menu_ui_theme.c_str())) {
        fail("append");
        return;
    }

    // 3+4. REQ-025 (Phase A §2.1.A3-25): the language pickers are grouped into
    // TWO contexts so typing-translation and drag-tooltip translations can use
    // different source/target pairs:
    //   키보드타이핑 (type)  > 출발언어 / 도착언어
    //   번역툴팁   (drag)   > 출발언어 / 도착언어
    // 261209_0001 U1: every row below receives a fresh typed command id.
    // Submenu entry texts reuse MenuSourceLang/MenuTargetLang per the plan.
    // 261116_0003 P6 (language-menu redesign, plan §5 P6 + D3): the four
    // language menus build from the ACTIVE ENGINE's registry view instead of
    // the global lists — GetLanguagesForEngine(TrayLanguageEngineFor(pref),
    // include_auto), include_auto=true on the two SOURCE menus (AUTO stays a
    // first-class source setting), false on the two TARGET menus (AUTO can
    // never be a translation target). P9b-2 (below) layers the "내 언어" merge
    // on the same views: BuildLanguageMenuView wraps that call, so the view
    // locals are the build-time AND dispatch-time payload. Their row POINTERS
    // reference config.cpp's immutable statics; the wrapping vectors are
    // locals, and every payload is copied into its typed command at build time.
    //
    // Menu shape per designer §4.1 + plan §4: the "검색…" row (MenuSearchLangs,
    // typed OpenPicker id) first, a separator, then only when the engine does
    // NOT offer the menu's current value — the pinned-absent GHOST row
    // (greyed + checked: the "설정 유지됨" contract — the config value is
    // preserved verbatim and still honored raw by the engine adapter, it is
    // just not offered by this engine), then the engine-view rows with their
    // unique typed command ids. The ghost predicate is the picker's OWN
    // tested capability check (PickerState::PinnedAbsentLanguage —
    // phase-note-p5 §5: reuse it, never re-implement the capability check),
    // driven by the SAME PickerInit the search row posts to the deferred open,
    // so the menu and the picker can never disagree about (engine, role,
    // current codes).
    const LanguageEngine menu_engine = TrayLanguageEngineFor(pref);
    // 261116_0003 P9b-2 (plan §3 D5 + §4 Phase 3): the D5/D7 merge is the only
    // menu data source now. BuildLanguageMenuView returns the engine's registry
    // rows PLUS the "내 언어" group (the local Hy-MT2 view never carries one,
    // D7; Google carries only entries whose code is Google-servable; the
    // free-form engines carry every entry), and removes every registry row a
    // user entry claimed, so a language renders once per menu. The merge is
    // authoritative: this surface adds no filtering of its own.
    // The views are LOCALS alive across TrackPopupMenuEx because the group's
    // rows point into `users` (the resolver's copy) and every dispatch lookup
    // indexes these SAME vectors the menu was built from (the P6 build-time
    // payload discipline: never re-fetch a different list between build and
    // dispatch).
    const std::vector<UserLanguage>& users = view.user_languages;
    const LanguageMenuView srcMenu =
        BuildLanguageMenuView(menu_engine, /*include_auto=*/true, users);
    const LanguageMenuView tgtMenu =
        BuildLanguageMenuView(menu_engine, /*include_auto=*/false, users);

    std::string normSrc = NormalizeLanguageCode(src_code_);
    std::string normTgt = NormalizeLanguageCode(tgt_code_);
    std::string normDragSrc = NormalizeLanguageCode(drag_src_code_);
    std::string normDragTgt = NormalizeLanguageCode(drag_tgt_code_);

    // The four (surface, role) picker requests, latched at menu-build time.
    // They drive BOTH the ghost probes below AND the REQ-047 D3 deferred open
    // in the dispatch. The request INTENTIONALLY SNAPSHOTS the build-time
    // pair: the menu is modal, so the dispatch path cannot re-derive the
    // values (one request object per menu) — and while the hook thread's
    // tray_.UpdateStatus CAN land mid-menu (261209_0001 U8: it stores a new
    // PENDING snapshot; the committed members change only at the next GUI
    // apply), that only affects the NEXT build; it never rewrites this
    // in-flight snapshot
    // (261116_0003 P6a fix round, PR6-03d — the earlier "nothing can change
    // the pair" claim was too absolute).
    const auto make_picker_request = [&](language_palette::PickerSurface surface,
                                         language_palette::PickerRole role,
                                         const std::string& src,
                                         const std::string& tgt) {
        language_palette::PickerInit req;
        req.surface = surface;
        req.role = role;
        req.engine = menu_engine;
        // 261209_0001 L-02/L-08: PickerInit seeds through the shared
        // language_palette::PickerSeedFromStored conditional rule - a
        // registered user language (including code-less user names) keeps its
        // raw stored spelling, registry tokens keep the normalized seed -
        // while normalized display checks stay separate.
        req.source_code = language_palette::PickerSeedFromStored(users, src);
        req.target_code = language_palette::PickerSeedFromStored(users, tgt);
        // 261209_0001 U9 (main integration): all four translation-role
        // requests carry the SAME merged user-language view the menus were
        // built from (view.user_languages), so the picker offers the user's
        // custom rows exactly like the menu does. The UI-language request
        // (ui_lang_req above) deliberately stays EMPTY - user languages are
        // translation targets and never UI locales.
        req.user_languages = users;
        return req;
    };
    const language_palette::PickerInit typing_src_req =
        make_picker_request(language_palette::PickerSurface::TrayTyping,
                            language_palette::PickerRole::Source, src_code_, tgt_code_);
    const language_palette::PickerInit typing_tgt_req =
        make_picker_request(language_palette::PickerSurface::TrayTyping,
                            language_palette::PickerRole::Target, src_code_, tgt_code_);
    const language_palette::PickerInit drag_src_req =
        make_picker_request(language_palette::PickerSurface::TrayTooltip,
                            language_palette::PickerRole::Source, drag_src_code_, drag_tgt_code_);
    const language_palette::PickerInit drag_tgt_req =
        make_picker_request(language_palette::PickerSurface::TrayTooltip,
                            language_palette::PickerRole::Target, drag_src_code_, drag_tgt_code_);

    // One builder for all four language submenus (261116_0003 P6): the
    // "검색…" row, a separator, the optional pinned-absent ghost row, then the
    // "내 언어" group (P9b-2, non-empty only where the merge offers user
    // entries), then the engine-view rows, each with its own typed command id.
    const auto build_language_menu = [&](HMENU menu,
                                         const LanguageMenuView& merged,
                                         const std::string& current,
                                         const std::string& current_raw,
                                         const language_palette::PickerInit& ghost_probe) {
        const LanguageInfo* ghost =
            language_palette::PickerState{ghost_probe}.PinnedAbsentLanguage();
        const bool registry_ghost_found = ghost != nullptr;
        if (ghost != nullptr &&
            language_palette::SuppressPinnedAbsentGhost(ghost_probe, pref, is_auto,
                                                        local_host_available)) {
            ghost = nullptr;
        }
        TrayLanguageGhost typed_ghost;
        if (ghost != nullptr) {
            typed_ghost.kind = TrayLanguageGhost::Kind::Registry;
            typed_ghost.code = ghost->code;
        } else if (!registry_ghost_found) {
            if (const UserLanguage* user_ghost =
                    PinnedAbsentUserLanguage(merged, users, current_raw)) {
                typed_ghost.kind = TrayLanguageGhost::Kind::User;
                typed_ghost.label = ToUtf8(ToUtf16(FormatUserLanguageMenuLabel(*user_ghost)));
            }
        }
        TrayMenuPlan plan = BuildTrayLanguageMenuPlan(
            commands, merged, current, current_raw, ghost_probe, typed_ghost,
            view.user_lang_probe_engine, view.user_lang_probe_model,
            view.user_lang_probe_in_flight);
        return plan.AppendTo(menu);
    };

    HMENU hSrcMenu = menu_handles.Create();
    if (!hSrcMenu) { fail("create"); return; }
    if (!build_language_menu(hSrcMenu, srcMenu, normSrc, src_code_, typing_src_req)) {
        fail("language_typing_source");
        return;
    }

    HMENU hTgtMenu = menu_handles.Create();
    if (!hTgtMenu) { fail("create"); return; }
    if (!build_language_menu(hTgtMenu, tgtMenu, normTgt, tgt_code_, typing_tgt_req)) {
        fail("language_typing_target");
        return;
    }

    // ---- recent-language rows: ONE build serves BOTH pair submenus ------
    // V10F (261122_0002 P3-C1): the MRU (tray.hpp) filtered against the LIVE
    // target view the 도착 언어 submenu just rendered, so a row can be neither
    // dead nor ambiguous. Both pairs read the SAME list: the engine view is
    // shared (`menu_engine` above), so the two surfaces offer the same target
    // rows and only their command ids and dispatch callbacks differ - which is
    // exactly the pair the user chose by opening that submenu.
    const std::vector<TrayRecentLanguageRow> recent_rows =
        BuildRecentLanguageRows(recent_languages, tgtMenu.registry,
                                kTrayRecentLanguageCapacity);

    // ---- F1. keyboard-typing pair (row 2) -------------------------------
    // 출발 언어 ▾ (the search row + ghost + "내 언어" + the engine-view registry
    // rows), 도착 언어 ▾ (same shape), the pair Swap, the recent-target block
    // and the 검색… escape hatch that opens the shared picker for this pair's
    // target role (the SAME deferred open the 도착 언어 submenu's first row
    // posts, so the two affordances cannot disagree about which request they
    // latch).
    HMENU hTypingGroup = menu_handles.Create();
    if (!hTypingGroup) { fail("create"); return; }
    if (!menu_handles.AppendPopup(hTypingGroup, hSrcMenu, I18n::Get(StringId::MenuSourceLang).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendPopup(hTypingGroup, hTgtMenu, I18n::Get(StringId::MenuTargetLang).c_str())) {
        fail("append");
        return;
    }
    // W2 (R1-22): the typing pair's Swap row. It USED to sit on the top level;
    // V10F moves it INTO the pair submenu it swaps (the drag pair has had its
    // Swap in its own group since W2). ID, label and the dispatch arm are
    // unchanged, so the AUTO-pivot policy through PlanLanguageSwap still runs
    // exactly as before.
    if (!append_fixed(hTypingGroup, MF_STRING, ID_TRAY_SWAP, I18n::Get(StringId::MenuSwapLangs).c_str())) {
        fail("append");
        return;
    }
    if (!recent_rows.empty()) {
        if (!menu_handles.AppendMenu(hTypingGroup, MF_SEPARATOR, 0, nullptr)) {
            fail("append");
            return;
        }
        // A header is not a command: disabled, id 0 (the "내 언어" header
        // idiom). Rendered only when the block has rows, so an empty MRU costs
        // no orphan header.
        if (!menu_handles.AppendMenu(hTypingGroup, MF_STRING | MF_DISABLED, 0,
                      I18n::Get(StringId::RecentLanguagesHeader).c_str())) {
            fail("append");
            return;
        }
        for (size_t i = 0; i < recent_rows.size(); ++i) {
            const std::wstring item_text = ToUtf16(recent_rows[i].code) + L" - " +
                                           I18n::GetLanguageDisplayName(recent_rows[i].code);
            TrayCommand recent;
            recent.kind = TrayCommand::Kind::SelectLanguage;
            recent.context = LanguageContext::Type;
            recent.role = language_palette::PickerRole::Target;
            recent.payload = recent_rows[i].payload;
            recent.recent_code = recent_rows[i].code;
            if (!append_dynamic(hTypingGroup, MF_STRING, recent, item_text.c_str())) {
                fail("append");
                return;
            }
        }
    }
    if (!menu_handles.AppendMenu(hTypingGroup, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }
    TrayCommand typing_search;
    typing_search.kind = TrayCommand::Kind::OpenPicker;
    typing_search.context = LanguageContext::Type;
    typing_search.role = language_palette::PickerRole::Target;
    typing_search.picker = typing_tgt_req;
    if (!append_dynamic(hTypingGroup, MF_STRING, typing_search,
                   I18n::Get(StringId::MenuSearchLangs).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendPopup(hMenu, hTypingGroup, I18n::Get(StringId::MenuTypingGroup).c_str())) {
        fail("append");
        return;
    }

    // ---- F2. 번역툴팁 pair (row 3) --------------------------------------
    // 261116_0003 P6: same engine-view + 검색…/ghost shape as the type pair
    // above, surface TrayTooltip (the picker's phase-note §3 mapping).
    HMENU hDragSrcMenu = menu_handles.Create();
    if (!hDragSrcMenu) { fail("create"); return; }
    if (!build_language_menu(hDragSrcMenu, srcMenu, normDragSrc, drag_src_code_, drag_src_req)) {
        fail("language_drag_source");
        return;
    }

    HMENU hDragTgtMenu = menu_handles.Create();
    if (!hDragTgtMenu) { fail("create"); return; }
    if (!build_language_menu(hDragTgtMenu, tgtMenu, normDragTgt, drag_tgt_code_, drag_tgt_req)) {
        fail("language_drag_target");
        return;
    }

    HMENU hTooltipGroup = menu_handles.Create();
    if (!hTooltipGroup) { fail("create"); return; }
    if (!menu_handles.AppendPopup(hTooltipGroup, hDragSrcMenu, I18n::Get(StringId::MenuSourceLang).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendPopup(hTooltipGroup, hDragTgtMenu, I18n::Get(StringId::MenuTargetLang).c_str())) {
        fail("append");
        return;
    }
    // W2 (R1-22): the drag pair gets its OWN Swap row inside the 번역툴팁 group.
    // PLAIN item, ID in the >=2600 band, label reused from MenuSwapLangs - zero
    // new i18n keys. The dispatch applies the same AUTO-pivot policy as the
    // type swap through the shared PlanLanguageSwap planner, then routes
    // through ApplyLanguageChange(LanguageContext::Drag, ...) so persistence,
    // the drag-pair check marks, the tooltip label and the pin write all ride
    // the single language authority (INV-2/INV-3).
    if (!append_fixed(hTooltipGroup, MF_STRING, ID_TRAY_DRAG_SWAP, I18n::Get(StringId::MenuSwapLangs).c_str())) {
        fail("append");
        return;
    }
    if (!recent_rows.empty()) {
        if (!menu_handles.AppendMenu(hTooltipGroup, MF_SEPARATOR, 0, nullptr)) {
            fail("append");
            return;
        }
        if (!menu_handles.AppendMenu(hTooltipGroup, MF_STRING | MF_DISABLED, 0,
                      I18n::Get(StringId::RecentLanguagesHeader).c_str())) {
            fail("append");
            return;
        }
        for (size_t i = 0; i < recent_rows.size(); ++i) {
            const std::wstring item_text = ToUtf16(recent_rows[i].code) + L" - " +
                                           I18n::GetLanguageDisplayName(recent_rows[i].code);
            TrayCommand recent;
            recent.kind = TrayCommand::Kind::SelectLanguage;
            recent.context = LanguageContext::Drag;
            recent.role = language_palette::PickerRole::Target;
            recent.payload = recent_rows[i].payload;
            recent.recent_code = recent_rows[i].code;
            if (!append_dynamic(hTooltipGroup, MF_STRING, recent, item_text.c_str())) {
                fail("append");
                return;
            }
        }
    }
    if (!menu_handles.AppendMenu(hTooltipGroup, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }
    TrayCommand drag_search;
    drag_search.kind = TrayCommand::Kind::OpenPicker;
    drag_search.context = LanguageContext::Drag;
    drag_search.role = language_palette::PickerRole::Target;
    drag_search.picker = drag_tgt_req;
    if (!append_dynamic(hTooltipGroup, MF_STRING, drag_search,
                   I18n::Get(StringId::MenuSearchLangs).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendPopup(hMenu, hTooltipGroup, I18n::Get(StringId::MenuTooltipGroup).c_str())) {
        fail("append");
        return;
    }

    // ---- F3. engine (VISUAL position; the submenu itself was built above) --
    if (!menu_handles.AppendPopup(hMenu, hEngineMenu, I18n::Get(StringId::MenuEngine).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendMenu(hMenu, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }

    // ---- F4/F5. the two 1-level quick toggles ---------------------------
    // V10F keeps both at the TOP level (the most-repeated switches after the
    // pair itself) instead of nesting them one level deeper. Ids, check states
    // and dispatch arms are unchanged; the back-translation row stays directly
    // below the auto-send row (the WS3 order pin).
    if (!append_fixed(hMenu, MF_STRING | (auto_send_ ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_AUTOSEND, I18n::Get(StringId::MenuAutoSend).c_str())) {
        fail("append");
        return;
    }
    // 261108_0002 (WS3): floating back-translation verification card toggle,
    // directly below the auto-send row (its natural neighbour in the toggles
    // group). Checkable row; the card itself is drawn by the UI layer.
    if (!append_fixed(hMenu, MF_STRING | (back_translation_enabled_ ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_BACK_TRANSLATE, I18n::Get(StringId::MenuBackTranslation).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendMenu(hMenu, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }

    // ---- F6. settings container (title + remaining legacy rows) ---------
    // The three legacy toggles keep their ids, check states and dispatch arms;
    // only their depth changed. "Windows 시작 시 자동 실행" is read FRESH at
    // menu-build time (I18n::IsStartWithWindowsEnabled) exactly as before, and
    // `startWithWin` stays in scope for the dispatch arm that flips it.
    if (!append_fixed(hSettingsMenu, MF_STRING | (sound_enabled_ ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_SOUND, I18n::Get(StringId::MenuSoundFeedback).c_str())) {
        fail("append");
        return;
    }
    if (!append_fixed(hSettingsMenu, MF_STRING | (badge_visible_ ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_BADGE, I18n::Get(StringId::MenuShowBadge).c_str())) {
        fail("append");
        return;
    }
    bool startWithWin = I18n::IsStartWithWindowsEnabled();
    if (!append_fixed(hSettingsMenu, MF_STRING | (startWithWin ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_START_WITH_WINDOWS, I18n::Get(StringId::MenuStartWithWindows).c_str())) {
        fail("append");
        return;
    }
    if (!menu_handles.AppendMenu(hSettingsMenu, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }
    // V10F (UX-1 Option B): the two "내 언어" management rows move from the top
    // level into the settings container - they manage the "내 언어" GROUPS the
    // four language submenus render, so settings is their honest home, and
    // keeping them here (one append each) preserves the documented
    // "appended exactly once" contract. BOTH still open modal dialogs, so both
    // remain PLAIN items (no check geometry) and BOTH still DEFER their open to
    // the controller in the dispatch below (the kMsgOpenGgufManager REQ-047 D3
    // contract). Labels unchanged: the add row reuses the P9b-1 dialog title,
    // the manage row the group's own name, each with the dialog-opening
    // ellipsis.
    if (!append_fixed(hSettingsMenu, MF_STRING, ID_TRAY_USER_LANG_ADD,
                 (I18n::Get(StringId::UserLangAddTitle) + L"\u2026").c_str())) {
        fail("append");
        return;
    }
    if (!append_fixed(hSettingsMenu, MF_STRING, ID_TRAY_USER_LANG_MANAGE,
                 (I18n::Get(StringId::UserLangsGroup) + L"\u2026").c_str())) {
        fail("append");
        return;
    }
    {
        const std::wstring settingsLabel = I18n::Get(StringId::MenuSettings);
        if (!menu_handles.AppendPopup(hMenu, hSettingsMenu, settingsLabel.c_str())) {
            fail("append");
            return;
        }
    }
    if (!menu_handles.AppendMenu(hMenu, MF_SEPARATOR, 0, nullptr)) {
        fail("append");
        return;
    }

    // ---- F7/F8/F9. help, about, exit ------------------------------------
    if (!append_fixed(hMenu, MF_STRING, ID_TRAY_CHEATSHEET, I18n::Get(StringId::MenuCheatSheet).c_str())) {
        fail("append");
        return;
    }
    if (!append_fixed(hMenu, MF_STRING, ID_TRAY_ABOUT, I18n::Get(StringId::MenuAbout).c_str())) {
        fail("append");
        return;
    }
    if (!append_fixed(hMenu, MF_STRING, ID_TRAY_EXIT, I18n::Get(StringId::MenuExit).c_str())) {
        fail("append");
        return;
    }

    POINT pt = {};
    ::GetCursorPos(&pt);
    ::SetForegroundWindow(hOwner_);

    // 261128_0001 (chrome wiring): flush the menu theme cache immediately
    // before the popup so the ForceDark mode set at Create() actually paints
    // (uxtheme ordinal 136; same gate, no-op where unsupported).
    ui::chrome::FlushDarkMenuThemes();
    UINT cmd = ::TrackPopupMenuEx(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, hOwner_, nullptr);
    ::PostMessageW(hOwner_, WM_NULL, 0, 0);

    // 261209_0001 U1: exact typed lookup is the only dispatch path.
    const TrayCommand* selected = ResolveTrayMenuAction(commands, cmd);
    if (selected == nullptr) {
        if (cmd != 0) {
            DIAG_LOG("UI", "tray_command_unknown id=%lu", cmd);
        }
        return;
    }
    const TrayCommand& command = *selected;
    switch (command.kind) {
        case TrayCommand::Kind::ToggleActive:
            if (callbacks_.on_toggle_active) callbacks_.on_toggle_active();
            break;
        case TrayCommand::Kind::SelectEngine:
            if (callbacks_.on_select_engine) callbacks_.on_select_engine(command.engine_index);
            break;
        case TrayCommand::Kind::SelectLanguage:
            if (command.role == language_palette::PickerRole::Target) {
                // 261209_0001 U8: the MRU lives in the members; record under
                // the lock (NoteRecentLanguage and RecentLanguagesForTest are
                // the other readers/writers). The menu build above consumed a
                // locked copy, so this commit lands on the NEXT build — the
                // same lazy-rebuild contract the MRU has always had.
                std::lock_guard<std::mutex> lk(display_mu_);
                RememberRecentLanguage(recent_languages_, command.recent_code);
            }
            if (command.context == LanguageContext::Type) {
                if (command.role == language_palette::PickerRole::Source) {
                    if (callbacks_.on_select_source_lang) callbacks_.on_select_source_lang(command.payload);
                } else if (callbacks_.on_select_target_lang) {
                    callbacks_.on_select_target_lang(command.payload);
                }
            } else if (command.role == language_palette::PickerRole::Source) {
                if (callbacks_.on_select_drag_source_lang) callbacks_.on_select_drag_source_lang(command.payload);
            } else if (callbacks_.on_select_drag_target_lang) {
                callbacks_.on_select_drag_target_lang(command.payload);
            }
            break;
        case TrayCommand::Kind::OpenPicker:
            ::SetLastError(ERROR_SUCCESS);
            if (!PostDeferredLanguagePaletteOpen(hOwner_, command.picker)) {
                const DWORD post_gle = ::GetLastError();
                if (post_gle != ERROR_SUCCESS) {
                    DIAG_F("UI/Tray/002: deferred language-picker open post failed (GLE %lu)\n", post_gle);
                } else {
                    DIAG_F("UI/Tray/002: deferred language-picker open not posted (coalesced or rejected; the picker module logs the specific reason)\n");
                }
            }
            break;
        case TrayCommand::Kind::SetUiLanguage:
            if (callbacks_.on_select_ui_language) callbacks_.on_select_ui_language(command.payload);
            break;
        case TrayCommand::Kind::SwapType:
            if (callbacks_.on_swap_languages) callbacks_.on_swap_languages();
            break;
        case TrayCommand::Kind::SwapDrag:
            if (callbacks_.on_swap_drag_languages) callbacks_.on_swap_drag_languages();
            break;
        case TrayCommand::Kind::ToggleAutoSend:
            if (callbacks_.on_toggle_auto_send) callbacks_.on_toggle_auto_send();
            break;
        case TrayCommand::Kind::ToggleBackTranslate:
            if (callbacks_.on_toggle_back_translate) callbacks_.on_toggle_back_translate();
            break;
        case TrayCommand::Kind::ToggleSound:
            if (callbacks_.on_toggle_sound) callbacks_.on_toggle_sound();
            break;
        case TrayCommand::Kind::ToggleBadge:
            if (callbacks_.on_toggle_badge) callbacks_.on_toggle_badge();
            break;
        case TrayCommand::Kind::ToggleStartWithWindows:
            I18n::SetStartWithWindows(!startWithWin);
            if (callbacks_.on_toggle_start_with_windows) callbacks_.on_toggle_start_with_windows();
            break;
        case TrayCommand::Kind::OpenCheatSheet:
            if (callbacks_.on_show_cheat_sheet) callbacks_.on_show_cheat_sheet();
            break;
        case TrayCommand::Kind::OpenAbout:
            if (callbacks_.on_show_about) callbacks_.on_show_about();
            break;
        case TrayCommand::Kind::Exit:
            if (callbacks_.on_exit) callbacks_.on_exit();
            break;
        case TrayCommand::Kind::OpenGgufManager:
            if (!::PostMessageW(hOwner_, WM_APP + 0x501, 0, 0)) {
                DIAG_F("UI/Tray/001: PostMessage gguf-manager open failed (GLE %lu)\n", ::GetLastError());
            }
            break;
        case TrayCommand::Kind::OpenEngineLoadSettings:
            if (callbacks_.on_open_engine_load_settings) callbacks_.on_open_engine_load_settings();
            break;
        case TrayCommand::Kind::OpenOpenAiSettings:
            if (callbacks_.on_open_openai_settings) callbacks_.on_open_openai_settings();
            else if (callbacks_.on_select_engine) callbacks_.on_select_engine(2);
            break;
        case TrayCommand::Kind::OpenSettingsHub:
            if (open_settings_hub_) open_settings_hub_();
            else if (callbacks_.on_open_settings_hub) callbacks_.on_open_settings_hub();
            break;
        case TrayCommand::Kind::OpenUserLangAdd:
            if (!::PostMessageW(hOwner_, WM_APP + 0x504, 0, 0)) {
                DIAG_F("UI/Tray/003: PostMessage user-language add open failed (GLE %lu)\n", ::GetLastError());
            }
            break;
        case TrayCommand::Kind::OpenUserLangManage:
            if (!::PostMessageW(hOwner_, WM_APP + 0x505, 0, 0)) {
                DIAG_F("UI/Tray/004: PostMessage user-language manager open failed (GLE %lu)\n", ::GetLastError());
            }
            break;
        case TrayCommand::Kind::SelectTheme:
            {
                // 261209_0001 U8: the committed member write (+ the pending
                // patch, so an in-flight status snapshot cannot resurrect the
                // old theme at the next apply) under the lock; the local
                // snapshot copy above stays immutable for this build.
                std::lock_guard<std::mutex> lk(display_mu_);
                this->ui_theme_ = command.payload;
                if (pending_valid_) {
                    pending_.ui_theme = ui_theme_;
                }
            }
            if (on_theme_select_) on_theme_select_(command.payload);
            else if (callbacks_.on_select_theme) callbacks_.on_select_theme(command.payload);
            break;
        case TrayCommand::Kind::Noop:
        case TrayCommand::Kind::None:
            break;
    }
    DIAG_LOG("UI", "tray_command_dispatched kind=%u", static_cast<unsigned>(command.kind));

}
#pragma warning(pop)

} // namespace emebalachat
