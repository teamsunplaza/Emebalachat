#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include <windows.h>

#include "config.hpp"
#include "ui/language_search_palette.hpp"

namespace emebalachat {

// 261209_0001 U1: fixed ids are unchanged. Dynamic commands start above the
// tooltip's fixed/user bands and leave room for four maximal language menus,
// their search/ghost rows, and both recent blocks inside the 16-bit menu space.
inline constexpr UINT kTrayFixedTopLevelCeiling = 3028;
inline constexpr UINT kTrayDynamicCommandBase = 0x7548; // 30024
inline constexpr UINT kTrayDynamicCommandCeiling = 0x10000;

struct TrayCommand {
    enum class Kind : std::uint8_t {
        None,
        ToggleActive,
        SelectEngine,
        SelectLanguage,
        OpenPicker,
        SetUiLanguage,
        SwapType,
        SwapDrag,
        ToggleAutoSend,
        ToggleBackTranslate,
        ToggleSound,
        ToggleBadge,
        ToggleStartWithWindows,
        OpenCheatSheet,
        OpenAbout,
        Exit,
        OpenGgufManager,
        // 270101 W1R-3C: OpenEngineLoadSettings removed — unreachable (no menu
        // row ever issued ID_TRAY_ENGINE_LOAD_SETTINGS = 2016).
        OpenOpenAiSettings,
        OpenSettingsHub,
        OpenUserLangAdd,
        OpenUserLangManage,
        SelectTheme,
        Noop,
    };

    Kind kind = Kind::None;
    LanguageContext context = LanguageContext::Type;
    language_palette::PickerRole role = language_palette::PickerRole::Source;
    int engine_index = -1;
    std::string payload;
    std::string recent_code;
    language_palette::PickerInit picker;
};

class TrayCommandTable {
public:
    UINT IssueFixed(UINT id, const TrayCommand& command);
    UINT IssueDynamic(const TrayCommand& command);
    // 261209_0001 U1 fix-list-1 T-07: the pointer addresses this table's owned
    // command storage. It stays valid until a non-const operation on this table
    // mutates or reallocates that storage (Issue/IssueFixed/IssueDynamic), or
    // until the table is destroyed. Do not keep it across issuance; Contains
    // consumes it immediately.
    const TrayCommand* Find(UINT id) const noexcept;
    bool Contains(UINT id) const noexcept;
    std::size_t size() const noexcept { return commands_.size(); }
    void SetNextDynamicForTest(UINT next) noexcept { next_dynamic_ = next; }

    static constexpr UINT kDynamicBase = kTrayDynamicCommandBase;

private:
    UINT Issue(const TrayCommand& command, UINT preferred_id);
    std::vector<TrayCommand> commands_;
    std::vector<UINT> issued_ids_;
    UINT next_dynamic_ = kTrayDynamicCommandBase;
};

struct TrayMenuRow {
    enum class Kind : std::uint8_t { Action, Separator, Header };
    Kind kind = Kind::Separator;
    UINT id = 0;
    UINT flags = 0;
    std::string label;
    TrayCommand command;
};

struct TrayMenuPlan {
    std::vector<TrayMenuRow> rows;

    UINT AddAction(TrayCommandTable& commands, const TrayCommand& command,
                   std::string label, UINT flags, UINT preferred_id = 0);
    void AddSeparator();
    void AddHeader(std::string label);
    bool AppendTo(HMENU menu) const;
};

struct TrayLanguageGhost {
    enum class Kind : std::uint8_t { None, Registry, User };
    Kind kind = Kind::None;
    std::string code;
    std::string label;
};

TrayMenuPlan BuildTrayLanguageMenuPlan(TrayCommandTable& commands,
                                       const LanguageMenuView& merged,
                                       std::string_view current,
                                       std::string_view current_raw,
                                       const language_palette::PickerInit& picker,
                                       const TrayLanguageGhost& ghost,
                                       std::string_view probe_engine = {},
                                       std::string_view probe_model = {},
                                       std::function<bool(const UserLanguage&)> in_flight = {});

inline const TrayCommand* ResolveTrayMenuAction(const TrayCommandTable& commands,
                                                UINT id) noexcept {
    return commands.Find(id);
}

static_assert(kTrayFixedTopLevelCeiling < TrayCommandTable::kDynamicBase);
static_assert(TrayCommandTable::kDynamicBase + 4096u <= kTrayDynamicCommandCeiling);

} // namespace emebalachat
