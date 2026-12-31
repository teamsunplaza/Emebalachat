// ---------------------------------------------------------------------------
// REQ-048 P2: OpenAI settings dialog runtime template serialization — byte-walk
// simulation of the Windows DLGTEMPLATE/DLGITEMTEMPLATE parser contract
// (GUI-free decisive proof for the "title + X only, zero controls" device
// failure). Filled by the REQ-048 P2 implementation wave; staged as an .inc
// next to this runner; registered near the end of main().
//
// Three layers:
//   (a) header-offset pin — Begin() must emit style, dwExtendedStyle, cdit,
//       x, y, cx, cy (the pre-P2 order put x..cy before cdit, so the loader
//       read cx as the item count and cdit as the height);
//   (b) production byte-walk — BuildOpenAiTemplate() serialized and walked
//       exactly the way the Windows dialog parser consumes it: 4-byte item
//       alignment, 18-byte fixed part, {0xFFFF, ordinal} class array, title
//       string, creation-data count WORD, clean consumption of exactly cdit
//       items ending at builder size();
//   (c) compatibility — the REQ-046 style-bit suite pins dt->cdit == 0 for
//       itemCount=0; the new layout must keep that true.
//
// REQ-060 (session 261009_0001): a fourth section byte-walks
// BuildEngineHostSettingsTemplate() — the translation-model load-mode dialog —
// with the same parser contract: 5 items, the CBS_DROPDOWNLIST combo style
// pin, and the OK/Cancel pair.
// ---------------------------------------------------------------------------


namespace req048_detail {

struct ItemExpectation {
    WORD id;
    WORD ordinal;
    bool has_title;
    std::wstring title;
    short x, y, cx, cy; // REQ-050: pin the production geometry too
};

// Production constants mirrored from openai_settings_window.cpp (enum starts
// at IDC_STATIC_BASE = 100; system-class ordinals 0x0080..0x0085 + the
// 261116_0003 P9c-1b LISTBOX 0x0083).
constexpr WORD kStaticCls = 0x0082;
constexpr WORD kEditCls   = 0x0081;
constexpr WORD kBtnCls    = 0x0080;
constexpr WORD kComboCls  = 0x0085;
constexpr WORD kListboxCls = 0x0083;

// 261122_0001 B-U3 (design-pick.md items 5 + 8a): the production shell was
// 396x208 DLU after the OFFLINE 89-locale measurement widened the design
// 300x208 start (label column 78 -> 114, edit column x=90 w=202 -> x=130
// w=258); every width below is worst-locale-string + margin — see
// BuildOpenAiTemplate's header comment and TestOpenAiLabelFits (the per-build
// GDI pin). Geometry summary (B-U6fix values): label column x=8 w=114; edit
// column x=130 (w=354 for the full-width edits/reasoning combo); content right
// edge 484; masked label + declaration section span x=8 w=476; the profile-row
// and action-row buttons are right-aligned; the action row sits at y=336.
//
// 261122_0001 B-U6fix (design items 1 + 4a/4c): the U6 89-locale hidden-window
// probe found the closed profile picker (108 DLU = 189 px) could not show a
// realistic derived profile name (349 px, the measurement artifact's
// realistic max) in ANY locale. The row's buttons were
// already at their measured minimum (74/68), so the shell grew 396 -> 492 and
// the profile combo took 204 DLU; every other row re-anchored to the new
// content right edge (484): the edit column grew 258 -> 354, the full-width
// items 380 -> 476, the fetch/OK/Cancel buttons moved right.
constexpr short kOpenAiShellW = 492;
// 261226_0001 F8 (v0.10.14 fix unit): grew 236 -> 354 for the unified window's
// section map — Connection / Translate model / Explain model / Parameters — plus
// the Explain hint. The prompt strip moved INSIDE this height, so no runtime
// shell growth remains.
// 261229_0002 W8: 354 -> 390 for the Explain leg's own 추론 강도 + 온도 rows
// (the per-purpose split); the standalone 매개변수 header dissolved into the
// two model sections and the prompt strip rides at 352.
constexpr short kOpenAiShellH = 390;
constexpr short kOpenAiLabelX = 8;
constexpr short kOpenAiLabelW = 114;
constexpr short kOpenAiEditX  = 130;
constexpr short kOpenAiEditW  = 354;
constexpr short kOpenAiFullX  = 8;
constexpr short kOpenAiFullW  = 476;
constexpr short kOpenAiRight  = 484; // shell - 8 (content right edge)

// 261122_0001 B-U6fix (design item 1): the profile row's control geometry. The
// combo is sized to the measured-worst REALISTIC derived name (a host at the
// 24-byte OpenAiHostAbbrev cap + " / " + the 33-byte measured-worst model id =
// 349 px = the artifact's REALISTIC_WORST, ~200 DLU in the DS_SETFONT-faithful
// base), the two buttons keep their measured minima (OpenAiProfileSave @ ml 66
// + 8, OpenAiProfileDelete @ ml 60 + 8), and the three controls plus two
// 4-DLU gutters exactly fill the content width:
// 130 + 204 + 4 + 74 + 4 + 68 == 484 == kOpenAiRight.
constexpr short kOpenAiProfileComboW = 204;
constexpr short kOpenAiProfileSaveW = 74;
constexpr short kOpenAiProfileDelW = 68;

// REQ-050-era geometry note (kept for history): the dialog was 262 wide
// (labels w=56, edits x=68 w=186) before the 261122_0001 B-U3 rebuild.

// 261229_0002 W8 (settings-wave one-surface restructure): the production
// creation order — profile row -> 연결 -> 번역 모델 (모델 + 이 다리의 추론강도 +
// 온도) -> 설명 모델 (모델 + 자체 추론강도 + 온도 + 안내) -> 언어 선언 -> 액션
// 행. The parameter rows moved down from the dissolved 매개변수 section; the
// Wave-5 explain ids are NEW, appended after the existing 100..129 (and the
// strip's 130/131): 132 = IDC_EXPLAIN_REASONING_LABEL,
// 133 = IDC_EXPLAIN_REASONING_COMBO, 134 = IDC_EXPLAIN_TEMP_LABEL,
// 135 = IDC_EXPLAIN_TEMP_MODE, 136 = IDC_EXPLAIN_TEMP_VALUE,
// 137 = IDC_EXPLAIN_TEMP_WARN.
constexpr WORD kB1Order[] = {
    114, 115, 116, 117,                    // profile row (label/combo/저장/삭제)
    122,                                   // F8 section: 연결
    100, 101, 106,                         // 기본 URL + [모델 목록 가져오기]
    102, 103,                              // API 키 (label + edit)
    107,                                   // masked 라벨
    129,                                   // F8 inline status
    123,                                   // F8 section: 번역 모델
    104, 105,                              // 모델 (label + editable combo)
    112, 113,                              // 번역 추론강도 (label + closed combo)
    118, 119, 120, 121,                    // 번역 온도 전송 (label + mode + value + warning)
    124,                                   // F8 section: 설명 모델
    125, 126,                              // F8 설명 모델 (label/combo)
    132, 133,                              // W8 설명 추론강도 (label + closed combo)
    134, 135, 136, 137,                    // W8 설명 온도 전송 (label + mode + value + warning)
    127,                                   // F8 explain hint
    109, 110, 111,                         // 언어 선언 섹션 (타이틀/리스트/힌트)
    108, IDOK, IDCANCEL,                   // 액션 행
};

// 261226_0001 F8: the unified window's expected production item set in the
// section order above. 261229_0002 W8: the Explain leg's own 추론강도 + 온도
// rows joined (38 items), every parameter row moved into its model section,
// and the action row sits at y=372 in the 390-DLU shell. Captions on the
// i18n labels/buttons are locale-dependent, so only the compile-time captions
// (OK/Cancel) pin a title; the rest are checked for non-empty by
// TestOpenAiLabelFits in every locale.
const ItemExpectation kExpected[] = {
    {114, kStaticCls, false, L"",   8,   6, 114, 9},  // IDC_PROFILE_LABEL (i18n)
    {115, kComboCls,  true,  L"",   130, 5, kOpenAiProfileComboW, 64},
    {116, kBtnCls,    false, L"",   338, 5, kOpenAiProfileSaveW, 12},
    {117, kBtnCls,    false, L"",   416, 5, kOpenAiProfileDelW, 12},
    {122, kStaticCls, false, L"",   8,   26, kOpenAiFullW, 9}, // F8 연결 header
    {100, kStaticCls, false, L"",   8,   37, 114, 9},  // IDC_STATIC_BASE
    {101, kEditCls,   true,  L"",   130, 36, 224, 12}, // IDC_BASE_URL (scrolls)
    {106, kBtnCls,    false, L"",   358, 36, 126, 12}, // IDC_FETCH_BTN
    {102, kStaticCls, false, L"",   8,   53, 114, 9},  // IDC_STATIC_KEY
    {103, kEditCls,   true,  L"",   130, 52, kOpenAiEditW, 12}, // IDC_API_KEY
    {107, kStaticCls, true,  L"",   8,   68, kOpenAiFullW, 9},  // IDC_MASKED_LABEL
    {129, kStaticCls, true,  L"",   8,   84, kOpenAiFullW, 18}, // F8 inline status
    {123, kStaticCls, false, L"",   8,   112, kOpenAiFullW, 9}, // F8 번역 모델 header
    {104, kStaticCls, false, L"",   8,   123, 114, 9}, // IDC_STATIC_MODEL
    {105, kComboCls,  true,  L"",   130, 122, kOpenAiEditW, 64}, // editable combo
    {112, kStaticCls, false, L"",   8,   136, 114, 9},  // IDC_REASONING_LABEL
    {113, kComboCls,  true,  L"",   130, 135, kOpenAiEditW, 64}, // IDC_REASONING_COMBO
    // 261229_0003 B U5 (row-rhythm polish): every label sits 1 DLU below its
    // field top (the translate leg's rule; the explain leg was 2 DLU) and the
    // temperature value edits share their mode combo's top (both were 1 DLU
    // above it).
    {118, kStaticCls, false, L"",   8,   149, kOpenAiLabelW, 9},  // IDC_TEMP_LABEL
    {119, kComboCls,  true,  L"",   130, 148, 160, 64}, // IDC_TEMP_MODE
    {120, kEditCls,   true,  L"",   296, 148, 60, 12},  // IDC_TEMP_VALUE
    {121, kStaticCls, false, L"",   8,   164, kOpenAiFullW, 9},  // IDC_TEMP_WARN
    {124, kStaticCls, false, L"",   8,   176, kOpenAiFullW, 9}, // F8 설명 모델 header
    {125, kStaticCls, false, L"",   8,   187, 114, 9}, // F8 explain row label
    {126, kComboCls,  true,  L"",   130, 186, kOpenAiEditW, 64}, // F8 explain combo
    {132, kStaticCls, false, L"",   8,   199, 114, 9}, // W8 explain reasoning label
    {133, kComboCls,  true,  L"",   130, 198, kOpenAiEditW, 64}, // W8 explain combo
    {134, kStaticCls, false, L"",   8,   211, kOpenAiLabelW, 9},  // W8 explain temp label
    {135, kComboCls,  true,  L"",   130, 210, 160, 64}, // W8 explain temp mode
    {136, kEditCls,   true,  L"",   296, 210, 60, 12},  // W8 explain temp value
    {137, kStaticCls, false, L"",   8,   226, kOpenAiFullW, 9},  // W8 explain temp warn
    // 261229_0002 R1 (code-review F-01): the hint card moved 230 -> 238 so it
    // no longer overlaps the warn pill (bottom 235); 3-DLU gap, the translate
    // leg's warn->next-row pattern.
    {127, kStaticCls, false, L"",   8,   238, kOpenAiFullW, 18}, // F8 explain hint
    {109, kStaticCls, false, L"",   8,   258, kOpenAiFullW, 9},  // IDC_DECLARE_TITLE
    {110, kListboxCls,true,  L"",   8,   269, kOpenAiFullW, 52}, // IDC_DECLARE_LIST
    {111, kStaticCls, false, L"",   8,   326, kOpenAiFullW, 18}, // IDC_DECLARE_HINT
    {108, kBtnCls,    false, L"",   8,   372, 142, 13},// IDC_DELETE_BTN
    {IDOK,     kBtnCls, true, L"OK",     346, 372, 64, 13},
    {IDCANCEL, kBtnCls, true, L"Cancel", 414, 372, 70, 13},
};

// Little-endian WORD/DWORD readers over the raw template buffer.
WORD ReadWord(const BYTE* p, size_t off) {
    return static_cast<WORD>(p[off] | (static_cast<WORD>(p[off + 1]) << 8));
}
DWORD ReadDword(const BYTE* p, size_t off) {
    return static_cast<DWORD>(ReadWord(p, off)) |
           (static_cast<DWORD>(ReadWord(p, off + 2)) << 16);
}
// Advances *off past a null-terminated wide string; returns the string.
std::wstring ReadString(const BYTE* p, size_t* off) {
    std::wstring s;
    for (;;) {
        const wchar_t ch = static_cast<wchar_t>(ReadWord(p, *off));
        *off += 2;
        if (ch == L'\0') break;
        s += ch;
    }
    return s;
}

// 261116_0003 P9c-1b: the dialog's pure declaration fold helpers, defined at
// namespace scope in src/ui/openai_settings_window.cpp. Declared here (the
// suite rides inside run_tests.cpp, which links Emebalachat_core) because
// openai_settings_window.hpp is outside this unit's write boundary - the
// suite drives the exact helpers the dialog proc calls.
} // namespace req048_detail

namespace emebalachat {
std::vector<std::string> OpenAiDeclarationRowCodes();
std::vector<int> OpenAiDeclarationSelection(const std::vector<std::string>& declared,
                                            const std::vector<std::string>& rows);
std::vector<std::string> OpenAiDeclarationFromSelection(
    const std::vector<int>& selected, const std::vector<std::string>& rows);
// 261121_0001 U-H (contracts C2/C4): the reasoning-effort combo plan, defined at
// namespace scope in src/ui/openai_settings_window.cpp for the same reason as
// the declaration folds above (TU-scope helper; the suite drives the exact
// algorithm the dialog applies).
std::vector<std::string> PlanReasoningEffortItems(
    const std::vector<std::string>& advertised_efforts);
} // namespace emebalachat

void TestReq048OpenAiTemplateSerialization() {
    std::cout << "[RUN] Testing REQ-048 P2 OpenAI template serialization..." << std::endl;
    const int failures_before = g_failed_count;

    // ---- (a) Header offset pin -------------------------------------------
    {
        TemplateBuilder tb;
        // P9c-1b: probe carries the production geometry (262 x 174);
        // 261121_0001 U-H grew the shell to 262 x 190 for the reasoning row;
        // 261122_0001 B-U3 (design-pick.md items 5 + 8a) rebuilt the template
        // in the B1 order with the profile row and the OFFLINE-measured
        // 89-locale geometry, shell 396 x 208; 261122_0001 B-U6fix grew the
        // width to 492 for the profile picker (height unchanged).
        tb.Begin(L"probe", req048_detail::kOpenAiShellW, req048_detail::kOpenAiShellH,
                 /*itemCount=*/7);
        const auto* base = reinterpret_cast<const BYTE*>(tb.Get());
        TEST_CHECK(base != nullptr, "REQ-048 P2 (a): Begin() returns a template");
        if (base) {
            TEST_CHECK(req048_detail::ReadDword(base, 0) ==
                           (WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT |
                            DS_MODALFRAME | WS_VISIBLE | DS_CENTER | DS_SETFOREGROUND),
                       "REQ-048 P2 (a): offset 0..3 == style DWORD");
            TEST_CHECK(req048_detail::ReadDword(base, 4) == 0,
                       "REQ-048 P2 (a): offset 4..7 == dwExtendedStyle");
            TEST_CHECK(req048_detail::ReadWord(base, 8) == 7,
                       "REQ-048 P2 (a): byte offset 8 == cdit (7)");
            TEST_CHECK(req048_detail::ReadWord(base, 10) == 0,
                       "REQ-048 P2 (a): byte offset 10 == x (0)");
            TEST_CHECK(req048_detail::ReadWord(base, 12) == 0,
                       "REQ-048 P2 (a): byte offset 12 == y (0)");
            TEST_CHECK(req048_detail::ReadWord(base, 14) == req048_detail::kOpenAiShellW,
                       "REQ-048 P2 (a): byte offset 14 == cx (492, the unified window width)");
            TEST_CHECK(req048_detail::ReadWord(base, 16) == req048_detail::kOpenAiShellH,
                       "REQ-048 P2 (a): byte offset 16 == cy (390, the F8/W8 section map + prompt strip height)");
        }
    }

    // ---- (c) Compatibility with TestReq046OpenAiTemplateStyle ------------
    // That suite pins dt->cdit == 0 after Begin(..., 0); the new field order
    // must keep the struct-view contract identical.
    {
        TemplateBuilder tb;
        tb.Begin(L"probe", 262, 130, /*itemCount=*/0);
        const auto* dt = tb.Get();
        TEST_CHECK(dt != nullptr && dt->cdit == 0,
                   "REQ-048 P2 (c): itemCount=0 still round-trips to cdit==0 "
                   "(TestReq046OpenAiTemplateStyle stays green)");
    }

    // ---- (b) Production byte-walk ----------------------------------------
    // REQ-050: the OK/Cancel button titles are i18n strings now
    // (StringId::DialogOk/DialogCancel), so pin the locale to English for the
    // title comparison and restore afterwards (suite-state hygiene).
    const UiLocale req050_initial_locale = I18n::GetCurrentLocale();
    I18n::SetLocale(UiLocale::English);
    {
        using namespace req048_detail;
        TemplateBuilder tb;
        // Item history: the 10-control REQ-048 P2 template (262x130) ->
        // REQ-051 added IDC_DELETE_BTN -> 261116_0003 P9c-1b added the
        // 3-control declaration checklist (262x174) -> 261121_0001 U-H added
        // the 2-control reasoning row (262x190, 16 items) -> 261122_0001 B-U3
        // rebuilt the template in the B1 row order with the 4-control profile
        // row on top: 16 -> 20 items, shell 262x190 -> 396x208 DLU (the
        // OFFLINE-measured 89-locale geometry, design-pick.md items 5 + 8a).
        tb.Begin(L"production", kOpenAiShellW, kOpenAiShellH, /*itemCount=*/37);
        BuildOpenAiTemplate(tb);
        const BYTE* base = reinterpret_cast<const BYTE*>(tb.Get());
        const size_t tpl_base = 0; // buffer origin == template origin for a fresh builder
        TEST_CHECK(base != nullptr, "REQ-048 P2 (b): production template buffer non-null");
        if (!base) return;

        // 261122_0001 B-U3 (design-pick.md item 5): the binding B1 ORDER pin —
        // the expectation table itself must be the B1 sequence before the
        // byte-walk proves the TEMPLATE emits it (the walk compares item i
        // against kExpected[i], so this guards the table against an
        // accidental reorder).
        // FIX-073 (C4127): volatile witness keeps the table-size pin runtime-
        // evaluated inside TEST_CHECK's `if`.
        const volatile std::size_t expected_rows = std::size(kExpected);
        TEST_CHECK(expected_rows == std::size(kB1Order),
                   "B-U3 (B1): the expectation table and the B1 order have the "
                   "same item count");
        {
            bool b1_order_ok = true;
            for (std::size_t i = 0; i < std::size(kExpected); ++i) {
                if (kExpected[i].id != kB1Order[i]) b1_order_ok = false;
            }
            TEST_CHECK(b1_order_ok,
                       "B-U3 (B1): kExpected is in the B1 sequence — profile row "
                       "-> URL -> key -> masked -> model + fetch -> reasoning -> "
                       "declaration section (title/list/hint) -> delete/OK/cancel");
        }

        // Header: style, exstyle, cdit, x, y, cx, cy (18 bytes).
        size_t off = 18;
        const WORD cdit = ReadWord(base, 8);
        TEST_CHECK(cdit == 37,
                   "REQ-048 P2 (b): header cdit == 37 (profile row + the F8/W8 "
                   "section map: connection, the two model sections with their own "
                   "reasoning + temperature rows, declaration checklist, prompt "
                   "strip, action row)");
        // menu (WORD 0), windowClass (WORD 0), title string, pointsize, font.
        TEST_CHECK(ReadWord(base, off) == 0, "REQ-048 P2 (b): menu == 0 (none)");
        off += 2;
        TEST_CHECK(ReadWord(base, off) == 0, "REQ-048 P2 (b): windowClass == 0 (none)");
        off += 2;
        const std::wstring dlg_title = ReadString(base, &off);
        TEST_CHECK(dlg_title == L"production",
                   "REQ-048 P2 (b): dialog title string round-trips");
        const WORD pointsize = ReadWord(base, off);
        off += 2;
        TEST_CHECK(pointsize == 9, "REQ-048 P2 (b): pointsize == 9");
        const std::wstring font = ReadString(base, &off);
        TEST_CHECK(font == L"Segoe UI", "REQ-048 P2 (b): font face == L\"Segoe UI\"");

        bool ok_seen = false;
        bool cancel_seen = false;
        for (WORD i = 0; i < cdit; ++i) {
            // The builder pads each item start to a DWORD boundary relative to
            // the DLGTEMPLATE (AddItem's while-loop). The Windows parser lands
            // on the next aligned offset after the previous item's variable
            // data, so the walk must skip those pad bytes (0..3, always whole
            // WORDs here) before reading the next item.
            off += (4 - (off - tpl_base) % 4) % 4;
            // Item starts must be 4-byte aligned relative to the DLGTEMPLATE.
            TEST_CHECK((off - tpl_base) % 4 == 0,
                       "REQ-048 P2 (b): item start is 4-byte aligned");
            // Fixed part: style(4) exstyle(4) x(2) y(2) cx(2) cy(2) id(2) = 18.
            const WORD id = ReadWord(base, off + 16);
            TEST_CHECK(i < 37, "REQ-048 P2 (b): item index within expectation table");
            if (i >= 37) break;
            const ItemExpectation& exp = kExpected[i];
            TEST_CHECK(id == exp.id, "REQ-048 P2 (b): item id matches production constant");
            // REQ-050-era geometry pin (coordinates refreshed by 261122_0001
            // B-U3 + B-U6fix): x/y/cx/cy must match the production AddItem
            // coordinates exactly — label column x=8 w=114, edits x=130 w=354,
            // fetch right-aligned w=126, profile save/del right-aligned w=74/68,
            // REQ-051 delete x=8 y=214 w=142, checklist spans x=8 w=476,
            // OK x=346 w=64, Cancel x=414 w=70 (the 492-DLU shell).
            // Fixed part: style(4) exstyle(4) x(2) y(2) cx(2) cy(2) id(2) = 18,
            // so x/y/cx/cy live at off+8..off+15 (id is off+16).
            TEST_CHECK(ReadWord(base, off + 8) == static_cast<WORD>(exp.x) &&
                       ReadWord(base, off + 10) == static_cast<WORD>(exp.y) &&
                       ReadWord(base, off + 12) == static_cast<WORD>(exp.cx) &&
                       ReadWord(base, off + 14) == static_cast<WORD>(exp.cy),
                       "REQ-050: item x/y/cx/cy match the new dialog geometry");
            // REQ-050 (single-line edit limits): the two EDIT items must
            // carry ES_AUTOHSCROLL (0x0080) — a single-line EDIT without it
            // rejects input beyond its visible width (device-confirmed on the
            // HF add dialog's URL edit, same latent hazard here). Styles:
            // WS_CHILD|WS_VISIBLE|WS_BORDER|WS_TABSTOP = 0x50810000, +0x0080 =
            // 0x50810080, +ES_PASSWORD (0x0020) = 0x508100A0.
            if (exp.id == 101 || exp.id == 103 || exp.id == 120 || exp.id == 136) {
                TEST_CHECK(ReadDword(base, off) ==
                               (exp.id == 103 ? 0x508100A0u : 0x50810080u),
                           exp.id == 120 || exp.id == 136
                               ? "T14/W8: the temperature value edits carry "
                                 "ES_AUTOHSCROLL (single-line idiom)"
                               : "REQ-050: single-line edits carry ES_AUTOHSCROLL "
                                 "(IDC_BASE_URL/IDC_API_KEY)");
            }
            // 261116_0003 P9c-1b: the declaration LISTBOX (110) must be the
            // multi-select idiom and must NOT sort: the listbox index IS the
            // row index of the registry-order fold. Styles:
            // WS_CHILD|WS_VISIBLE|WS_BORDER|WS_VSCROLL|WS_TABSTOP = 0x50A10000,
            // +LBS_HASSTRINGS(0x40) +LBS_MULTIPLESEL(0x08) +LBS_NOTIFY(0x01) =
            // 0x50A10049 (LBS_SORT 0x0002 absent).
            if (exp.id == 110) {
                TEST_CHECK(ReadDword(base, off) == 0x50A10049u,
                           "P9c-1b: the declaration listbox carries LBS_MULTIPLESEL "
                           "and no LBS_SORT (the index==row fold)");
            }
            // 261121_0001 U-H: the reasoning picker is a CLOSED list, never an
            // editable combo — every item comes from PlanReasoningEffortItems,
            // so a free-text leg could only produce a value the model rejects
            // (HTTP 400). Styles:
            // WS_CHILD|WS_VISIBLE|WS_BORDER|WS_TABSTOP = 0x50810000,
            // +CBS_DROPDOWNLIST (0x0003) = 0x50810003 (CBS_DROPDOWN absent).
            if (exp.id == 113 || exp.id == 115 || exp.id == 119 ||
                exp.id == 133 || exp.id == 135) {
                TEST_CHECK(ReadDword(base, off) == 0x50810003u,
                           exp.id == 113 || exp.id == 133
                               ? "U-H/W8: the reasoning combos carry CBS_DROPDOWNLIST "
                                 "(closed pick list, no free-text leg)"
                               : exp.id == 119 || exp.id == 135
                                     ? "T14/W8: the temperature mode combos carry "
                                       "CBS_DROPDOWNLIST (Auto/Custom pick, never typed)"
                                     : "B-U3: the profile combo carries CBS_DROPDOWNLIST "
                                       "(a profile is picked from the library, never typed)");
            }
            off += 18;
            // Class array: 0xFFFF prefix WORD + ordinal WORD.
            TEST_CHECK(ReadWord(base, off) == 0xFFFF,
                       "REQ-048 P2 (b): class array carries the 0xFFFF ordinal prefix");
            TEST_CHECK(ReadWord(base, off + 2) == exp.ordinal,
                       "REQ-048 P2 (b): class ordinal matches production constant");
            off += 4;
            // Title string (empty for edits/combo/label; OK/Cancel pinned).
            const std::wstring title = ReadString(base, &off);
            if (exp.has_title) {
                TEST_CHECK(title == exp.title,
                           "REQ-048 P2 (b): item title matches production constant");
            }
            // Creation data: count WORD == 0.
            TEST_CHECK(ReadWord(base, off) == 0,
                       "REQ-048 P2 (b): creation-data count WORD == 0");
            off += 2;
            if (id == IDOK) ok_seen = true;
            if (id == IDCANCEL) cancel_seen = true;
        }
        TEST_CHECK(ok_seen && cancel_seen,
                   "REQ-048 P2 (b): IDOK(1) and IDCANCEL(2) present in template");
        TEST_CHECK(off == tb.size(),
                   "REQ-048 P2 (b): parser consumed exactly cdit items and ends at size()");
    }
    // ---- REQ-060: RETIRED (261226_0001 T1-IA) -----------------------------
    // The translation-model load-mode dialog left the build (blueprint §6.1
    // defect 1: its single control, engine_host.warmup, is the hub's
    // kIdWarmupCombo). The template walk that pinned its five items is gone with
    // it; the setting itself stays covered by the hub suites.
    // ---- 261116_0003 P9c-1b: the OpenAI declaration checklist --------------
    // Pinned here, headlessly (no window is created - AGENTS.md §10; the modal
    // loop stays a manual-QA badge item, the same split P9b-3 U2 recorded):
    //   (i)   the template wiring of the 3 new controls (captions on the two
    //         landed StringIds, the multi-select/no-sort listbox idiom);
    //   (ii)  the i18n landing of OpenAiDeclaredTitle/Hint (ko/en literals,
    //         37-locale non-empty, em-dash-free, 36 designators, the Get()
    //         case, the English positional adjacency, the enum placement);
    //   (iii) the declaration fold round-trip through the REAL helpers the
    //         dialog proc calls (selection <-> declaration, both directions,
    //         including the canonicalization and the fail-open);
    //   (iv)  the wiring: IDOK folds the listbox selection and applies the
    //         declaration through P9c-1a's LOCKED VERB (never the member,
    //         never the bypass publish), exactly one call site;
    //   (v)   the UNFILTERED draw: the row set comes from the registry +
    //         the kLangOpenAi capability bit, and the whole settings TU
    //         never reads GetLanguagesForEngine (the P9c-1a handoff hazard:
    //         that view is declaration-filtered, so drawing from it would
    //         hide every unchecked language forever).
    {
        const UiLocale p9c1b_initial_locale = I18n::GetCurrentLocale();
        const auto eq_s = [](std::size_t lhs, std::size_t rhs) { return lhs == rhs; };
        const auto count_of_str = [](const std::string& haystack, const std::string& needle) {
            std::size_t count = 0;
            for (std::size_t pos = haystack.find(needle); pos != std::string::npos;
                 pos = haystack.find(needle, pos + needle.size())) {
                ++count;
            }
            return count;
        };
        const auto read_src = [](const std::filesystem::path& path, std::string& out) {
            std::ifstream in(path, std::ios::binary);
            if (!in) return false;
            std::ostringstream ss;
            ss << in.rdbuf();
            out = ss.str();
            return true;
        };
        const std::filesystem::path osw_cpp =
            ResolveRepoFile(L"src\\ui\\openai_settings_window.cpp");
        const std::filesystem::path i18n_cpp = ResolveRepoFile(L"src\\i18n.cpp");
        std::string osw_src;
        std::string i18n_src;
        const bool sources_ok = !osw_cpp.empty() && !i18n_cpp.empty() &&
                                read_src(osw_cpp, osw_src) && read_src(i18n_cpp, i18n_src);
        TEST_CHECK(sources_ok,
                   "P9c-1b: the settings + i18n sources resolve for the scan pins");

        // -- (i) the template wiring of the 3 new controls -------------------
        if (!osw_src.empty()) {
            TEST_CHECK(osw_src.find("IDC_DECLARE_TITLE") != std::string::npos &&
                           osw_src.find("IDC_DECLARE_LIST") != std::string::npos &&
                           osw_src.find("IDC_DECLARE_HINT") != std::string::npos,
                       "P9c-1b (i): the template carries the 3 declaration controls");
            TEST_CHECK(osw_src.find("I18n::Get(StringId::OpenAiDeclaredTitle)") !=
                           std::string::npos &&
                           osw_src.find("I18n::Get(StringId::OpenAiDeclaredHint)") !=
                               std::string::npos,
                       "P9c-1b (i): the section title + hint render the landed StringIds");
            TEST_CHECK(osw_src.find("LBS_MULTIPLESEL") != std::string::npos &&
                           osw_src.find("LBS_SORT") == std::string::npos,
                       "P9c-1b (i): the checklist listbox is multi-select and never sorted "
                       "(the listbox index IS the fold's row index)");
        }

        // -- (ii) the i18n landing -------------------------------------------
        I18n::SetLocale(UiLocale::English);
        TEST_CHECK(I18n::Get(StringId::OpenAiDeclaredTitle) ==
                       L"Languages this model supports",
                   "P9c-1b (ii): the English section title matches the authored copy");
        TEST_CHECK(I18n::Get(StringId::OpenAiDeclaredHint) ==
                       L"Only the languages you select are shown in the language "
                       L"menus. When none are selected, all languages are shown.",
                   "P9c-1b (ii): the English fail-open hint matches the authored copy");
        I18n::SetLocale(UiLocale::Korean);
        TEST_CHECK(I18n::Get(StringId::OpenAiDeclaredTitle) == L"이 모델이 지원하는 언어",
                   "P9c-1b (ii): the Korean section title matches the authored copy verbatim");
        TEST_CHECK(I18n::Get(StringId::OpenAiDeclaredHint) ==
                       L"선택한 언어만 언어 목록에 표시됩니다. 아무것도 선택하지 않으면 "
                       L"모든 언어가 표시됩니다.",
                   "P9c-1b (ii): the Korean fail-open hint matches the authored copy verbatim");
        {
            const auto& locales = GetSupportedUiLocales();
            int non_empty = 0;
            int with_emdash = 0;
            for (const UiLocaleEntry& entry : locales) {
                I18n::SetLocale(entry.locale);
                if (!I18n::Get(StringId::OpenAiDeclaredTitle).empty() &&
                    !I18n::Get(StringId::OpenAiDeclaredHint).empty()) {
                    ++non_empty;
                }
                if (I18n::Get(StringId::OpenAiDeclaredTitle).find(L"\u2014") !=
                        std::wstring::npos ||
                    I18n::Get(StringId::OpenAiDeclaredHint).find(L"\u2014") !=
                        std::wstring::npos) {
                    ++with_emdash;
                }
            }
            // Derived count (UI-language-89 1A): tie the expectation to the
            // iterated container, not a hardcoded locale count, so phase-3
            // batch landings do not churn this pin.
            TEST_CHECK(eq_s(non_empty, locales.size()),
                       "P9c-1b (ii): both strings resolve non-empty in every locale the selector exposes "
                       "(count derived from GetSupportedUiLocales; the English placeholder is allowed "
                       "where no translation was authored)");
            TEST_CHECK(with_emdash == 0,
                       "P9c-1b (ii): no locale carries an em-dash (R14-10 hyphen separator)");
        }
        if (!i18n_src.empty()) {
            TEST_CHECK(count_of_str(i18n_src, "    .openai_declared_title = ") ==
                               static_cast<size_t>(AuthoredUiLocaleCount() - 1) &&
                           count_of_str(i18n_src, "    .openai_declared_hint = ") ==
                               static_cast<size_t>(AuthoredUiLocaleCount() - 1),
                       "P9c-1b (ii): both fields are designated in exactly one table per "
                       "authored locale (the positional English one excluded; count derived "
                       "from the gate)");
            const std::string title_case = "case StringId::OpenAiDeclaredTitle:";
            const std::string hint_case = "case StringId::OpenAiDeclaredHint:";
            const std::size_t title_at = i18n_src.find(title_case);
            const std::size_t hint_at = i18n_src.find(hint_case);
            const std::size_t title_end = i18n_src.find('\n', title_at);
            const std::size_t hint_end = i18n_src.find('\n', hint_at);
            TEST_CHECK(title_at != std::string::npos && hint_at != std::string::npos &&
                           i18n_src.find("return s.openai_declared_title;", title_at) <
                               title_end &&
                           i18n_src.find("return s.openai_declared_hint;", hint_at) <
                               hint_end,
                       "P9c-1b (ii): the Get() switch maps both ids to their members");
            // 261122_0002 Phase-2 i18n worker: the 8 translation-card editor +
            // pin surface literals land between the P9c-1b pair and the AUTO
            // chip line (their own provenance comment sits just before
            // L"Pin"), and the chip stays the LAST initializer (the P9b-3 U5
            // tail pin). The block is pinned as the two contiguous runs the
            // source actually carries.
            // 261122_0002 Phase-3 i18n worker: the 7 settings-window redesign
            // literals (L"General" .. L"Recent languages") land between the
            // Phase-2 tail (L"Keep translated part") and the AUTO chip line,
            // with their own provenance comment in between, and the chip
            // still stays the LAST initializer.
            // 261122_0002 Phase-3 micro-pass: the 19 settings-hub / cheat-sheet
            // literals (L"Settings" .. L"Cancel the translation / close the
            // card") land between L"Recent languages" and the AUTO chip line,
            // with their own provenance comment in between; the chip still
            // stays the LAST initializer.
            // 261123_0001: the user-model load-failure hint literal
            // (L"Could not load the user model. ...") lands between the
            // micro-pass block and the AUTO chip line, with its own
            // provenance comment in between; the chip still stays the LAST
            // initializer.
            // 261123_0001 Unit-C: the local-context checkbox literal
            // (L"Translate with previous-sentence context") lands between the
            // 261123 hint literal and the AUTO chip line, with its own
            // provenance comment in between; the chip still stays the LAST
            // initializer.
            // 261226_0001 Wave 4a Unit G: the expression lives in a local bool
            // (TEST_CHECK stringizes #expr, and the literal chain outgrew the
            // MSVC string-literal limit once the telemetry tail joined it).
            const bool en_tail_ok =
                i18n_src.find(
                           "    L\"Languages this model supports\",\n"
                           "    L\"Only the languages you select are shown in the language "
                           "menus. When none are selected, all languages are shown.\",\n") !=
                               std::string::npos &&
                           i18n_src.find(
                               "    L\"Pin\",\n"
                               "    L\"Unpin\",\n"
                               "    L\"Open in window\",\n"
                               "    L\"Edit / retranslate\",\n"
                               "    L\"Apply to original window\",\n"
                               "    L\"Translation editor\",\n"
                               "    L\"Cancelling...\",\n"
                               "    L\"Keep translated part\",\n"
                               "    // 261122_0002 (v0.10.10 phased fixes, Phase-3 i18n): slots "
                               "221..227 - the\n"
                               "    // settings window redesign's seven strings (positional, same "
                               "MSVC C7556\n"
                               "    // rule as every other tail block).\n"
                               "    L\"General\",\n"
                               "    L\"Translation engines\",\n"
                               "    L\"Languages\",\n"
                               "    L\"Advanced\",\n"
                               "    L\"Open config folder\",\n"
                               "    L\"Reset OpenAI declared languages...\",\n"
                               "    L\"Recent languages\",\n"
                               "    // 261122_0002 (v0.10.10 phased fixes, Phase-3 i18n "
                               "micro-pass): slots\n"
                               "    // 228..246 - the menu settings label, the settings hub "
                               "caption/copy, and\n"
                               "    // the cheat-sheet appendix (positional, same MSVC C7556 rule "
                               "as every\n"
                               "    // other tail block).\n"
                               "    L\"Settings\",\n"
                               "    L\"Settings\",\n"
                               "    L\"Drag to translate\",\n"
                               "    L\"Allow cloud fallback\",\n"
                               "    L\"Toggle on/off\",\n"
                               "    L\"Cycle language\",\n"
                               "    L\"Toggle auto-send\",\n"
                               "    L\"Translate selection\",\n"
                               "    L\"Diagnostic log\",\n"
                               "    L\"Log user content (typed text, window titles)\",\n"
                               "    L\"Only for troubleshooting: the log can then contain what "
                               "you type and the titles of your windows.\",\n"
                               "    L\"Temperature\",\n"
                               "    L\"Top-p\",\n"
                               "    L\"Top-k\",\n"
                               "    L\"Repetition penalty\",\n"
                               "    L\"More gestures:\",\n"
                               "    L\"Translate the selected text\",\n"
                               "    L\"Copy selected text (Ctrl+C) to see its translation\",\n"
                               "    L\"Cancel the translation / close the card\",\n"
                               "    // 261123_0001 (v0.10.10 rebuild-2 follow-ups, Bug A): "
                               "slot 247 - the\n"
                               "    // user-model load-failure tooltip hint (positional, "
                               "same MSVC C7556 rule\n"
                               "    // as every other tail block).\n"
                               "    L\"Could not load the user model. Check the file and "
                               "compatibility in Model Manager.\",\n"
                               "    // 261123_0001 Unit-C (local context pilot): slot 248 - the\n"
                               "    // settings-hub local-context checkbox label (positional, same MSVC C7556\n"
                               "    // rule as every other tail block).\n"
                               "    L\"Translate with previous-sentence context\",\n"
                               "    // 261124_0001 (model-load-failed modal): slots 249-250 - the strict-\n"
                               "    // failure wording for a present-but-unloadable model file (positional,\n"
                               "    // same MSVC C7556 rule as every other tail block; the AUTO chip stays\n"
                               "    // this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"This model could not be loaded\",\n"
                               "    L\"Your engine version cannot read this model file. Update Emebala Chat and try again, or choose a different model.\",\n"
                               "    // 261128_0001 fix-r1 (R1-14): the hotkey section header (same slot as the\n"
                               "    // struct field above; the AUTO chip stays this table's LAST initializer).\n"
                               "    L\"Hotkeys\",\n"
                               "    // 261128_0001 (v0.10.11 sampling-i18n): slots 251-268 - the settings-hub\n"
                               "    // sampling / hotkey-capture / active-engine copy + the OpenAI\n"
                               "    // temperature-control copy (positional, same MSVC C7556 rule; the AUTO\n"
                               "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"Sampling\",\n"
                               "    L\"Accurate (default)\",\n"
                               "    L\"Natural (Hy-MT)\",\n"
                               "    L\"Custom\",\n"
                               "    L\"Balanced (user GGUF)\",\n"
                               "    L\"Applied to local/GGUF engines when you choose OK\",\n"
                               "    L\"Not applied on the OpenAI engine (set temperature in OpenAI settings)\",\n"
                               "    L\"Not applied on the Google engine (server default is used)\",\n"
                               "    L\"Temperature 0: top_p/top_k are ignored\",\n"
                               "    L\"Send temperature\",\n"
                               "    L\"Auto (server default)\",\n"
                               "    L\"Reasoning models (o1, gpt-5, …) may reject a temperature request\",\n"
                               "    L\"Press a key combination, then Enter · Esc cancels\",\n"
                               "    L\"Hotkey saved\",\n"
                               "    L\"A main key is required after the modifiers\",\n"
                               "    L\"Active engine\",\n"
                               "    L\"UI language, translation pairs, drag pins, and theme will reset to defaults. Continue?\",\n"
                               "    L\"Could not save the sampling settings to the engine policy file\",\n"
                               "    // 261128_0001 fix-r1-remaining (R1-22 N2/N3 + R1-13): slots 269-272 -\n"
                               "    // the two destructive confirm bodies + the hotkey re-apply failure pair\n"
                               "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                               "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"The declared supported-language list will be reset, and all languages will be shown as supported. Continue?\",\n"
                               "    L\"The selected language will be removed from My languages. Its support-check result is deleted with it and cannot be undone. Continue?\",\n"
                               "    L\"The hotkey change could not be applied immediately, so the previous hotkeys stay active. The new hotkeys apply after a restart (the periodic self-heal may apply them sooner).\",\n"
                               "    L\"The global hotkeys could not be reinstalled and are currently unavailable. Restart the app to apply the new hotkeys (the periodic self-heal may restore them sooner).\",\n"
                               "    // 261128_0001 final-completion (R2-15 caption; R2-17 narrowed\n"
                               "    // the wording, same slot): the config save-failure\n"
                               "    // caption (positional, same MSVC C7556 rule as every other tail block; the\n"
                               "    // AUTO chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"Some settings were not saved, and some changes may already be active in the current run\",\n"
                               "    // 261129_0200 (Proposal B unit 4): S5 non-question reset scope, S7 empty\n"
                               "    // user-language hint + distinct manage caption (positional, same MSVC C7556\n"
                               "    // rule as every other tail block; the AUTO chip stays this table's LAST\n"
                               "    // initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"Resets the UI language, translation pairs, drag pins, and theme to their defaults\",\n"
                               "    L\"No languages added yet. Use \\\"Add my language\u2026\\\" to add one\",\n"
                               "    L\"Manage my languages\u2026\",\n"
                               "    // 261203_0001 MT3 phase 5b (U5b-i18n): the legacy-upgrade consent pair\n"
                               "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                               "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"Replace the installed built-in model {o} with {n}? (about {s} network download)\",\n"
                               "    L\"Downloading connects to huggingface.co. Hy-MT3 is provided under the Apache-2.0 license.\",\n") !=
                               std::string::npos &&
                           i18n_src.find(
                               "    // 261203_0001 SP-3a: slots 302..323, before the AUTO chip closer.\n"
                               "    L\"Custom instructions\",\n"
                               "    L\"Custom instructions…\",\n"
                               "    L\"Scope\",\n"
                               "    L\"Common default\",\n"
                               "    L\"OpenAI\",\n"
                               "    L\"Local (Hy-MT)\",\n"
                               "    L\"User .gguf\",\n"
                               "    L\"Mode\",\n"
                               "    L\"Apply\",\n"
                               "    L\"Custom\",\n"
                               "    L\"Empty (send none)\",\n"
                               "    L\"Built-in default\",\n"
                               "    L\"Load default\",\n"
                               "    L\"Custom prompt\",\n"
                               "    L\"Use {source} and {target} for the language names.\",\n"
                               "    L\"This text and preset text are stored in plain text in config.json and, once applied, are sent to the selected engine/provider with every request. Do not enter passwords, API keys, or other secrets.\",\n"
                               "    L\"{n} / 4000\",\n"
                               "    L\"Reset to auto-apply\",\n"
                               "    L\"Apply\",\n"
                               "    L\"Effective source: {s}\",\n"
                               "    L\"The prompt exceeds 4000 characters. Shorten it before applying.\",\n"
                               "    L\"Custom instructions saved.\",\n"
                               "    L\"Custom instructions could not be saved. No prompt changes were kept. Check the config file and try again.\",\n"
                               "    L\"The saved prompt exceeds 4000 characters. This editor shows the full length; only up to 4000 characters can be edited or applied.\",\n"
                               "    // 261204 SP1-09: the legacy/no-capability host notice body (positional,\n"
                               "    // same MSVC C7556 rule as every other tail block; the AUTO chip stays\n"
                               "    // this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"The connected engine host may not support custom system prompts (engine 0.10.14 or later is required), so this prompt may not be applied.\",\n"
                               "    // 261205_0002 (designer heart-links): the heart button's support-link\n"
                               "    // caption/tooltip (positional, same MSVC C7556 rule as every other tail\n"
                               "    // block; the AUTO chip stays this table's LAST initializer per the\n"
                               "    // P9b-3 U5 tail pin). Fix round 2 R2-04 discloses Gumroad at the affordance.\n"
            "    L\"Support on Gumroad\",\n"
                               "    // 261205_0002 (Option A S4/S7 hub system-prompt editor v2): slots\n"
            "    // 305..331, before the AUTO chip closer (positional, same MSVC C7556 rule\n"
            "    // as every other tail block; the AUTO chip stays this table's LAST\n"
            "    // initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Built-in default (read-only)\",\n"
            "    L\"Currently effective (saved)\",\n"
            "    L\"No additional system prompt - the translation instruction is part of the user message:\",\n"
            "    L\"No system prompt\",\n"
            "    L\"Profile \\\"{n}\\\"\",\n"
            "    L\"* Unsaved draft - press Apply to save\",\n"
            "    L\"This setting does not apply to Google Translate.\",\n"
            "    L\"Built-in default (no system prompt)\",\n"
            "    L\"Apply: leave this field blank to use the prompt order shown here (OpenAI: profile → OpenAI → common → built-in / Local & GGUF: this scope → common → none).\",\n"
            "    L\"The saved custom instructions value in the config file is invalid. Choose a mode to repair it.\",\n"
            "    L\"Config error\",\n"
            "    L\"An empty prompt was saved as 'Empty (send none)'.\",\n"
            "    L\"Presets (shared by all scopes)\",\n"
            "    L\"Load {n}\",\n"
            "    L\"Save {n}\",\n"
            "    L\"Clear {n}\",\n"
            "    L\"[empty]\",\n"
            "    L\"Preset {i} - name: {n}\",\n"
            "    L\"Loaded from preset {n}\",\n"
            "    L\"Modified from preset {n}\",\n"
            "    L\"No preset used\",\n"
            "    L\"Overwrite preset {n} with the current editor text?\",\n"
            "    L\"Could not save preset {n}. The previous contents were restored.\",\n"
            "    L\"Saved to preset {n}.\",\n"
            "    L\"Cleared preset {n}.\",\n"
            "    L\"Custom instructions: {s}\",\n"
            "    L\"Preset {n}\",\n"
            "    // 261205_0002 S6 (Option A model identity): the served-model line's\n"
            "    // unavailable label (positional, same MSVC C7556 rule as every other tail\n"
            "    // block; the AUTO chip stays this table's LAST initializer per the\n"
            "    // P9b-3 U5 tail pin).\n"
            "    L\"Local model unavailable\",\n"
            "    // 261206_0001 (Wave 1C, local model version & system-prompt UI v3): slots\n"
            "    // 333..352, before the AUTO chip closer (positional, same MSVC C7556 rule\n"
            "    // as every other tail block; the AUTO chip stays this table's LAST\n"
            "    // initializer per the P9b-3 U5 tail pin).\n"
            "    L\"Local model status unknown\",\n"
            "    L\"Built-in translate model (version unknown)\",\n"
            "    L\"Edit\",\n"
            "    L\"Active status & defaults\",\n"
            "    L\"Preset:\",\n"
            "    L\"Load\",\n"
            "    L\"Save\",\n"
            "    L\"Clear\",\n"
            "    L\"(Unnamed)\",\n"
            "    L\"Save/Clear writes immediately; Load stages a Custom draft until Apply.\",\n"
            "    L\"Apply: uses the next prompt in the scope order.\",\n"
            "    L\"Sends your custom instruction on every request, with {source}/{target} expanded.\",\n"
            "    L\"Sends no system prompt and overrides parent scopes.\",\n"
            "    L\"Uses this engine's built-in default.\",\n"
            "    L\"Saved override is invalid. Choose a valid mode above to repair before saving.\",\n"
            "    L\"Built-in schematic, official reference & rules\",\n"
            "    L\"[Explanatory schematic - not a stored custom prompt or literal wire text]\",\n"
            "    L\"Official Hy-MT3 reference (user-message instruction, not a default system prompt):\",\n"
            "    L\"User GGUF follows each model's chat template or raw completion format (no universal Hy-MT default). Models without a system role or in raw completion mode may ignore a custom system prompt even on a current host.\",\n"
            "    L\"Close\",\n") != std::string::npos &&
                           i18n_src.find(
                               "    // 261226_0001 Wave 0.2 Unit C: slots 353..360, before the AUTO chip closer\n"
                               "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                               "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                               "    L\"Already in the target language\",\n"
                               "    L\"Link or number skipped\",\n"
                               "    L\"Script mismatch\",\n"
                               "    L\"Local\",\n"
                               "    L\"Shift+click: copy original + translation\",\n"
                               "    L\"Try it here\",\n"
                               "    L\"Type Korean here and press Enter\",\n"
                               "    L\"Some parameters were excluded for this model\",\n"
                               "    L\"Features & Prompts\",\n"
                               "    L\"Account & Privacy\",\n"
                               "    L\"Auto (local first, cloud fallback)\",\n"
                       "    // 261226_0001 Wave 2 Unit E: slots 364..387, before the AUTO chip closer\n"
                       "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                       "    // chip stays this table's LAST initializer per the P9b-3 U5 tail pin).\n"
                       "    L\"Show the Explain button on the drag bar\",\n"
                       "    L\"Translate\",\n"
                       "    L\"Explain\",\n"
                       "    L\"Explain\",\n"
                       "    L\"Selected text\",\n"
                       "    L\"Generating an explanation...\",\n"
                       "    L\"Simpler\",\n"
                       "    L\"Detailed\",\n"
                       "    L\"View translation\",\n"
                       "    L\"Cancel\",\n"
                       "    L\"Explanation cancelled.\",\n"
                       "    L\"Could not create an explanation.\",\n"
                       "    L\"The current engine cannot explain text.\",\n"
                       "    L\"OpenAI-compatible settings...\",\n"
                       "    L\"Explain with {p}\",\n"
                       "    L\"This explanation depends on the host's explain_v1 support.\",\n"
                       "    L\"The input was trimmed to 4,000 characters.\",\n"
                       "    L\"There is nothing to explain.\",\n"
                       "    L\"The selected text will be sent to the configured OpenAI-compatible endpoint.\",\n"
                       "    L\"Explain sends the selected text to {p}. Continue?\",\n"
                       "    L\"The selected text may contain a secret, key, or password.\",\n"
                       "    L\"Plain\",\n"
                       "    L\"Summary\",\n"
                       "    L\"Context\",\n") != std::string::npos &&
                           i18n_src.find(
                               "    // 261226_0001 Wave 3 Unit F (T3-Auth): slots 389..417, before the AUTO\n"
                               "    // chip closer (positional, same MSVC C7556 rule as every other tail\n"
                               "    // block; the AUTO chip stays this table's LAST initializer).\n"
                               "    L\"Account sign-in is not available yet.\",\n"
                               "    L\"Signed in as {e}\",\n"
                               "    L\"Sign in / Create account…\",\n"
                               "    L\"Sign out\",\n"
                               "    L\"Edit profile or delete your account in Emebala Reader.\",\n"
                               "    L\"Emebala Account\",\n"
                               "    L\"Sign in\",\n"
                               "    L\"Create account\",\n"
                               "    L\"Forgot password?\",\n"
                               "    L\"Waiting for Google…\",\n"
                               "    L\"Email\",\n"
                               "    L\"Password\",\n"
                               "    L\"Show password\",\n"
                               "    L\"{n}/256\",\n"
                               "    L\"I am 16 or older\",\n"
                               "    L\"I accept the Terms of Service\",\n"
                               "    L\"I accept the Privacy Policy\",\n"
                               "    L\"15–256 characters (up to 1024 bytes)\",\n"
                               "    L\"Continue with Google\",\n"
                               "    L\"Continue\",\n"
                               "    L\"If the address is valid, we sent an email. Check your inbox.\",\n"
                               "    L\"Email or password is incorrect.\",\n"
                               "    L\"That email is already registered.\",\n"
                               "    L\"Too many attempts. Wait a moment and try again.\",\n"
                               "    L\"Could not reach the account service. Check your connection and try again.\",\n"
                               "    L\"Your consent is required to create the account. Please try again.\",\n"
                               "    L\"An unverified account already exists for this email. Sign in with email to verify it.\",\n"
                               "    L\"This account has been locked.\",\n"
                               "    L\"Something went wrong. Please try again.\",\n"
                               "    L\"If the address is valid, we sent a reset link. It is valid for 30 minutes.\",\n") !=
                               std::string::npos &&
                           i18n_src.find(
                               "    // 261226_0001 Wave 4a Unit G (T4a telemetry): slots 418..434, before the\n"
                               "    // AUTO chip closer (positional, same MSVC C7556 rule as every other tail\n"
                               "    // block; the AUTO chip stays this table's LAST initializer).\n"
                               "    L\"Optional anonymous usage statistics\",\n"
                               "    L\"This app can optionally send one anonymous usage summary once per UTC day. It is off by default, and nothing is sent unless you enable it.\\n\"\n"
                               "    L\"\\n\"\n"
                               "    L\"The summary contains only app version, OS family (Win10/11), engine mode, provider class, official model or GGUF size tier, GPU mode, and UTC date. It never includes translation text or personal information.\\n\"\n"
                               "    L\"\\n\"\n"
                               "    L\"Why this data is collected:\\n\"\n"
                               "    L\"- We prioritize fixes and prompt tuning for the engines and model families people actually use.\\n\"\n"
                               "    L\"- We improve GPU/CPU acceleration heuristics for real-world hardware.\\n\"\n"
                               "    L\"\\n\"\n"
                               "    L\"What is never collected or stored:\\n\"\n"
                               "    L\"- Typed or translated text, clipboard content, window titles, prompts, or presets\\n\"\n"
                               "    L\"- API keys, personal .gguf filenames/paths, private server URLs, or custom model names\\n\"\n"
                               "    L\"- Name, email, Emebala account ID, device ID, or language pairs\\n\"\n"
                               "    L\"- Your IP address is never logged, hashed, or stored (used transiently by Cloudflare only for HTTPS delivery and rate limiting)\\n\"\n"
                               "    L\"\\n\"\n"
                               "    L\"Saying no changes nothing - every feature stays 100% identical and free forever. We will not ask again unless the data schema changes, and you can inspect the exact JSON or change this anytime under Settings -> Account & Privacy.\",\n"
                               "    L\"Preview exact JSON packet\\u2026\",\n"
                               "    L\"Inspect source on GitHub\",\n"
                               "    L\"Privacy Policy\",\n"
                               "    L\"Share Anonymous Stats\",\n"
                               "    L\"Don't Share\",\n"
                               "    L\"Processor & transfer: Cloudflare, Inc. (US/global edge) \\u00B7 Timing/method: max 1 HTTPS POST per UTC day after opt-in \\u00B7 Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months (no IP, User-Agent, or identifier stored) \\u00B7 Withdraw: choose Don't share anytime under Settings -> Account & Privacy \\u00B7 Contact: teamsunplaza@gmail.com\",\n"
                               "    L\"Sent at most once per UTC day to a separate unauthenticated endpoint - never linked to any Emebala account.\",\n"
                               "    L\"Anonymous usage stats\",\n"
                               "    L\"Share anonymous usage stats (optional \\u00B7 off by default)\",\n"
                               "    L\"Don't share\",\n"
                               "    L\"Sends only app version, OS family (Win10/11), engine mode, provider class, official model/GGUF size tier, GPU mode, and UTC date once per day; never text, keys, filenames, account IDs, or stored IPs. Processor & cross-border transfer: Cloudflare, Inc. (US/global edge). Retention: Workers Analytics Engine records an event timestamp, automatically purged after 3 months. Contact: teamsunplaza@gmail.com. Withdraw: choose Don't share anytime here; turning it off cancels an in-flight request immediately.\",\n"
                               "    L\"Preview Exact JSON\\u2026\",\n"
                               "    L\"Last sent: Never\",\n"
                               "    L\"Last sent: {d} (UTC)\",\n"
                               "    L\"Exact JSON to be sent\",\n"
                               "    // 261226_0001 FIX-1 F1 (v0.10.14): slots 435..436, before the AUTO chip\n"
                               "    // closer (positional, same MSVC C7556 rule as every other tail block; the\n"
                               "    // AUTO chip stays this table's LAST initializer).\n"
                               "    L\"Try every feature without signing up\",\n"
                               "    L\"ID: {id}\\nPW: {pw}\",\n"
                               "    // 261226_0001 F8 (v0.10.14): slots 437..443, before the AUTO chip closer\n"
                               "    // (positional, same MSVC C7556 rule as every other tail block; the AUTO\n"
                               "    // chip stays this table's LAST initializer).\n"
                               "    L\"Connection\",\n"
                               "    L\"Translate model\",\n"
                               "    L\"Explain model\",\n"
                               "    L\"Explain model\",\n"
                               "    L\"Same as the translate model\",\n"
                               "    L\"Leave empty to use the translate model. Explain only runs on this OpenAI endpoint.\",\n"
                               "    L\"Parameters\",\n"
                               "    L\"Translation prompts\",\n"
                               "    L\"Explain prompts\",\n"
                               "    L\"Choose the instruction that wins for translation. The preview shows what the active request sends.\",\n"
                               "    L\"One instruction for every drag Explain request. It replaces the built-in mode prompt when nonempty.\",\n"
                               "    L\"Resolution ladder\",\n"
                               "    L\"Sent from: {s}\",\n"
                               "    L\"Explain feature, single scope · sent with drag Explain\",\n"
                               "    L\"Sends this instruction with every Explain request.\",\n"
                               "    L\"Use the built-in mode instruction\",\n"
                               "    L\"Plain text replaces the built-in instruction entirely. {source} and {target} stay literal.\",\n"
                               "    L\"Inspect all presets\",\n"
                               "    L\"Common\",\n"
                               "    L\"OpenAI\",\n"
                               "    L\"Local\",\n"
                               "    L\"User GGUF\",\n"
                               "    L\"Profile\",\n"
                               "    L\"Common — the base instruction for every engine\",\n"
                               "    L\"OpenAI — custom instructions for OpenAI requests\",\n"
                               "    L\"Local — used for Hy-MT local translation\",\n"
                               "    L\"User GGUF — carried in the model chat template\",\n"
                               "    L\"Profile — takes priority for this OpenAI profile\",\n"
                               "    // 261226_0001 fix5b: slots for the About tutorial-rewatch row label +\n"
                               "    // hover hint (positional, ahead of the AUTO chip so it stays this\n"
                               "    // table's LAST initializer — the P9b-3 U5 tail pin).\n"
                               "    L\"Replay the interactive tutorial\",\n"
                               "    L\"A 36-second, wordless animated tour\",\n"
                               "    // 261227 5B: the About account-row caption + the hub Explain hotkey and\n"
                               "    // fallback captions (positional, ahead of the AUTO chip so it stays this\n"
                               "    // table's LAST initializer).\n"
                               "    L\"Free account · Sync\",\n"
                               "    L\"Allow OpenAI fallback\",\n"
                               "    L\"Explain selection\",\n"
                               "    // 261229_0003 B U8: the prompt provenance line, edit-as-custom, the clear\n"
                               "    // Inherit label, the image-explain set, the vision line + action and the\n"
                               "    // drag image mode (positional, ahead of the AUTO chip so it stays this\n"
                               "    // table's LAST initializer).\n"
                               "    L\"Currently sent text · source: {scope} ({mode})\",\n"
                               "    L\"Edit as Custom\",\n"
                               "    L\"Inherit (default)\",\n"
                               "    L\"Explain this image?\",\n"
                               "    L\"The image is sent only on confirm and is never logged; later images to the same provider are sent without asking again.\",\n"
                               "    L\"Explain image\",\n"
                               "    L\"(image)\",\n"
                               "    L\"Image explanations need a vision-capable model\",\n"
                               "    L\"Open explain model settings\",\n"
                               "    L\"Image explain\",\n"
                               "    L\"No system prompt is sent\",\n"
                               "    L\"Screen region image explanation\\n\"\n"
                               "    L\"Send the selected screen region image to the explain model. Continue?\",\n"
                               "    L\"Manage account page…\",\n"
                               "    L\"Could not open the account page. Please try again in a moment.\",\n"
                               "    L\"Sign in to use this feature.\",\n"
                               "    L\"To use every feature without an account, type the shared support account (ID/PW) shown in the sign-in window.\",\n"
                               "    L\"Could not verify vision support\",\n"
                               "    L\"Could not confirm whether this model supports vision (images). \"\n"
                               "    L\"Trust this model as a vision model and send the image?\",\n"
                               "    L\"Trust as vision model\",\n"
                               "    L\"This engine has no system-role slot. A saved custom instruction is sent as part of the user message, before the official instruction below; hosts older than the custom_prompt_v1 capability ignore it.\",\n"
                               "    L\"<text to translate>\",\n"
                               "    L\"Image translate\",\n"
                               "    L\"Auto - local for supported languages, cloud for the "
                               "rest\",\n"
                               "};") != std::string::npos;
            TEST_CHECK(en_tail_ok,
                       "P9c-1b (ii): the English positional table carries the two literals "
                       "immediately before the 261122_0002 Phase-2 block, the 7 Phase-3 "
                       "literals and the 19 Phase-3 micro-pass literals and the 1 "
                       "261123_0001 literal and the 1 261123_0001 Unit-C literal and the 2 "
                       "261124_0001 model-load-failed literals and the 18 261128_0001 sampling-i18n literals and the 4 "
                       "261128_0001 fix-r1-remaining literals and the 1 261128_0001 final-completion "
                       "save-failure literal between "
                       "the Phase-2 tail and the AUTO chip "
                       "line, and the AUTO chip line (which "
                       "stays its last initializer per the P9b-3 U5 tail pin)");
        }
        // Enum placement: the two ids close the pre-MenuSearchLangs block
        // (the 261122_0002 Phase-2 + Phase-3 + micro-pass blocks + the
        // 261123_0001 hint id + the 261123_0001 Unit-C id + the 2 261124_0001
        // model-load-failed ids, the 18 261128_0001 sampling-i18n ids, the 1
        // fix-r1 hotkey section-header id, the 4 fix-r1-remaining ids and the 1
        // 261128_0001 final-completion save-failure id now
        // own the enum tail, so the P5 sentinel pin reads EnumCount - 93), same rule
        // as P9b-1/U5.
        {
            volatile int auto_chip = static_cast<int>(StringId::LanguageSearchAutoChip);
            volatile int title_id = static_cast<int>(StringId::OpenAiDeclaredTitle);
            volatile int hint_id = static_cast<int>(StringId::OpenAiDeclaredHint);
            volatile int menu_search = static_cast<int>(StringId::MenuSearchLangs);
            TEST_CHECK(auto_chip + 1 == title_id && title_id + 1 == hint_id &&
                           hint_id + 1 == menu_search,
                       "P9c-1b (ii): the two ids sit contiguously between "
                       "LanguageSearchAutoChip and MenuSearchLangs");
        }

        // -- (iii) the declaration fold round-trip ----------------------------
        {
            using emebalachat::OpenAiDeclarationFromSelection;
            using emebalachat::OpenAiDeclarationRowCodes;
            using emebalachat::OpenAiDeclarationSelection;
            const std::vector<std::string> rows = OpenAiDeclarationRowCodes();
            // The expectation is derived from the REGISTRY (the independent
            // source), never from the helper under test: every kLangOpenAi
            // row but AUTO, in registry order.
            std::vector<std::string> expected_rows;
            for (const LanguageInfo& row : GetSupportedLanguages()) {
                if (row.code == "AUTO") continue;
                if ((row.engine_mask & kLangOpenAi) == 0) continue;
                expected_rows.push_back(row.code);
            }
            TEST_CHECK(rows == expected_rows,
                        "P9c-1b (iii): the checklist rows are every kLangOpenAi registry row "
                        "but AUTO, in registry order (derived from the registry)");
            TEST_CHECK(eq_s(rows.size(), 107) &&
                           std::find(rows.begin(), rows.end(), "AUTO") == rows.end(),
                       "P9c-1b (iii): 107 unfiltered rows, AUTO excluded (the OpenAI "
                       "target-view size)");
            const auto index_of = [&rows](const std::string& code) -> int {
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    if (rows[i] == code) return static_cast<int>(i);
                }
                return -1;
            };
            // Declaration -> indices -> declaration (the round-trip fold).
            // The indices follow the ROW (registry) order - which is EN, KO,
            // ..., JA, not the declaration's order - so the expectation is
            // the three codes' row indices sorted ascending, derived from the
            // rows themselves, never from a hardcoded order.
            std::vector<int> expect_sel = {index_of("KO"), index_of("JA"),
                                           index_of("EN")};
            std::sort(expect_sel.begin(), expect_sel.end());
            const std::vector<int> sel =
                OpenAiDeclarationSelection({"KO", "JA", "EN"}, rows);
            TEST_CHECK(sel == expect_sel,
                       "P9c-1b (iii): a declaration maps to its rows' selected indices, "
                       "in registry (row) order");
            std::vector<std::string> expect_codes;
            for (const int idx : expect_sel) {
                expect_codes.push_back(rows[static_cast<std::size_t>(idx)]);
            }
            TEST_CHECK(OpenAiDeclarationFromSelection(sel, rows) == expect_codes,
                       "P9c-1b (iii): the selected indices fold back to the declaration");
            // Declaration ORDER is irrelevant: the same set in a different
            // order selects identically and folds to the identical codes
            // (the canonical registry order).
            const std::vector<int> fwd = OpenAiDeclarationSelection({"KO", "JA"}, rows);
            const std::vector<int> rev = OpenAiDeclarationSelection({"JA", "KO"}, rows);
            TEST_CHECK(!fwd.empty() && fwd == rev,
                       "P9c-1b (iii): declaration order is irrelevant - the selection is "
                       "always the row order");
            TEST_CHECK(OpenAiDeclarationFromSelection(rev, rows) ==
                           OpenAiDeclarationFromSelection(fwd, rows),
                       "P9c-1b (iii): the fold canonicalizes to registry order");
            // Unknown codes select nothing; duplicates collapse.
            TEST_CHECK(eq_s(OpenAiDeclarationSelection({"KO", "XX-UNKNOWN"}, rows).size(), 1),
                       "P9c-1b (iii): an unknown code selects nothing");
            TEST_CHECK(eq_s(OpenAiDeclarationSelection({"KO", "KO", "ko"}, rows).size(), 1),
                       "P9c-1b (iii): duplicate spellings collapse to one selection");
            // Invalid and duplicate indices drop on the way back.
            const int ko_idx = index_of("KO");
            TEST_CHECK(OpenAiDeclarationFromSelection({ko_idx, ko_idx, -5, 99999}, rows) ==
                           std::vector<std::string>({"KO"}),
                       "P9c-1b (iii): invalid and duplicate indices drop from the fold");
            // Empty selection = empty declaration = the documented fail-open.
            TEST_CHECK(OpenAiDeclarationSelection({}, rows).empty() &&
                           OpenAiDeclarationFromSelection({}, rows).empty(),
                       "P9c-1b (iii): an empty selection folds to an empty declaration "
                       "(not declared - the views offer the full set)");
            // Full round-trip over every row, both directions.
            std::vector<int> all_indices;
            all_indices.reserve(rows.size());
            for (std::size_t i = 0; i < rows.size(); ++i) {
                all_indices.push_back(static_cast<int>(i));
            }
            TEST_CHECK(OpenAiDeclarationFromSelection(all_indices, rows) == rows,
                       "P9c-1b (iii): selecting every row folds to the full registry-ordered "
                       "set");
            TEST_CHECK(OpenAiDeclarationSelection(rows, rows) == all_indices,
                       "P9c-1b (iii): declaring every row selects every index");
        }

        // -- (iv) the wiring: IDOK -> the declaration fold --------------------
        // 261116_0003 P9c-1c retarget: P9c-1b pinned IDOK applying the fold
        // through the locked verb on a SECOND AppConfig instance (LoadFromFile
        // -> verb -> SaveToFile). That write was reverted by the owning
        // instance's own save one line later (the P9c-1b §5 handoff), so the
        // apply moved to the owner and the dialog does no config file I/O for
        // the declaration at all. The two checks below now pin the corrected
        // contract instead of the removed one; everything else is unchanged.
        if (!osw_src.empty()) {
            const std::size_t ok_at = osw_src.find("case IDOK");
            const std::size_t cancel_at = osw_src.find("case IDCANCEL");
            const bool window_ok = ok_at != std::string::npos &&
                                   cancel_at != std::string::npos && ok_at < cancel_at;
            TEST_CHECK(window_ok, "P9c-1b (iv): the IDOK window is locatable");
            if (window_ok) {
                const std::string ok_window =
                    osw_src.substr(ok_at, cancel_at - ok_at);
                TEST_CHECK(ok_window.find("OpenAiDeclarationFromSelection(") !=
                               std::string::npos &&
                               ok_window.find("st->declaration_edited = true;") !=
                                   std::string::npos,
                           "P9c-1b (iv) + P9c-1c: IDOK folds the listbox selection through the "
                           "shared helper and flags the fold for the declaration-aware entry");
                // 261226_0001 F8: IDOK now names the OWNING AppConfig (threaded
                // through the prompt context) for the two additive F8 keys —
                // verb-only writes that the caller's single save persists. The
                // declaration contract itself is unchanged: still zero file I/O
                // and still zero declaration-verb calls.
                TEST_CHECK(ok_window.find("LoadFromFile()") == std::string::npos &&
                               ok_window.find("SaveToFile()") == std::string::npos &&
                               ok_window.find("SetOpenAiDeclaredLanguages(") ==
                                   std::string::npos,
                           "P9c-1c (a): IDOK performs NO config file I/O for the declaration - the "
                           "P9c-1b second-instance read-modify-write is gone (the owning config "
                           "applies the fold before its own save)");
            }
            TEST_CHECK(count_of_str(osw_src, "SetOpenAiDeclaredLanguages(") == 0,
                       "P9c-1c (a): the settings TU has ZERO locked-verb call sites - the dialog "
                       "never writes the declaration, the owning config is the single apply path");
            TEST_CHECK(osw_src.find("PublishOpenAiDeclaredLanguages") ==
                           std::string::npos,
                       "P9c-1b (iv): the bypass publish is never called from the UI "
                       "(the verb is the single publication path)");
            TEST_CHECK(osw_src.find(".openai_declared_languages") ==
                               std::string::npos &&
                           osw_src.find("->openai_declared_languages") ==
                               std::string::npos &&
                           osw_src.find("openai_declared_languages =") ==
                               std::string::npos,
                       "P9c-1b (iv): the member is never touched directly (a direct write "
                       "would skip the publish)");
        }

        // -- (v) the UNFILTERED draw ------------------------------------------
        if (!osw_src.empty()) {
            const std::string rows_sig =
                "std::vector<std::string> OpenAiDeclarationRowCodes()";
            const std::size_t rows_at = osw_src.find(rows_sig);
            TEST_CHECK(rows_at != std::string::npos,
                       "P9c-1b (v): the row-set helper is locatable");
            if (rows_at != std::string::npos) {
                const std::size_t rows_end = osw_src.find("\n}\n", rows_at);
                const std::string rows_body = osw_src.substr(
                    rows_at, rows_end == std::string::npos ? std::string::npos
                                                           : rows_end - rows_at);
                TEST_CHECK(rows_body.find("GetSupportedLanguages()") !=
                                   std::string::npos &&
                               rows_body.find("kLangOpenAi") != std::string::npos,
                           "P9c-1b (v): the row set is built from the UNFILTERED registry "
                           "plus the kLangOpenAi capability bit");
                TEST_CHECK(rows_body.find("GetLanguagesForEngine") ==
                               std::string::npos,
                           "P9c-1b (v): the row-set helper never reads the filtered view");
            }
            TEST_CHECK(count_of_str(osw_src, "GetLanguagesForEngine") == 0,
                       "P9c-1b (v): the settings TU NEVER calls GetLanguagesForEngine - "
                       "that view is declaration-filtered since P9c-1a, so drawing from "
                       "it would hide every unchecked language (the handoff hazard)");
            const std::size_t init_at = osw_src.find("case WM_INITDIALOG");
            const std::size_t cmd_at = osw_src.find("case WM_COMMAND");
            const bool init_ok = init_at != std::string::npos &&
                                 cmd_at != std::string::npos && init_at < cmd_at;
            TEST_CHECK(init_ok, "P9c-1b (v): the INITDIALOG window is locatable");
            if (init_ok) {
                const std::string init_window =
                    osw_src.substr(init_at, cmd_at - init_at);
                TEST_CHECK(init_window.find("OpenAiDeclarationRowCodes()") !=
                               std::string::npos &&
                               init_window.find("LB_ADDSTRING") != std::string::npos &&
                               init_window.find("LB_SETSEL") != std::string::npos &&
                               init_window.find("OpenAiLanguageDeclared") !=
                                   std::string::npos,
                           "P9c-1b (v): INITDIALOG populates the listbox from the "
                           "unfiltered row set and pre-selects the declared codes via "
                           "the published-snapshot read seam");
            }
        }

        // ---- 261116_0003 P9c-1c: the declaration reaches the LIVE config -----
        // P9c-1b left the dialog persisting the declaration through a SECOND
        // AppConfig instance, whose write the owning instance's own save then
        // reverted (that unit's §5 handoff). P9c-1c carries the fold out through
        // the declaration-aware entry and applies it on the OWNING instance in
        // main.cpp BEFORE that instance's save. Pinned here:
        //   (a) the split of duties: the dialog TU applies nothing and main.cpp
        //       applies the fold exactly once, inside g_apply_openai_settings,
        //       ahead of config.SaveToFile(); Cancel passes no fold at all;
        //   (b) the fold IS the set the locked verb stores (canonical registry
        //       order both ways, so the dialog cannot drift from the file);
        //   (c) the emission rule: a cleared declaration emits no key at all;
        //   (d) the end-to-end chain the user runs - declare -> OK -> the
        //       owner's verb -> SaveToFile -> LoadFromFile -> the OpenAI view
        //       offers exactly the declared set - plus the clear direction.
        {
            const std::filesystem::path main_cpp = ResolveRepoFile(L"src\\main.cpp");
            std::string main_src;
            const bool main_ok = !main_cpp.empty() && read_src(main_cpp, main_src);
            TEST_CHECK(main_ok, "P9c-1c: src/main.cpp resolves for the apply-path pins");

            // The suite mutates the process-wide declaration snapshot below;
            // capture the pre-test state so the surrounding suites (which
            // assume the fail-open view unless they arm it themselves) are
            // unaffected.
            std::vector<std::string> snapshot_before;
            for (const LanguageInfo& row : GetSupportedLanguages()) {
                if (row.code != "AUTO" && OpenAiLanguageDeclared(row.code)) {
                    snapshot_before.push_back(row.code);
                }
            }

            // -- (a) the split of duties -------------------------------------
            if (!osw_src.empty()) {
                TEST_CHECK(osw_src.find("OpenAiDeclaredLanguagesFold& declaration)") !=
                                   std::string::npos &&
                               osw_src.find("declaration.edited = st.declaration_edited;") !=
                                   std::string::npos &&
                               osw_src.find("declaration.declared_languages = st.declared_out;") !=
                                   std::string::npos,
                           "P9c-1c (a): the declaration-aware entry carries the IDOK fold out "
                           "(the edited flag plus the folded set, straight from the dialog state)");
                TEST_CHECK(osw_src.find("declaration.edited = false;") != std::string::npos &&
                               osw_src.find("declaration.declared_languages.clear();") !=
                                   std::string::npos,
                           "P9c-1c (a): the entry clears the out-struct first, so Cancel and [삭제] "
                           "report 'nothing to adopt' instead of an empty set");
                TEST_CHECK(osw_src.find("ShowOpenAiSettingsDialogEx(parent, cfg) == OpenAiSettingsOutcome::kSaved") !=
                                   std::string::npos &&
                               osw_src.find("return ShowOpenAiSettingsDialogEx(parent, cfg, declaration);") !=
                                   std::string::npos,
                           "P9c-1c (a): the outcome-only overloads stay intact (the REQ-051 bool "
                           "wrapper keeps its exact contract and forwards through the new entry)");
            }
            if (main_ok) {
                const std::size_t apply_at = main_src.find("g_apply_openai_settings = [&]");
                const std::size_t apply_end =
                    main_src.find("g_apply_openai_deleted = [&]", apply_at);
                const bool apply_ok = apply_at != std::string::npos &&
                                      apply_end != std::string::npos && apply_end > apply_at;
                TEST_CHECK(apply_ok, "P9c-1c (a): the apply lambda is locatable");
                if (apply_ok) {
                    const std::string body = main_src.substr(apply_at, apply_end - apply_at);
                    const std::size_t verb_at =
                        body.find("config.SetOpenAiDeclaredLanguages(*declared);");
                    const std::size_t save_at = body.find("config.SaveToFile();");
                    TEST_CHECK(verb_at != std::string::npos && save_at != std::string::npos &&
                                   verb_at < save_at,
                               "P9c-1c (a): g_apply_openai_settings applies the folded declaration on "
                               "the LIVE config BEFORE its save (so the emitted config.json follows "
                               "the dialog and no later in-memory save can revert it)");
                    TEST_CHECK(body.find("if (declared) {") != std::string::npos,
                               "P9c-1c (a): the apply is gated on the fold pointer - a Cancel call "
                               "(nullptr) never touches a live declaration");
                }
                TEST_CHECK(count_of_str(main_src, "SetOpenAiDeclaredLanguages(") == 1,
                           "P9c-1c (a): exactly ONE declaration apply call site exists in main.cpp "
                           "(the single apply path)");
                TEST_CHECK(main_src.find(
                               "declaration.edited ? &declaration.declared_languages : nullptr") !=
                                   std::string::npos &&
                               main_src.find(
                                   "/*parent=*/emebalachat::g_hControllerWnd, edited, declaration, "
                                   "profiles_fold,\n"
                                   "                &consent_origin_scope, prompt_context);") !=
                                   std::string::npos,
                           "P9c-1c (a): the WndProc passes the folded set into the seam on the Save "
                           "outcome (and only when the dialog actually folded it) — 261122_0001 "
                           "B-U5: through the library-aware entry (V10F-R1 F-17: plus the "
                           "consent-origin channel), which also hands the profile fold out "
                           "(261205_0002 R1-01: plus the live prompt-bank context)");
                TEST_CHECK(main_src.find(
                               "g_apply_openai_settings(edited, /*saved=*/false, nullptr, nullptr);") !=
                               std::string::npos,
                           "P9c-1c (a): Cancel passes nullptr - a cancelled dialog never adopts a "
                           "declaration, so the user's live set survives (261122_0001 B-U5: the "
                           "profile fold rides the same nullptr)");
            }

            // -- (b) the fold is the set the verb stores ----------------------
            const std::vector<std::string> rows = OpenAiDeclarationRowCodes();
            const auto p9c1c_row_idx = [&rows](const std::string& code) -> int {
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    if (rows[i] == code) return static_cast<int>(i);
                }
                return -1;
            };
            std::vector<int> p9c1c_sel = {p9c1c_row_idx("KO"), p9c1c_row_idx("JA"),
                                          p9c1c_row_idx("EN")};
            std::sort(p9c1c_sel.begin(), p9c1c_sel.end());
            const std::vector<std::string> p9c1c_folded =
                OpenAiDeclarationFromSelection(p9c1c_sel, rows);
            {
                AppConfig fold_cfg;
                const std::vector<std::string> stored =
                    fold_cfg.SetOpenAiDeclaredLanguages(p9c1c_folded);
                TEST_CHECK(!p9c1c_folded.empty() && stored == p9c1c_folded &&
                               fold_cfg.openai_declared_languages == p9c1c_folded &&
                               SanitizeOpenAiDeclaredLanguages(p9c1c_folded) == p9c1c_folded,
                           "P9c-1c (b): the dialog's folded set IS the set the locked verb stores "
                           "(already canonical, so the apply cannot reorder or drop it)");
                // The pre-selection source is the published snapshot, which is
                // always canonical (the verb's output), so the round trip the
                // dialog actually performs is canonical -> rows -> canonical.
                AppConfig preselect_cfg;
                const std::vector<std::string> canonical_form =
                    preselect_cfg.SetOpenAiDeclaredLanguages({"Korean", "ja"});
                const std::vector<std::string> refolded = OpenAiDeclarationFromSelection(
                    OpenAiDeclarationSelection(canonical_form, rows), rows);
                TEST_CHECK(refolded == canonical_form &&
                               canonical_form == std::vector<std::string>({"KO", "JA"}),
                           "P9c-1c (b): the verb's canonical set pre-selects its rows and folds back "
                           "unchanged (declaration -> selection -> declaration is an identity for "
                           "the mixed-spelling input Korean/ja)");
            }

            // -- (c) the emission rule ----------------------------------------
            {
                AppConfig emitted;
                emitted.SetOpenAiDeclaredLanguages({});
                const std::string cleared_json = emitted.ToJsonString();
                TEST_CHECK(cleared_json.find("openai_declared_languages") ==
                               std::string::npos,
                           "P9c-1c (c): a CLEARED declaration emits no key at all (absent = not "
                           "declared = the fail-open full menu), so the clear is visible in the file");
                emitted.SetOpenAiDeclaredLanguages({"Korean", "ja"});
                const std::string armed_json = emitted.ToJsonString();
                TEST_CHECK(armed_json.find("\"openai_declared_languages\": [\"KO\", \"JA\"],") !=
                               std::string::npos,
                           "P9c-1c (c): a declared set emits the canonical array in registry order");
            }

            // -- (d) the end-to-end chain -------------------------------------
            {
                const std::filesystem::path chain_path =
                    std::filesystem::temp_directory_path() /
                    L"emebalachat_p9c1c_chain.json";
                std::error_code chain_ec;
                std::filesystem::remove(chain_path, chain_ec); // stale leftovers
                // `owner` stands in for the single AppConfig main.cpp owns.
                AppConfig owner;
                owner.SetOpenAiDeclaredLanguages({});
                const bool armed_saved = owner.SaveToFile(chain_path);
                std::string armed_text;
                const bool armed_read = read_src(chain_path, armed_text);
                TEST_CHECK(armed_saved && armed_read &&
                               armed_text.find("openai_declared_languages") == std::string::npos,
                           "P9c-1c (d): the undeclared baseline file carries no declaration key");
                // The user ticks the checklist and presses OK: the owning
                // instance applies the fold (the exact call the lambda makes)
                // and then saves.
                owner.SetOpenAiDeclaredLanguages(p9c1c_folded);
                const bool saved = owner.SaveToFile(chain_path);
                std::string text;
                const bool read_ok = read_src(chain_path, text);
                TEST_CHECK(saved && read_ok &&
                               count_of_str(text, "openai_declared_languages") == 1 &&
                               text.find("\"openai_declared_languages\": [\"EN\", \"KO\", \"JA\"]") !=
                                   std::string::npos,
                           "P9c-1c (d): declare -> OK -> owner apply -> save writes the declaration "
                           "into config.json (one key, canonical array)");
                AppConfig reloaded;
                const bool reload_ok = reloaded.LoadFromFile(chain_path);
                std::string view_codes;
                for (const LanguageInfo* row :
                     GetLanguagesForEngine(LanguageEngine::OpenAi, /*include_auto=*/false)) {
                    view_codes += row->code;
                    view_codes += ",";
                }
                TEST_CHECK(reload_ok && reloaded.openai_declared_languages == p9c1c_folded &&
                               view_codes == "EN,KO,JA,",
                           "P9c-1c (d): ... and after a reload the OpenAI view offers exactly the "
                           "declared set (the declaration survives the restart)");
                // The clear direction through the same path.
                owner.SetOpenAiDeclaredLanguages({});
                const bool cleared_saved = owner.SaveToFile(chain_path);
                std::string cleared_text;
                const bool cleared_read = read_src(chain_path, cleared_text);
                TEST_CHECK(cleared_saved && cleared_read &&
                               cleared_text.find("openai_declared_languages") == std::string::npos,
                           "P9c-1c (d): unticking everything and saving removes the key again, so "
                           "the file returns to the pre-P9c shape");
                std::filesystem::remove(chain_path, chain_ec); // our own artifact
            }

            {
                AppConfig restore;
                restore.SetOpenAiDeclaredLanguages(snapshot_before);
                TEST_CHECK(OpenAiLanguagesDeclared() == !snapshot_before.empty(),
                           "P9c-1c: the process-wide declaration snapshot is restored to its "
                           "pre-test state (suite-state hygiene)");
            }
        }

        I18n::SetLocale(p9c1b_initial_locale); // suite-state hygiene
    }

    // ---- 261121_0001 U-H (contracts C2/C4): the reasoning effort -----------
    // Four layers, all headless (no window is created — AGENTS.md §10; the
    // modal loop stays a manual-QA badge item, the same split P9b-3 U2 and
    // P9c-1b recorded):
    //   (i)   PlanReasoningEffortItems — the combo plan: the server-advertised
    //         list, the standard fallback, dedup/sanitization, and the
    //         server-default item at index 0 with the empty-string encoding
    //         (C2: "" means the request body omits the reasoning_effort key);
    //   (ii)  the template wiring (ids + label StringId + the closed pick
    //         list pinned above);
    //   (iii) the dialog wiring (one GET yields ids + capabilities; a model
    //         change repopulates the list; IDOK persists the selection);
    //   (iv)  the config round trip of "reasoning_effort" (C2 persistence) and
    //         the [삭제] clear.
    {
        using emebalachat::PlanReasoningEffortItems;
        // 261229_0002 Wave 5: the fallback ladder carries the OpenRouter
        // extensions (xhigh, max) behind the OpenAI-documented five.
        const std::vector<std::string> standard = {"none", "minimal", "low",
                                                   "medium", "high", "xhigh", "max"};
        const auto with_default = [](const std::vector<std::string>& tail) {
            std::vector<std::string> items{std::string{}};
            items.insert(items.end(), tail.begin(), tail.end());
            return items;
        };

        // (i-a) NO capability at all — the common case, because OpenAI and
        // Gemini return no effort metadata and vLLM/llama-server/LiteLLM
        // rarely do. The standard list is the whole point of the fallback: it
        // is what makes the setting usable on those endpoints. The same call
        // covers the "no model selected / a model the fetch never described"
        // case, where the dialog passes an empty vector (its
        // FindAdvertisedReasoningEfforts lookup returns nullptr and
        // RefreshReasoningCombo substitutes it).
        // NOTE: the vector literals are bound to named locals before every
        // TEST_CHECK — a brace-initializer comma is NOT parenthesis-protected,
        // so it would split TEST_CHECK's two macro arguments.
        const std::vector<std::string> no_capability = PlanReasoningEffortItems({});
        const std::vector<std::string> standard_expect = with_default(standard);
        TEST_CHECK(no_capability == standard_expect,
                   "U-H (i): no advertised efforts -> the server-default item plus the "
                   "standard none/minimal/low/medium/high/xhigh/max fallback, in that order");

        // (i-b) A server that DOES advertise keeps its OWN order — the server's
        // ranking is the only information available and the standard list must
        // not be appended behind it (the user asked for what THIS model takes).
        {
            const std::vector<std::string> advertised = {"high", "low", "xhigh"};
            const std::vector<std::string> items = PlanReasoningEffortItems(advertised);
            const std::vector<std::string> expect = with_default(advertised);
            TEST_CHECK(items == expect,
                       "U-H (i): an advertised list replaces the fallback and keeps the "
                       "server's order (OpenRouter's xhigh survives)");
        }

        // (i-c) Server-default is always index 0 and carries "" (the C2
        // encoding). An advertised empty string must not create a second one.
        {
            const std::vector<std::string> advertised = {"", "low", "high"};
            const std::vector<std::string> items = PlanReasoningEffortItems(advertised);
            const std::vector<std::string> tail = {"low", "high"};
            TEST_CHECK(!items.empty() && items.front().empty() &&
                           items == with_default(tail),
                       "U-H (i): index 0 is the server-default item (\"\" = omit the "
                       "request key) and an advertised empty string cannot duplicate it");
        }

        // (i-d) Dedup preserves the FIRST occurrence (server order), so a
        // repeated duplicate cannot add a second selectable row that maps to
        // the same request value.
        {
            const std::vector<std::string> advertised = {"low", "high", "low", "low"};
            const std::vector<std::string> items = PlanReasoningEffortItems(advertised);
            const std::vector<std::string> tail = {"low", "high"};
            TEST_CHECK(items == with_default(tail),
                       "U-H (i): duplicate advertised efforts collapse to their first "
                       "occurrence, keeping the server order");
        }

        // (i-e) Advertised tokens are server-supplied text that reaches both a
        // combo item and the request body, so they are trimmed, capped at 32
        // bytes and held to printable ASCII without spaces. Anything else drops.
        {
            const std::string at_cap(32, 'a');
            const std::string over_cap(33, 'a');
            const std::vector<std::string> advertised = {"  low  ", "\t", "",
                                                         over_cap, "high\n",
                                                         "mi d", at_cap};
            const std::vector<std::string> items = PlanReasoningEffortItems(advertised);
            const std::vector<std::string> tail = {"low", at_cap};
            TEST_CHECK(items == with_default(tail),
                       "U-H (i): advertised tokens are trimmed and validated (empty/"
                       "whitespace/over-32-byte/control/space-bearing tokens drop, the "
                       "32-byte boundary itself is kept)");
        }

        // (i-f) All-garbage metadata counts as "advertised nothing": the user
        // must never be left with a one-item combo because a server sent junk.
        {
            const std::vector<std::string> advertised = {"   ", "\x01\x02", ""};
            const std::vector<std::string> items = PlanReasoningEffortItems(advertised);
            TEST_CHECK(items == standard_expect,
                       "U-H (i): a capability list that sanitizes to nothing takes the "
                       "standard fallback (never a one-item combo)");
        }

        // (i-g) A single advertised value is enough to replace the fallback.
        {
            const std::vector<std::string> advertised = {"minimal"};
            const std::vector<std::string> items = PlanReasoningEffortItems(advertised);
            TEST_CHECK(items == with_default(advertised),
                       "U-H (i): one advertised effort yields exactly the default item "
                       "plus that effort");
        }

        // -- (ii)/(iii) the template + dialog wiring -------------------------
        std::string osw_src;
        {
            const std::filesystem::path osw_path =
                ResolveRepoFile(L"src\\ui\\openai_settings_window.cpp");
            std::ifstream in(osw_path, std::ios::binary);
            if (in) {
                std::ostringstream ss;
                ss << in.rdbuf();
                osw_src = ss.str();
            }
        }
        TEST_CHECK(!osw_src.empty(),
                   "U-H (ii): the settings source resolves for the wiring pins");
        const auto count_of = [](const std::string& haystack, const std::string& needle) {
            std::size_t count = 0;
            for (std::size_t pos = haystack.find(needle); pos != std::string::npos;
                 pos = haystack.find(needle, pos + needle.size())) {
                ++count;
            }
            return count;
        };
        if (!osw_src.empty()) {
            TEST_CHECK(osw_src.find("IDC_REASONING_LABEL") != std::string::npos &&
                           osw_src.find("IDC_REASONING_COMBO") != std::string::npos,
                       "U-H (ii): the template carries both reasoning controls");
            TEST_CHECK(osw_src.find("I18n::Get(StringId::OpenAiReasoningLabel)") !=
                               std::string::npos &&
                           osw_src.find(
                               "I18n::Get(StringId::OpenAiReasoningServerDefault)") !=
                               std::string::npos,
                       "U-H (ii): the row label and the combo's default item render the "
                       "two landed StringIds (no hardcoded copy)");
            // (iii) ONE GET feeds both lists: the id-only call is gone, and the
            // capabilities ride back inside the by-value fetch result.
            TEST_CHECK(osw_src.find("OpenAiCompatibleClient::FetchModelsAndCapabilities(") !=
                               std::string::npos &&
                           osw_src.find("OpenAiCompatibleClient::ListModels") ==
                               std::string::npos,
                       "U-H (iii): the fetch uses FetchModelsAndCapabilities only — the "
                       "capabilities come from the same GET as the model ids");
            TEST_CHECK(osw_src.find("st->catalog = std::move(result.catalog);") !=
                               std::string::npos,
                       "U-H (iii): the completion handler adopts the capabilities on the "
                       "GUI thread alongside the model list");
            // A model change repopulates the list for the newly selected model;
            // the init/repopulate sites and the IDOK read share one helper, so
            // the combo and the saved value cannot drift.
            // V10F BUG-03 (261122_0002 P1-U3): the WM_COMMAND branch now nests
            // the two notifications under the IDC_MODEL_COMBO test (CBN_SELCHANGE
            // reads CB_GETCURSEL/CB_GETLBTEXT; CBN_EDITCHANGE keeps the
            // control-text read), so the pin asserts the nested shape.
            TEST_CHECK(osw_src.find("if (st && LOWORD(wp) == IDC_MODEL_COMBO) {") !=
                               std::string::npos &&
                           osw_src.find("if (HIWORD(wp) == CBN_SELCHANGE) {") !=
                               std::string::npos &&
                           osw_src.find("if (HIWORD(wp) == CBN_EDITCHANGE) {") !=
                               std::string::npos,
                       "U-H (iii): IDC_MODEL_COMBO CBN_SELCHANGE repopulates the reasoning "
                       "combo");
            TEST_CHECK(count_of(osw_src, "RefreshReasoningCombo(dlg, st);") >= 2 &&
                           osw_src.find("out.reasoning_effort = ReasoningEffortSelection(dlg, st);") !=
                               std::string::npos,
                       "U-H (iii): the init/change/completion paths and the IDOK save all go "
                       "through the shared reasoning helpers (what the combo shows is what "
                       "is saved)");
            const std::size_t ok_at = osw_src.find("case IDOK");
            const std::size_t cancel_at = osw_src.find("case IDCANCEL");
            TEST_CHECK(ok_at != std::string::npos && cancel_at != std::string::npos &&
                           ok_at < cancel_at &&
                           osw_src.substr(ok_at, cancel_at - ok_at)
                                   .find("ReasoningEffortSelection(dlg, st)") !=
                               std::string::npos,
                       "U-H (iii): the reasoning value is read inside the IDOK branch (the "
                       "dialog's existing save path persists it)");
        }

        // -- (iv) the config round trip (contract C2) ------------------------
        {
            AppConfig cfg_effort;
            cfg_effort.openai.reasoning_effort = "high";
            const std::string effort_json = cfg_effort.ToJsonString();
            TEST_CHECK(effort_json.find("\"reasoning_effort\": \"high\"") !=
                           std::string::npos,
                       "U-H (iv): a set reasoning effort is serialized in the openai block");
            AppConfig reloaded;
            TEST_CHECK(reloaded.FromJsonString(effort_json) &&
                           reloaded.openai.reasoning_effort == "high",
                       "U-H (iv): \"reasoning_effort\" round-trips through config.json");
            // The UNSET state is the default and must survive the same path: ""
            // in the file, and "" again after the reload (the request body then
            // omits the key entirely — the C2 contract and the only safe default
            // for a non-reasoning model, which answers HTTP 400 to that key).
            AppConfig cfg_unset;
            const std::string unset_json = cfg_unset.ToJsonString();
            TEST_CHECK(unset_json.find("\"reasoning_effort\": \"\"") !=
                           std::string::npos,
                       "U-H (iv): an unset effort is written as \"\" (never omitted from "
                       "the block — the sticky-key policy of the openai block)");
            AppConfig unset_reloaded;
            TEST_CHECK(unset_reloaded.FromJsonString(unset_json) &&
                           unset_reloaded.openai.reasoning_effort.empty(),
                       "U-H (iv): the unset effort round-trips as the empty string");
            // A pre-U-H config.json has no such key at all: it must read as
            // unset, never fail the load and never invent an effort.
            AppConfig legacy;
            TEST_CHECK(legacy.FromJsonString(
                           "{\"openai\": {\"base_url\": \"https://example.com\", "
                           "\"model\": \"gpt-4o-mini\"}}") &&
                           legacy.openai.reasoning_effort.empty() &&
                           legacy.openai.model == "gpt-4o-mini",
                       "U-H (iv): an absent \"reasoning_effort\" (every pre-U-H config) "
                       "loads as unset");
            // [삭제] clears it with the rest of the block.
            OpenAiConfig cleared;
            cleared.reasoning_effort = "medium";
            ClearOpenAiSettings(cleared);
            TEST_CHECK(cleared.reasoning_effort.empty(),
                       "U-H (iv): ClearOpenAiSettings clears the reasoning effort with the "
                       "rest of the block");
        }
    }
    I18n::SetLocale(req050_initial_locale); // REQ-050: restore pre-test locale

    std::cout << "[DONE] REQ-048 P2 checks: " << (g_test_count - failures_before)
              << ", failures: " << (g_failed_count - failures_before) << std::endl;
}


// ---------------------------------------------------------------------------
// 261122_0001 B-U3 (design-pick.md item 8b): TestOpenAiLabelFits — the
// per-build GDI label-fit pin. For EVERY locale the selector exposes (all 89
// authored UI-locale tables), under the template's dialog font (DS_SETFONT
// 9 pt "Segoe UI"), the measured width of every label/button string the
// template renders must fit its control (labels/statics: width - 4 DLU;
// buttons: width - 8 DLU), the reasoning combo's widest ITEM (the localized
// server-default label) must fit the combo, the declaration hint must
// greedily wrap to at most the two lines cy=18 holds, and every control
// rect must lie inside the 492x390 shell (261128_0001 temperature row;
// 261229_0002 W8 grew the height for the explain rows). Headless: a memory DC +
// font are created and released; no window ever exists (AGENTS.md §10).
//
// This is the RUNTIME side of the offline measurement that fixed the
// geometry (tools_tmp_261122_bu3/measure_labels.cpp): the control widths
// below are the same constants kExpected pins, so a string-table edit that
// would clip anywhere fails HERE on the next build, before the U6
// hidden-window probe ever runs.
// ---------------------------------------------------------------------------
void TestOpenAiLabelFits() {
    std::cout << "[RUN] Testing 261122_0001 B-U3 OpenAI label fit (89 locales, GDI)..."
              << std::endl;
    const int failures_before = g_failed_count;

    HDC screen = ::GetDC(nullptr);
    TEST_CHECK(screen != nullptr, "B-U3: a screen DC is available for the font measure");
    if (!screen) return;
    const int px = -::MulDiv(9, ::GetDeviceCaps(screen, LOGPIXELSY), 72);
    HFONT font = ::CreateFontW(px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HDC dc = font ? ::CreateCompatibleDC(screen) : nullptr;
    TEST_CHECK(font != nullptr && dc != nullptr,
               "B-U3: the 9pt Segoe UI dialog font + memory DC are created");
    if (!dc || !font) {
        if (dc) ::DeleteDC(dc);
        if (font) ::DeleteObject(font);
        ::ReleaseDC(nullptr, screen);
        return;
    }
    HGDIOBJ old_font = ::SelectObject(dc, font);
    TEXTMETRICW tm{};
    ::GetTextMetricsW(dc, &tm);
    const int base_x = tm.tmAveCharWidth; // horizontal DLU base (DS_SETFONT rule)
    TEST_CHECK(base_x > 0, "B-U3: the dialog font reports a positive average char width");

    const auto width_dlu = [&](const std::wstring& s) -> int {
        if (s.empty()) return 0;
        SIZE sz{};
        if (!::GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &sz)) {
            return 1 << 20; // a measure failure must never read as "fits"
        }
        return static_cast<int>((sz.cx * 4 + base_x - 1) / base_x); // ceil
    };
    const auto width_px = [&](const std::wstring& s) -> int {
        if (s.empty()) return 0;
        SIZE sz{};
        if (!::GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &sz)) {
            return 1 << 20; // a measure failure must never read as "fits"
        }
        return static_cast<int>(sz.cx);
    };

    // 261122_0001 B-U6fix (design item 4c): the DS_SETFONT-faithful horizontal
    // base. Windows lays a DS_SETFONT dialog out with the AVERAGE ADVANCE of the
    // Latin alphabet (the classic GetCharDimensions rule), which is exactly one
    // pixel wider than tmAveCharWidth for the 9 pt Segoe UI template font — the
    // U6 hidden-window probe measured the live dialog at 693 px / 396 DLU = 7 px
    // for the pre-fix shell. The kFit sweep above keeps tmAveCharWidth on
    // purpose (14% pessimistic, which costs a label nothing); the profile-combo
    // checks below must NOT, because 14% of a 200-DLU control is 28 DLU of
    // dialog width the user sees as dead space. Both numbers appear in their
    // check messages.
    const auto faithful_base_x = [&]() -> int {
        long long sum = 0;
        int count = 0;
        for (wchar_t c = L'A'; c <= L'Z'; ++c) {
            ABC abc{};
            if (!::GetCharABCWidthsW(dc, c, c, &abc)) return 0;
            sum += abc.abcA + abc.abcB + abc.abcC;
            ++count;
        }
        for (wchar_t c = L'a'; c <= L'z'; ++c) {
            ABC abc{};
            if (!::GetCharABCWidthsW(dc, c, c, &abc)) return 0;
            sum += abc.abcA + abc.abcB + abc.abcC;
            ++count;
        }
        return count > 0 ? static_cast<int>((sum + count / 2) / count) : 0;
    }();
    TEST_CHECK(faithful_base_x > 0,
               "B-U6fix: the DS_SETFONT-faithful horizontal base is measurable");

    // StringId + the control width it renders in + the margin. The widths
    // mirror the production AddItem calls (and kExpected above): statics
    // carry a 4-DLU pin margin, push buttons 8 DLU ("every button text + 8
    // DLU fits its button"), and the reasoning combo's widest ITEM (the
    // localized server-default label) is pinned against the combo width.
    struct Fit {
        StringId id;
        short control_w;
        int margin;
        const char* name;
    };
    const Fit kFit[] = {
        {StringId::OpenAiProfileLabel, req048_detail::kOpenAiLabelW, 4,
         "OpenAiProfileLabel"},
        {StringId::OpenAiBaseUrlLabel, req048_detail::kOpenAiLabelW, 4,
         "OpenAiBaseUrlLabel"},
        {StringId::OpenAiApiKeyLabel, req048_detail::kOpenAiLabelW, 4,
         "OpenAiApiKeyLabel"},
        {StringId::OpenAiModelLabel, req048_detail::kOpenAiLabelW, 4,
         "OpenAiModelLabel"},
        // 261226_0001 F8: the section headers span the full content width and
        // the Explain row label shares the label column; the cue banner is a
        // text inside the combo's edit leg, so it is measured against it too.
        {StringId::OpenAiSectionConnection, req048_detail::kOpenAiFullW, 4,
         "OpenAiSectionConnection"},
        {StringId::OpenAiSectionTranslateModel, req048_detail::kOpenAiFullW, 4,
         "OpenAiSectionTranslateModel"},
        {StringId::OpenAiSectionExplainModel, req048_detail::kOpenAiFullW, 4,
         "OpenAiSectionExplainModel"},
        {StringId::OpenAiSectionParameters, req048_detail::kOpenAiFullW, 4,
         "OpenAiSectionParameters"},
        {StringId::OpenAiExplainModelLabel, req048_detail::kOpenAiLabelW, 4,
         "OpenAiExplainModelLabel"},
        {StringId::OpenAiExplainModelSameAsTranslate, req048_detail::kOpenAiEditW, 4,
         "OpenAiExplainModelSameAsTranslate (cue)"},
        {StringId::OpenAiFetchFailed, req048_detail::kOpenAiFullW, 4,
         "OpenAiFetchFailed (inline status, 2 lines)"},
        {StringId::OpenAiReasoningLabel, req048_detail::kOpenAiLabelW, 4,
         "OpenAiReasoningLabel"},
        {StringId::OpenAiKeyMasked, req048_detail::kOpenAiFullW, 4, "OpenAiKeyMasked"},
        {StringId::OpenAiDeclaredTitle, req048_detail::kOpenAiFullW, 4,
         "OpenAiDeclaredTitle"},
        {StringId::OpenAiReasoningServerDefault, req048_detail::kOpenAiEditW, 4,
         "OpenAiReasoningServerDefault (combo item)"},
        {StringId::OpenAiSendTemperature, req048_detail::kOpenAiLabelW, 4,
         "OpenAiSendTemperature"},
        {StringId::OpenAiTemperatureAuto, 160, 4,
         "OpenAiTemperatureAuto (combo item)"},
        {StringId::SettingsPresetCustom, 160, 4,
         "SettingsPresetCustom (combo item)"},
        {StringId::OpenAiTemperatureReasoningWarning, req048_detail::kOpenAiFullW, 4,
         "OpenAiTemperatureReasoningWarning"},
        {StringId::OpenAiProfileSave, 74, 8, "OpenAiProfileSave (button)"},
        {StringId::OpenAiProfileDelete, 68, 8, "OpenAiProfileDelete (button)"},
        {StringId::OpenAiFetchModels, 126, 8, "OpenAiFetchModels (button)"},
        {StringId::OpenAiDeleteSettings, 142, 8, "OpenAiDeleteSettings (button)"},
        {StringId::DialogOk, 64, 8, "DialogOk (button)"},
        {StringId::DialogCancel, 70, 8, "DialogCancel (button)"},
    };

    // The hint is a wrapping static: a single-extent check is meaningless,
    // so it is pinned by the greedy word-wrap leg below instead of kFit.
    const UiLocale fit_initial_locale = I18n::GetCurrentLocale();
    const auto& fit_locales = GetSupportedUiLocales();
    int fit_checked = 0;
    for (const UiLocaleEntry& entry : fit_locales) {
        I18n::SetLocale(entry.locale);
        const std::string code = I18n::LocaleToString(entry.locale);
        for (const Fit& f : kFit) {
            const std::wstring s = I18n::Get(f.id);
            const int need = width_dlu(s);
            const std::string what = "B-U3 fit: " + code + " " + f.name + " (" +
                                     std::to_string(need) + " DLU vs control " +
                                     std::to_string(f.control_w) + ")";
            TEST_CHECK(!s.empty() && need <= f.control_w - f.margin, what.c_str());
            ++fit_checked;
        }
        // The hint wraps into the 476-DLU static (B-U6fix full width): greedy
        // word-wrap at the pin margin must need at most 2 lines (cy=18 holds
        // two 8-DLU-vertical lines) and no single word may exceed the usable
        // width.
        for (const StringId wrap_id :
             {StringId::OpenAiDeclaredHint, StringId::OpenAiExplainModelHint}) {
            const std::wstring hint = I18n::Get(wrap_id);
            const int usable = req048_detail::kOpenAiFullW - 4;
            int lines = 1;
            int line_w = 0;
            std::wstring word;
            bool word_overflow = false;
            const auto flush_word = [&]() {
                if (word.empty()) return;
                const int ww = width_dlu(word);
                if (ww > usable) word_overflow = true;
                const int add = line_w == 0 ? ww : line_w + 1 + ww;
                if (line_w > 0 && add > usable) {
                    ++lines;
                    line_w = ww;
                } else {
                    line_w = add;
                }
                word.clear();
            };
            for (const wchar_t ch : hint) {
                if (ch == L' ') {
                    flush_word();
                } else {
                    word += ch;
                }
            }
            flush_word();
            const std::string what =
                std::string(wrap_id == StringId::OpenAiDeclaredHint
                                ? "B-U3 hint wrap: "
                                : "F8 explain-hint wrap: ") +
                code + " (" + std::to_string(lines) + " lines)";
            TEST_CHECK(!hint.empty() && !word_overflow && lines <= 2, what.c_str());
        }
    }
    // The sweep really ran over every locale the selector exposes.
    TEST_CHECK(fit_checked == static_cast<int>(fit_locales.size() * std::size(kFit)),
               "B-U3: the fit pin swept every locale (count derived from "
               "GetSupportedUiLocales, not hardcoded)");

    // ---- 261122_0001 B-U6fix (design items 1 + 4c): the closed profile picker
    // is pinned against the measured-worst REALISTIC DERIVED profile name —
    // the name the [저장] path can produce for a real endpoint, per the
    // project's own measurement artifact (tools_tmp_261122_bu6fix/
    // measure_profile_names_out.txt MAXIMA: REALISTIC_WORST px=349; the
    // fixture is re-derived and re-measured by the fix-D run). The fixture: a
    // host at the 24-byte OpenAiHostAbbrev cap + the ASCII " / " separator +
    // the longest measured model id ("o3-mini-2025-01-31-high-reasoning",
    // 33 bytes). The 96-byte PATHOLOGICAL name (kMaxOpenAiProfileNameBytes)
    // is deliberately NOT a closed-box target: a closed CBS_DROPDOWNLIST
    // truncates by OS design and the opened list carries the full name
    // (CB_SETDROPPEDWIDTH, pinned in the profile suite). The pin is
    // locale-independent on purpose — a stored name is user data shown
    // verbatim; the localized ko/ja name TEMPLATES add CJK volume (measured:
    // 430 px for the ko form) and are OPENED-LIST DOMAIN BY DESIGN
    // (fix-D R1-10: the closed box only promises the measured realistic
    // envelope).
    {
        const std::string host24 = "wonderworks-ml-platform1";           // 24 bytes
        const std::string model33 = "o3-mini-2025-01-31-high-reasoning"; // 33 bytes
        TEST_CHECK(host24.size() == 24 && model33.size() == 33,
                   "B-U6fix: the pinned name is the 24-byte host cap + the 33-byte "
                   "measured-worst model id (the measurement artifact's realistic max)");
        const std::string derived =
            MakeOpenAiProfileName(host24, model33, "{h} / {m}");
        const int name_px = width_px(ToUtf16(derived));
        // The measured number, pinned: the bu6fix offline measurement recorded
        // 349 px for this exact pair in the template's 9 pt Segoe UI. The
        // threshold is DERIVED FROM RUNTIME METRICS (fix-D R1-13/g, CR4 F-01)
        // so a high-DPI box cannot false-fail: a hardcoded 349 fails at
        // 144 DPI (this pair really measures ~527 px there), and scaling by
        // the faithful DLU base drifts ~5% (the ABC average rounds down while
        // extents round up — measured with the bu6fix GDI tooling). The ruler
        // is the runtime width of the pre-fix fixture (the 341-px gemini
        // pair, near-identical composition): its ratio to the worst pair is
        // stable within 0.2% across 96/144/192 DPI (349/341, 527/514,
        // 706/689 measured — 261122_0001 fix-E re-measured all three rows
        // with tools_tmp_261122_bu6fix/measure_profile_names_dpi.cpp and
        // preserved them in measure_profile_names_out.txt under "MULTI-DPI
        // RATIO ROWS"; the 96-DPI row reproduces the artifact's original
        // figures, validating the simulation), so expected = 349 x ruler/341
        // inherits exact DPI scaling while still catching any growth or
        // substitution that hits the worst pair's own characters.
        constexpr int kPinnedNamePxAt96Dpi = 349;
        constexpr int kReferenceNamePxAt96Dpi = 341;
        constexpr int kPinnedNameTolerancePxAt96Dpi = 4;
        const std::string reference =
            MakeOpenAiProfileName(host24, "gemini-2.5-pro-exp-03-25-preview", "{h} / {m}");
        const int reference_px = width_px(ToUtf16(reference));
        const int pinned_name_px =
            kPinnedNamePxAt96Dpi * reference_px / kReferenceNamePxAt96Dpi;
        const int pin_tolerance_px = (kPinnedNameTolerancePxAt96Dpi * reference_px +
                                      kReferenceNamePxAt96Dpi - 1) /
                                     kReferenceNamePxAt96Dpi;
        const int base_for_combo = faithful_base_x > 0 ? faithful_base_x : base_x;
        const int need_dlu = (name_px * 4 + base_for_combo - 1) / base_for_combo;
        const int combo_px = req048_detail::kOpenAiProfileComboW * base_for_combo / 4;
        const std::string what =
            "B-U6fix profile fit: the measured worst realistic derived name (" +
            std::to_string(name_px) + " px = " + std::to_string(need_dlu) +
            " DLU at base " + std::to_string(base_for_combo) + ", legacy base " +
            std::to_string(width_dlu(ToUtf16(derived))) + " DLU) fits the " +
            std::to_string(req048_detail::kOpenAiProfileComboW) + "-DLU closed combo (" +
            std::to_string(combo_px) + " px) minus its 4-DLU margin";
        TEST_CHECK(name_px <= pinned_name_px + pin_tolerance_px,
                   "B-U6fix: the measured worst realistic derived name stays at the "
                   "pinned 349 px (96-DPI anchor, metric-derived threshold)");
        TEST_CHECK(name_px <= combo_px - (4 * base_for_combo) / 4, what.c_str());

        // The pathological name does NOT fit the closed box — by design (OS
        // truncation) — and this pin fails if someone "fixes" the dialog by
        // widening the shell until 96 arbitrary bytes fit in the closed box
        // (that would cost ~120 DLU of shell for a name only the 96-byte CAP
        // produces — fix-D R1-10 corrects the old wording: derivation CAN
        // produce 96-byte names; they are the opened list's domain by design,
        // like the 430-px localized ko template form).
        const std::wstring pathological(static_cast<std::size_t>(kMaxOpenAiProfileNameBytes),
                                        L'x');
        const int pathological_px = width_px(pathological);
        TEST_CHECK(pathological_px > combo_px - (4 * base_for_combo) / 4,
                   "B-U6fix: the 96-byte name cap is NOT a closed-box target (it is "
                   "carried by the opened list; the closed box truncates by design)");
        // 261122_0001 fix-D (R1-13/g): the opened-list cap leg is also
        // metric-derived — the shipped opened-list backstop (640 px at 96 DPI,
        // kProfileDroppedWidthMaxPx in openai_settings_window.cpp — not
        // header-visible, so the anchor lives here) is scaled by the same
        // runtime ruler, so the "the cap carries the pathological name +
        // margin" promise is checked at any DPI instead of false-failing
        // past 96 DPI.
        constexpr int kOpenedListCapPxAt96Dpi = 640; // == kProfileDroppedWidthMaxPx
        constexpr int kDroppedWidthMarginPxAt96Dpi = 8; // == kProfileDroppedWidthMarginPx
        const int opened_cap_px =
            kOpenedListCapPxAt96Dpi * reference_px / kReferenceNamePxAt96Dpi;
        const int opened_margin_px =
            (kDroppedWidthMarginPxAt96Dpi * reference_px + kReferenceNamePxAt96Dpi - 1) /
            kReferenceNamePxAt96Dpi;
        TEST_CHECK(pathological_px + opened_margin_px <= opened_cap_px,
                   "B-U6fix: the 96-byte name fits the opened-list cap (the "
                   "kProfileDroppedWidthMaxPx backstop, metric-derived)");
    }

    // Every production control rect lies inside the shell (mirrors kExpected;
    // 261122_0001 fix-D R1-06(a): the U6 hidden-window probe VERIFIED the
    // same sweep against a live dialog in session 261122_0001 — past tense on
    // purpose: the probe is untracked scratch (tools_tmp_261122_bu6fix/,
    // gitignored), not a repeatable control. Its post-fix re-run measured a
    // 3,560-row matrix, 0 clips / 0 defects (u6fix_probe_run.log; methodology
    // in docs/261122_0001_session_openai-profiles-v01010/qa-report-bu6-
    // render-probe.md). The repeatable controls are this per-build suite plus
    // the req048 byte pins — the probe evidence is a session citation, never
    // a standing gate).
    for (const req048_detail::ItemExpectation& exp : req048_detail::kExpected) {
        TEST_CHECK(exp.x >= 0 && exp.y >= 0 &&
                       static_cast<int>(exp.x) + exp.cx <=
                           req048_detail::kOpenAiShellW &&
                       static_cast<int>(exp.y) + exp.cy <=
                           req048_detail::kOpenAiShellH,
                   "B-U3: every control rect is inside the shell");
        TEST_CHECK(exp.cx > 0 && exp.cy > 0, "B-U3: every control has a positive extent");
    }
    // The action row is the widest cluster: [설정 삭제] (x=8 w=142) must not
    // touch OK (x=346), and OK/Cancel right-align to the content edge (484).
    // FIX-073 (C4127): volatile witness keeps the layout-arithmetic pins
    // runtime-evaluated inside TEST_CHECK's `if`.
    const volatile auto openai_right = req048_detail::kOpenAiRight;
    TEST_CHECK(8 + 142 <= 346 && 346 + 64 <= 414 &&
                   414 + 70 == openai_right,
               "B-U3: the action-row buttons keep their gaps and right-align to "
               "the content edge");
    // 261122_0001 B-U6fix: the profile row fills the same content edge — the
    // combo and both buttons plus their 4-DLU gutters end exactly at 484, so the
    // grown shell leaves no dead strip next to the picker.
    TEST_CHECK(req048_detail::kOpenAiEditX + req048_detail::kOpenAiProfileComboW + 4 +
                       req048_detail::kOpenAiProfileSaveW + 4 +
                       req048_detail::kOpenAiProfileDelW ==
                   openai_right,
               "B-U6fix: the profile row (combo + [저장] + [삭제] + gutters) exactly "
               "fills the content width");

    I18n::SetLocale(fit_initial_locale); // suite-state hygiene
    ::SelectObject(dc, old_font);
    ::DeleteDC(dc);
    ::DeleteObject(font);
    ::ReleaseDC(nullptr, screen);

    std::cout << "[DONE] B-U3 label-fit checks: " << (g_test_count - failures_before)
              << ", failures: " << (g_failed_count - failures_before) << std::endl;
}
