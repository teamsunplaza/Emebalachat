// ---------------------------------------------------------------------------
// V10F (261122_0002 P3-C1, Phase 3 wave A): UX-1 Option B — the slim tray.
//
// The 18+-row, three-deep tray menu collapses to ten top rows:
//   F0  status + pair summary, F1 키보드타이핑 pair ▾ (출발/도착 ▾, ⇄,
//       최근 사용 언어 block, 검색…), F2 번역툴팁 pair ▾ (same shape),
//   F3  engine ▾ (the 4-way radio is the INSTANT switch now; the OpenAI
//       settings dialog moved to its own plain row), F4/F5 the two 1-level
//       quick toggles (자동 전송 / 역번역), F6 환경설정 ▾ (the settings hub
//       row + every legacy settings command: UI 언어 ▾, 테마 ▾, 알림음,
//       배지, 자동실행, 내 언어 추가…/내 언어…), F7 사용법, F8 소개, F9 종료.
// Every pre-V10F TrayMenuId survives verbatim; only the DEPTH of the legacy
// settings rows changed. The two new rows take the free 2017..2018 window
// (ID_TRAY_OPENAI_SETTINGS / ID_TRAY_SETTINGS_HUB) and the recent-language
// recent rows use the shared dynamic command issuer (261209_0001 U1).
//
// Coverage:
//   (a) TestP3C1RecentLanguageMru      - the pure MRU recorder
//                                        (RememberRecentLanguage): spelling
//                                        normalization through
//                                        NormalizeLanguageCode, AUTO/unknown
//                                        drop, move-to-front dedupe, cap.
//   (b) TestP3C1RecentLanguageRows     - the pure row builder
//                                        (BuildRecentLanguageRows): only rows
//                                        the live target view offers, dedupe,
//                                        capacity, code/payload form.
//   (c) TestP3C1RecentCommandBand      - typed recent issuance, exact payload
//                                        round trip and retired-id rejection.
//   (d) TestP3C1TraySlimSourcePins     - structural pins on tray.cpp/.hpp:
//                                        the additive ids + band asserts, the
//                                        ten-row top level in the F0..F9
//                                        order, the engine radio/settings
//                                        split, the settings container holding
//                                        every legacy settings command, both
//                                        recent-language blocks, the MRU
//                                        dispatch recording, and zero feature
//                                        loss (every pre-V10F id literal).
//   (e) TestP3C1TrayRecentSeam         - the public seams on a non-Created
//                                        tray (the TipTextForTest precedent):
//                                        NoteRecentLanguage feeds
//                                        RecentLanguagesForTest through the
//                                        same rules, SetOpenSettingsHubCallback
//                                        stores harmlessly.
//
// Staged as an .inc next to this runner (p3_c2 precedent); registered from
// main() per the end-of-file pattern. Source pins read the production files
// through ResolveRepoFile with a CRLF-normalized raw read; every needle is
// ASCII-only.
// ---------------------------------------------------------------------------

#include "../src/ui/tray.hpp"
#include "../src/ui/tray_command_model.hpp"

namespace {

// Resolve + read a production source for the P3-C1 structural pins (same
// candidate-path precedent as the P3-C2 reader; CRLF-normalized so
// line-anchored needles never depend on the checkout's autocrlf).
void P3C1ReadSrc(const wchar_t* rel, std::string& out) {
    out.clear();
    const std::filesystem::path p = ResolveRepoFile(rel);
    if (p.empty()) return;
    std::ifstream in(p, std::ios::binary);
    if (!in) return;
    out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string norm;
    norm.reserve(out.size());
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n') continue;
        norm.push_back(out[i]);
    }
    out.swap(norm);
}

// ASCII-only squeeze for count pins that must survive reflow (same precedent
// as the P6b fix-round reader): only whitespace is normalized away.
std::string P3C1Squeeze(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
            out.push_back(ch);
        }
    }
    return out;
}

} // namespace

// ---- (a) the pure recent-language MRU recorder ------------------------------

void TestP3C1RecentLanguageMru() {
    std::cout << "[RUN] Testing P3-C1 recent-language MRU recorder (pure)..." << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::RememberRecentLanguage;
    using emebalachat::kTrayRecentLanguageCapacity;

    // The registry's own spelling authority collapses every accepted spelling
    // of a language onto its code, so the MRU stores codes - never names.
    std::vector<std::string> list;
    RememberRecentLanguage(list, "Korean");
    TEST_CHECK(list.size() == 1 && list[0] == "KO",
               "P3-C1: an English-name pick records the registry code");

    // A code spelling of the same language must not add a second entry.
    RememberRecentLanguage(list, "KO");
    TEST_CHECK(list.size() == 1,
               "P3-C1: 'KO' and 'Korean' are one MRU entry (NormalizeLanguageCode dedupe)");

    RememberRecentLanguage(list, "English");
    TEST_CHECK(list.size() == 2 && list[0] == "EN" && list[1] == "KO",
               "P3-C1: a new language lands at the front, the rest shift down");

    // Move-to-front: re-using a language promotes it instead of duplicating.
    RememberRecentLanguage(list, "ko");
    TEST_CHECK(list.size() == 2 && list[0] == "KO" && list[1] == "EN",
               "P3-C1: a repeat pick moves to the front without a duplicate");

    // AUTO is a source-only setting and never a target row: every token the
    // registry cannot resolve (AUTO spellings, empty, unknown names) maps to
    // AUTO through NormalizeLanguageCode and is dropped, never recorded.
    const std::size_t before = list.size();
    RememberRecentLanguage(list, "Auto Detect");
    RememberRecentLanguage(list, "AUTO");
    RememberRecentLanguage(list, "");
    RememberRecentLanguage(list, "not-a-language-xyz");
    TEST_CHECK(list.size() == before,
               "P3-C1: AUTO / empty / unresolvable tokens are dropped, never recorded");

    // The cap is a property, not an example: 12 distinct real languages leave
    // exactly kTrayRecentLanguageCapacity rows, newest first.
    std::vector<std::string> fresh;
    const char* kCodes[] = {"EN", "KO", "JA", "ZH-CN", "FR", "DE",
                            "ES", "PT", "RU", "IT", "VI", "TH"};
    for (const char* code : kCodes) {
        RememberRecentLanguage(fresh, code);
    }
    TEST_CHECK(fresh.size() == kTrayRecentLanguageCapacity,
               "P3-C1: the MRU caps at kTrayRecentLanguageCapacity");
    TEST_CHECK(fresh[0] == "TH" && fresh[1] == "VI" && fresh[kTrayRecentLanguageCapacity - 1] == "FR",
               "P3-C1: after the cap, the order is newest-first and the tail is trimmed");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] P3-C1 recent-language MRU recorder passed." << std::endl;
    } else {
        std::cout << "[FAIL] P3-C1 recent-language MRU recorder: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- (b) the pure recent-language row builder --------------------------------

void TestP3C1RecentLanguageRows() {
    std::cout << "[RUN] Testing P3-C1 recent-language row builder (pure)..." << std::endl;
    const int failures_before = g_failed_count;

    using emebalachat::BuildRecentLanguageRows;
    using emebalachat::TrayRecentLanguageRow;

    const emebalachat::LanguageInfo* ko = emebalachat::FindLanguageByCode("KO");
    const emebalachat::LanguageInfo* en = emebalachat::FindLanguageByCode("EN");
    const emebalachat::LanguageInfo* ja = emebalachat::FindLanguageByCode("JA");
    TEST_CHECK(ko != nullptr && en != nullptr && ja != nullptr,
               "P3-C1: the three fixture languages resolve from the registry");

    // The live target view the 도착 언어 submenu rendered: a recent row may
    // only exist where the active engine offers the language as a target.
    const std::vector<const emebalachat::LanguageInfo*> view{ko, en, ja};

    TEST_CHECK(BuildRecentLanguageRows({}, view).empty(),
               "P3-C1: an empty MRU renders no rows (and no orphan header)");

    // Order follows the MRU (newest first); the payload is the registry
    // name_en - the exact payload every language command dispatches.
    const std::vector<TrayRecentLanguageRow> rows =
        BuildRecentLanguageRows({"JA", "KO"}, view);
    TEST_CHECK(rows.size() == 2 &&
                   rows[0].code == "JA" && rows[0].payload == "Japanese" &&
                   rows[1].code == "KO" && rows[1].payload == "Korean",
               "P3-C1: rows carry the registry code + name_en in MRU order");

    // A language the live view does not offer is skipped - never a dead row -
    // without disturbing the rows that survive.
    const std::vector<TrayRecentLanguageRow> filtered =
        BuildRecentLanguageRows({"FR", "KO"}, view);
    TEST_CHECK(filtered.size() == 1 && filtered[0].code == "KO",
               "P3-C1: a code outside the live target view is filtered out");

    // Duplicated codes collapse to their first (newest) occurrence.
    const std::vector<TrayRecentLanguageRow> deduped =
        BuildRecentLanguageRows({"KO", "EN", "ko"}, view);
    TEST_CHECK(deduped.size() == 2 && deduped[0].code == "KO" && deduped[1].code == "EN",
               "P3-C1: duplicate codes render one row, at the newest position");

    // AUTO entries (a source-only pick that slipped into the list) are rows
    // nobody can dispatch: skipped.
    const std::vector<TrayRecentLanguageRow> no_auto =
        BuildRecentLanguageRows({"AUTO", "EN"}, view);
    TEST_CHECK(no_auto.size() == 1 && no_auto[0].code == "EN",
               "P3-C1: AUTO never becomes a recent row");

    // The capacity argument bounds the block even when the MRU is deeper.
    const std::vector<TrayRecentLanguageRow> capped =
        BuildRecentLanguageRows({"JA", "EN", "KO"}, view, 2);
    TEST_CHECK(capped.size() == 2 && capped[0].code == "JA" && capped[1].code == "EN",
               "P3-C1: the capacity argument bounds the rendered block");
    TEST_CHECK(BuildRecentLanguageRows({"JA"}, view, 0).empty(),
               "P3-C1: a zero capacity renders no rows");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] P3-C1 recent-language row builder passed." << std::endl;
    } else {
        std::cout << "[FAIL] P3-C1 recent-language row builder: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- (c) recent rows use the shared typed issuer -------------------------

void TestP3C1RecentCommandBand() {
    std::cout << "[RUN] Testing P3-C1 recent-row typed commands..." << std::endl;
    const int failures_before = g_failed_count;
    static_assert(emebalachat::kTrayRecentLanguageCapacity == 8,
                  "P3-C1: the MRU cap is 8 rows per the UX-1 brief");
    emebalachat::TrayCommandTable commands;
    emebalachat::TrayCommand first;
    first.kind = emebalachat::TrayCommand::Kind::SelectLanguage;
    first.context = emebalachat::LanguageContext::Type;
    first.role = emebalachat::language_palette::PickerRole::Target;
    first.payload = "Korean";
    first.recent_code = "KO";
    emebalachat::TrayCommand second = first;
    second.context = emebalachat::LanguageContext::Drag;
    const UINT typing_id = commands.IssueDynamic(first);
    const UINT drag_id = commands.IssueDynamic(second);
    TEST_CHECK(typing_id != 0 && drag_id != 0 && typing_id != drag_id &&
                   typing_id >= emebalachat::kTrayDynamicCommandBase &&
                   drag_id < 0x10000,
               "P3-C1: each pair's recent row receives a distinct bounded dynamic id");
    const auto* typing = emebalachat::ResolveTrayMenuAction(commands, typing_id);
    const auto* drag = emebalachat::ResolveTrayMenuAction(commands, drag_id);
    TEST_CHECK(typing != nullptr && drag != nullptr &&
                   typing->context == emebalachat::LanguageContext::Type &&
                   drag->context == emebalachat::LanguageContext::Drag &&
                   typing->payload == "Korean" && drag->payload == "Korean" &&
                   typing->recent_code == "KO" && drag->recent_code == "KO",
               "P3-C1: recent ids round-trip their exact context, payload and MRU code");
    TEST_CHECK(emebalachat::ResolveTrayMenuAction(commands, 2609) == nullptr &&
                   emebalachat::ResolveTrayMenuAction(commands, 2866) == nullptr &&
                   emebalachat::ResolveTrayMenuAction(commands, 2900) == nullptr &&
                   emebalachat::ResolveTrayMenuAction(commands, 0) == nullptr,
               "P3-C1: fixed, retired user and tooltip ids are never recent commands");
    if (g_failed_count == failures_before) {
        std::cout << "[PASS] P3-C1 recent-row typed commands passed." << std::endl;
    } else {
        std::cout << "[FAIL] P3-C1 recent-row typed commands: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- (d) structural pins on the slim menu ------------------------------------

void TestP3C1TraySlimSourcePins() {
    std::cout << "[RUN] Testing P3-C1 slim-tray structural pins..." << std::endl;
    const int failures_before = g_failed_count;

    std::string tray_cpp;
    std::string tray_hpp;
    P3C1ReadSrc(L"src\\ui\\tray.cpp", tray_cpp);
    P3C1ReadSrc(L"src\\ui\\tray.hpp", tray_hpp);
    if (tray_cpp.empty() || tray_hpp.empty()) {
        std::cout << "[SKIP] tray.cpp/.hpp not resolvable; P3-C1 pins skipped." << std::endl;
        return;
    }
    const std::string tray_sq = P3C1Squeeze(tray_cpp);
    const auto count_of = [](const std::string& hay, const char* needle) {
        size_t n = 0;
        for (size_t at = hay.find(needle); at != std::string::npos;
             at = hay.find(needle, at + 1)) {
            ++n;
        }
        return n;
    };

    // --- the additive command ids: the free 2017..2018 window, never a
    //     renumber of the frozen engine (2010..2016) or control (2020+)
    //     bands; 261209_0001 U1: recent rows issue through the shared typed
    //     table instead of the retired 2870..2885 band.
    TEST_CHECK(tray_cpp.find("ID_TRAY_OPENAI_SETTINGS = 2017") != std::string::npos &&
                   tray_cpp.find("ID_TRAY_SETTINGS_HUB = 2018") != std::string::npos,
               "P3-C1 pin: the two additive rows own 2017/2018 (the free window)");
    TEST_CHECK(tray_cpp.find("ID_TRAY_OPENAI_SETTINGS > ID_TRAY_ENGINE_LOAD_SETTINGS") !=
                       std::string::npos &&
                   tray_cpp.find("ID_TRAY_SETTINGS_HUB < ID_TRAY_SWAP") != std::string::npos,
               "P3-C1 pin: the band asserts pin the rows into the 2017..2019 window");
    TEST_CHECK(tray_cpp.find("append_dynamic(hTypingGroup, MF_STRING, recent,") != std::string::npos &&
                   tray_cpp.find("TrayRecentLangCommand") == std::string::npos,
               "P3-C1 pin: recent rows use typed issuance, not arithmetic commands");    // --- the header contract: the two wave-B seams + the MRU helpers.
    TEST_CHECK(tray_hpp.find("void SetOpenSettingsHubCallback(std::function<void()> cb);") !=
                       std::string::npos &&
                   tray_hpp.find("void NoteRecentLanguage(const std::string& code);") !=
                       std::string::npos &&
                   tray_hpp.find("RecentLanguagesForTest()") != std::string::npos,
               "P3-C1 pin: the settings-hub seam, the external MRU seam and the test "
               "seam are declared");
    TEST_CHECK(tray_hpp.find("on_open_settings_hub;") != std::string::npos &&
                   tray_hpp.find("on_open_openai_settings;") != std::string::npos,
               "P3-C1 pin: the two additive Callbacks members are appended, not reordered");
    TEST_CHECK(tray_hpp.find("void RememberRecentLanguage(std::vector<std::string>& list,") !=
                       std::string::npos &&
                   tray_hpp.find("BuildRecentLanguageRows(") != std::string::npos,
               "P3-C1 pin: the pure MRU helpers are declared in tray.hpp");

    // --- the slim top level: exactly ten command rows in the F0..F9 order,
    //     four separators. The 18+-row flat menu cannot come back silently.
    const size_t top_rows = count_of(tray_cpp, "if (!append_fixed(hMenu,") +
                             count_of(tray_cpp, "if (!menu_handles.AppendPopup(hMenu,");
    const size_t top_seps = count_of(tray_cpp, "hMenu, MF_SEPARATOR");
    TEST_CHECK(top_rows == 10 && top_seps == 4,
               "P3-C1 pin: the top level renders exactly 10 command rows + 4 separators");

    const size_t pos_status = tray_cpp.find("ID_TRAY_STATUS, statusLabel.c_str()");
    const size_t pos_typing = tray_cpp.find("AppendPopup(hMenu, hTypingGroup, I18n::Get(StringId::MenuTypingGroup)");
    const size_t pos_tooltip = tray_cpp.find("AppendPopup(hMenu, hTooltipGroup, I18n::Get(StringId::MenuTooltipGroup)");
    const size_t pos_engine = tray_cpp.find("AppendPopup(hMenu, hEngineMenu, I18n::Get(StringId::MenuEngine)");
    const size_t pos_autosend = tray_cpp.find("ID_TRAY_AUTOSEND, I18n::Get(StringId::MenuAutoSend)");
    const size_t pos_back = tray_cpp.find("ID_TRAY_BACK_TRANSLATE, I18n::Get(StringId::MenuBackTranslation)");
    const size_t pos_settings = tray_cpp.find("AppendPopup(hMenu, hSettingsMenu, settingsLabel.c_str()");
    const size_t pos_cheatsheet = tray_cpp.find("ID_TRAY_CHEATSHEET, I18n::Get(StringId::MenuCheatSheet)");
    const size_t pos_about = tray_cpp.find("ID_TRAY_ABOUT, I18n::Get(StringId::MenuAbout)");
    const size_t pos_exit = tray_cpp.find("ID_TRAY_EXIT, I18n::Get(StringId::MenuExit)");
    TEST_CHECK(pos_status != std::string::npos && pos_typing != std::string::npos &&
                   pos_tooltip != std::string::npos && pos_engine != std::string::npos &&
                   pos_autosend != std::string::npos && pos_back != std::string::npos &&
                   pos_settings != std::string::npos && pos_cheatsheet != std::string::npos &&
                   pos_about != std::string::npos && pos_exit != std::string::npos,
               "P3-C1 pin: all ten top rows are appended from hMenu");
    TEST_CHECK(pos_status < pos_typing && pos_typing < pos_tooltip &&
                   pos_tooltip < pos_engine && pos_engine < pos_autosend &&
                   pos_autosend < pos_back && pos_back < pos_settings &&
                   pos_settings < pos_cheatsheet && pos_cheatsheet < pos_about &&
                   pos_about < pos_exit,
               "P3-C1 pin: the F0..F9 row order (status, typing, drag, engine, toggles, "
               "settings, help, about, exit) holds");

    // --- the settings container is the new home of every legacy settings
    //     command: the hub row first, then UI 언어 ▾ + 테마 ▾ + the three
    //     toggles + the two "내 언어" rows. Every command id survives; only
    //     the depth changed.
    TEST_CHECK(count_of(tray_cpp, "AppendPopup(hSettingsMenu,") == 2,
               "P3-C1 pin: the settings container hosts exactly the UI-language and "
               "theme submenus");
    TEST_CHECK(tray_cpp.find("append_fixed(hSettingsMenu, MF_STRING, ID_TRAY_SETTINGS_HUB") !=
                       std::string::npos &&
                   tray_cpp.find("append_fixed(hSettingsMenu, MF_STRING | (sound_enabled_ ? MF_CHECKED : "
                                 "MF_UNCHECKED), ID_TRAY_SOUND") != std::string::npos &&
                   tray_cpp.find("append_fixed(hSettingsMenu, MF_STRING | (badge_visible_ ? MF_CHECKED : "
                                 "MF_UNCHECKED), ID_TRAY_BADGE") != std::string::npos &&
                   tray_cpp.find("append_fixed(hSettingsMenu, MF_STRING | (startWithWin ? MF_CHECKED : "
                                 "MF_UNCHECKED), ID_TRAY_START_WITH_WINDOWS") !=
                       std::string::npos &&
                   tray_cpp.find("append_fixed(hSettingsMenu, MF_STRING, ID_TRAY_USER_LANG_ADD") !=
                       std::string::npos &&
                   tray_cpp.find("append_fixed(hSettingsMenu, MF_STRING, ID_TRAY_USER_LANG_MANAGE") !=
                       std::string::npos,
               "P3-C1 pin: the hub row and all six legacy settings commands live in the "
               "settings container");
    TEST_CHECK(count_of(tray_cpp, "ID_TRAY_USER_LANG_ADD,") == 1 &&
                   count_of(tray_cpp, "ID_TRAY_USER_LANG_MANAGE,") == 1,
               "P3-C1 pin: the two user-language rows are still appended exactly once each");

    // --- the engine submenu split: the 4-way radio is the instant switch
    //     (the frozen REQ-046 ids/check marks untouched) and the OpenAI
    //     settings dialog owns its own plain row.
    TEST_CHECK(tray_cpp.find("ID_TRAY_OPENAI_SETTINGS,") != std::string::npos &&
                   tray_cpp.find("StringId::OpenAiSettingsAction") != std::string::npos,
               "P3-C1 pin: the OpenAI settings row reuses OpenAiSettingsAction (no new "
               "StringId) and carries no check geometry");
    TEST_CHECK(tray_cpp.find("callbacks_.on_select_engine(command.engine_index)") !=
                       std::string::npos &&
                   count_of(tray_sq, "callbacks_.on_select_engine(2);") == 1,
               "P3-C1 pin: engine radio and the OpenAI settings fallback share typed dispatch");
    TEST_CHECK(tray_cpp.find("case TrayCommand::Kind::OpenOpenAiSettings:") != std::string::npos &&
                   tray_cpp.find("callbacks_.on_open_openai_settings") != std::string::npos,
               "P3-C1 pin: the settings row dispatches the additive callback first and "
               "falls back to the radio behavior");
    TEST_CHECK(tray_cpp.find("case TrayCommand::Kind::OpenSettingsHub:") != std::string::npos &&
                   tray_cpp.find("open_settings_hub_()") != std::string::npos &&
                   tray_cpp.find("callbacks_.on_open_settings_hub") != std::string::npos,
               "P3-C1 pin: the hub row invokes the stored seam first, the Callbacks "
               "member second (the SetOnThemeSelectCallback precedence)");

    // --- the two pair submenus carry the recent block between the Swap row
    //     and the 검색… escape hatch.
    TEST_CHECK(count_of(tray_cpp, "StringId::RecentLanguagesHeader") == 2,
               "P3-C1 pin: exactly the two pair submenus render the recent-languages "
               "header");
    TEST_CHECK(count_of(tray_cpp, "append_dynamic(hTypingGroup, MF_STRING, recent,") == 1 &&
                   count_of(tray_cpp, "append_dynamic(hTooltipGroup, MF_STRING, recent,") == 1,
               "P3-C1 pin: both pair slots issue their recent rows through the shared table");
    const size_t swap_typing = tray_cpp.find("ID_TRAY_SWAP,");
    const size_t recent_typing = tray_cpp.find("append_dynamic(hTypingGroup, MF_STRING, recent,");
    const size_t search_typing = tray_cpp.find("append_dynamic(hTypingGroup, MF_STRING, typing_search,");
    TEST_CHECK(swap_typing != std::string::npos && recent_typing != std::string::npos &&
                   search_typing != std::string::npos && swap_typing < recent_typing &&
                   recent_typing < search_typing,
               "P3-C1 pin: the typing pair's order is Swap, recent block, then the "
               "검색… escape hatch");

    // --- MRU recording at dispatch: the recent-row arm re-promotes its pick,
    //     and every target pick through this surface (registry, drag, user
    //     rows) feeds the one shared list. ONE definition + the
    //     NoteRecentLanguage wrapper + five dispatch sites = 7 mentions.
    TEST_CHECK(count_of(tray_cpp, "RememberRecentLanguage(") == 3,
               "P3-C1 pin: the MRU recorder has one definition, one wrapper seam and "
               "one typed target-dispatch recording site");
    TEST_CHECK(tray_cpp.find("ResolveTrayMenuAction(commands, cmd)") != std::string::npos &&
                   tray_cpp.find("DecodeTrayRecentLangCommand") == std::string::npos &&
                   tray_cpp.find("cmd >= kTrayRecentLangBase") == std::string::npos,
               "P3-C1 pin: typed exact lookup replaces the recent range decoder");

    // --- zero feature loss: every pre-V10F command id literal survives.
    const char* kLegacyIds[] = {
        "ID_TRAY_STATUS = 2001",  "ID_TRAY_ENGINE_GOOGLE = 2010",
        "ID_TRAY_ENGINE_LOCAL = 2011", "ID_TRAY_ENGINE_OPENAI = 2012",
        "ID_TRAY_ENGINE_USER_GGUF = 2013", "ID_TRAY_BROWSE_GGUF = 2014",
        "ID_TRAY_MANAGE_GGUF = 2015", "ID_TRAY_ENGINE_LOAD_SETTINGS = 2016",
        "ID_TRAY_SWAP = 2020", "ID_TRAY_AUTOSEND = 2030",
        "ID_TRAY_BACK_TRANSLATE = 2035", "ID_TRAY_SOUND = 2040",
        "ID_TRAY_BADGE = 2050", "ID_TRAY_START_WITH_WINDOWS = 2055",
        "ID_TRAY_CHEATSHEET = 2060", "ID_TRAY_ABOUT = 2065",
        // 261209_0001 U1: the fixed ids below survive the typed-table rewrite
        // verbatim (the retired 2100..2608 band/search/ghost literals stay
        // out: those commands no longer exist).
        "ID_TRAY_EXIT = 2070", "ID_TRAY_UILANG_AUTO = 2300",
        "ID_TRAY_UILANG_SEARCH = 2301", "ID_TRAY_DRAG_SWAP = 2600",
        "ID_TRAY_USER_LANG_ADD = kTrayUserLangBandEnd",
        "ID_TRAY_USER_LANG_MANAGE = kTrayUserLangBandEnd + 1",
    };
    bool all_ids = true;
    for (const char* id : kLegacyIds) {
        if (tray_cpp.find(id) == std::string::npos) {
            all_ids = false;
            break;
        }
    }
    TEST_CHECK(all_ids,
               "P3-C1 pin: zero feature loss - every pre-V10F TrayMenuId literal is "
               "untouched (the enum only grew)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] P3-C1 slim-tray structural pins passed." << std::endl;
    } else {
        std::cout << "[FAIL] P3-C1 slim-tray structural pins: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- (e) the public MRU seams on a non-Created tray ---------------------------

void TestP3C1TrayRecentSeam() {
    std::cout << "[RUN] Testing P3-C1 tray MRU seams (non-Created tray)..." << std::endl;
    const int failures_before = g_failed_count;

    // The pure-state precedent (TipTextForTest): no HWND, no shell call.
    emebalachat::SystemTray tray;

    tray.NoteRecentLanguage("Korean");
    TEST_CHECK(tray.RecentLanguagesForTest().size() == 1 &&
                   tray.RecentLanguagesForTest()[0] == "KO",
               "P3-C1: NoteRecentLanguage normalizes through the registry authority");

    tray.NoteRecentLanguage("KO");
    TEST_CHECK(tray.RecentLanguagesForTest().size() == 1,
               "P3-C1: the external seam dedupes like the tray's own dispatch");

    tray.NoteRecentLanguage("English");
    TEST_CHECK(tray.RecentLanguagesForTest().size() == 2 &&
                   tray.RecentLanguagesForTest()[0] == "EN",
               "P3-C1: a new language lands at the front");

    const std::size_t before = tray.RecentLanguagesForTest().size();
    tray.NoteRecentLanguage("Auto Detect");
    tray.NoteRecentLanguage("");
    tray.NoteRecentLanguage("not-a-language-xyz");
    TEST_CHECK(tray.RecentLanguagesForTest().size() == before,
               "P3-C1: the external seam drops AUTO / empty / unresolvable tokens");

    const char* kCodes[] = {"JA", "ZH-CN", "FR", "DE", "ES", "PT", "RU", "IT", "VI", "TH"};
    for (const char* code : kCodes) {
        tray.NoteRecentLanguage(code);
    }
    TEST_CHECK(tray.RecentLanguagesForTest().size() ==
                       emebalachat::kTrayRecentLanguageCapacity &&
                   tray.RecentLanguagesForTest()[0] == "TH",
               "P3-C1: the external seam honours the same cap, newest first");

    // The hub seam stores a callback on a tray that was never Created: the
    // store is pure state (the row it feeds is built only on menu open).
    bool invoked = false;
    tray.SetOpenSettingsHubCallback([&invoked]() { invoked = true; });
    TEST_CHECK(!invoked,
               "P3-C1: SetOpenSettingsHubCallback only stores (nothing fires without "
               "a menu dispatch)");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] P3-C1 tray MRU seams passed." << std::endl;
    } else {
        std::cout << "[FAIL] P3-C1 tray MRU seams: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}

// ---- registration ---------------------------------------------------------

namespace p3_c1_tests {

void P3C1RegisterTests() {
    TestP3C1RecentLanguageMru();
    TestP3C1RecentLanguageRows();
    TestP3C1RecentCommandBand();
    TestP3C1TraySlimSourcePins();
    TestP3C1TrayRecentSeam();
}

} // namespace p3_c1_tests
