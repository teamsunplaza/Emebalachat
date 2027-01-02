#pragma once

// 261116_0003 P5 (language-menu redesign, plan §3 D3 + §4 "Search" + §5 P5):
// the shared searchable language picker ("언어 퀵픽"). ONE popup serves every
// language-selection surface; P6 prepends the "검색…" row to the six flat
// menus and routes the pick here.
//
// The module is split at a hard seam, and the seam is the testability contract:
//
//   SECTION A — namespace language_palette: the PURE logic. Header-inline, zero
//     Win32 calls, no window, no message loop, no global UI state. Everything
//     tests/p5_language_picker_tests.inc exercises lives here: the engine-view
//     filter (SearchLanguages over BuildLanguageMenuView), the best-match
//     preselection, ↑↓ wraparound, Enter/double-click resolution, Esc, the Tab
//     source↔target flip (including the view swap), the empty-query state and
//     the AUTO row's role asymmetry. 261119_0001 U2 (UI-language-89 phase 2)
//     adds the UI-language MODE to this same layer: ONE surface value
//     (PickerSurface::TrayUiLanguage) swaps the engine view for the authored
//     UI-locale pool and turns the Tab flip into a no-op; the keyboard
//     contract is pinned headlessly by tests/p6_ui_language_picker_tests.inc.
//
//   SECTION B — the Win32 window: WS_POPUP + cue-banner EDIT + LISTBOX (standard
//     controls, shell UI font scaled per monitor), its own modal loop, and the
//     REQ-047 D3 deferred-open entry the P6 tray/tooltip code calls. The only
//     window-creating call in the module lives here, behind
//     ShowLanguageSearchPalette — a test never reaches it, and no build step
//     runs it.
//
// Design record (designer report §4.2/§4.3/§4.5, docs/261116_0002_session_
// language-menu-redesign): live filter on EN_CHANGE with the best match
// preselected; ↑↓ (wraps); Enter/double-click commit; Esc cancels; Tab /
// Shift+Tab flips the surface context (출발언어 ↔ 도착언어) and re-seats the
// selection on that context's current language. The committed pick is
// dispatched by P6 through the EXISTING language-change callbacks with the
// registry row's name_en bytes unchanged (LanguagePickerResult::name_en).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>

#include "config.hpp"         // LanguageEngine / LanguageInfo / GetLanguagesForEngine
#include "i18n.hpp"           // GetSupportedUiLocalePickerPool (the UI-language mode's pool)
#include "language_alias.hpp" // SearchLanguages / LanguageSearchHit

namespace emebalachat {
namespace language_palette {

// ===========================================================================
// SECTION A — pure logic (headless; no Win32 call, no window)
// ===========================================================================

// Which of the surface's two roles the popup is currently editing. Tab flips
// it (designer §4.5). The role decides BOTH the engine view — the source role
// keeps the AUTO row, the target role never offers it (AUTO can never be a
// translation target) — and which callback P6 dispatches to.
enum class PickerRole : unsigned char {
    Source = 0,
    Target = 1,
};

// The menu surface that opened the popup. Plan §1 counts six language-selection
// surfaces; they collapse to four surfaces - the first three x two roles - so
// P6 maps the (surface, role) pair onto the existing callbacks:
//   TrayTyping  + Source/Target -> on_select_source_lang / on_select_target_lang
//   TrayTooltip + Source/Target -> on_select_drag_source_lang / on_select_drag_target_lang
//   TooltipPill + Source/Target -> the floating tooltip's src/lang callbacks
//   TrayUiLanguage (261119_0001 U2) + role UNUSED -> the tray's UI-language
//     submenu. A UI-chrome locale has no translation direction, so this surface
//     has one flat pool and the role is dead weight; that is exactly why the
//     surface value doubles as the MODE discriminator: this ONE value swaps the
//     pool to GetSupportedUiLocalePickerPool() and refuses the Tab flip, so no
//     second mode field can ever disagree with it.
// The picker itself never dispatches - it only reports the pair.
enum class PickerSurface : unsigned char {
    TrayTyping = 0,
    TrayTooltip = 1,
    TooltipPill = 2,
    TrayUiLanguage = 3,
};

// One invocation's inputs, latched at open time (the REQ-047 D3 deferred open
// carries this by value: no pointer ever crosses PostMessageW).
struct PickerInit {
    PickerSurface surface = PickerSurface::TrayTyping;
    PickerRole role = PickerRole::Source;
    LanguageEngine engine = LanguageEngine::Auto;
    // 261209_0001 L-02/L-08: the role's CURRENT value, seeded through
    // PickerSeedFromStored. Registry codes/names ("KO"/"Korean") keep their
    // normalized seed; a registered user language keeps its raw stored/native/
    // English/code spelling. "" means unset.
    std::string source_code;
    std::string target_code;
    // 261209_0001 U4: translation rows are merged by the shared menu authority.
    // UI-language mode ignores this vector. Carried by value through the
    // deferred-open latch; no producer pointer survives into the picker.
    std::vector<UserLanguage> user_languages;
};

// Pure state of one picker invocation: query -> ranked hits -> selection.
// Constructed once per open; the window layer owns one instance and forwards
// every user event here. User-row hits point into this object's owned storage,
// so copy/move are deleted and the result payload is always copied by value.

// Every user action the popup understands, expressed as DATA so the whole
// key/mouse contract is testable headlessly: the window layer translates
// WM_KEYDOWN / LBN_DBLCLK into these commands and touches nothing else. Query
// text arrives through PickerState::SetQuery (a string cannot ride an enum).
enum class PickerCommand : unsigned char {
    MoveUp = 0,      // ↑ (wraps)
    MoveDown = 1,    // ↓ (wraps)
    Commit = 2,      // Enter — commits the selected row
    Cancel = 3,      // Esc / click-outside — ends the invocation, no commit
    FlipRole = 4,    // Tab / Shift+Tab — source↔target, view swap
    ActivateRow = 5, // double-click — commits the row that was clicked
};

// What one command did. `committed` carries the row P6 must dispatch;
// `cancelled` means "close, dispatch nothing"; `changed` means the visible
// list/selection moved (the window repaints the LISTBOX from the state).
struct PickerResolution {
    bool committed = false;
    bool cancelled = false;
    bool changed = false;
    const LanguageInfo* row = nullptr;
};

class PickerState {
public:
    PickerState(const PickerState&) = delete;
    PickerState& operator=(const PickerState&) = delete;
    PickerState(PickerState&&) = delete;
    PickerState& operator=(PickerState&&) = delete;

    explicit PickerState(const PickerInit& init) : init_(init), role_(init.role) {
        RefreshHits();
        // Empty query = the unfiltered pool in registry order (the matcher's
        // documented contract); the starting selection is the role's CURRENT
        // language (designer §4.3 "현재 선택" / §4.5 Tab rule), or row 0 when it
        // is not in this engine's list (a cloud-only pin under the local
        // engine) — never -1 while rows exist.
        ReselectRoleCurrent();
    }

    // ---- query (EN_CHANGE) -------------------------------------------------
    // Live filter. The selection RESETS to the best match: SearchLanguages
    // already returns the hits ranked (tier, match kind, registry order), so
    // "row 0" IS the best match — no UI-level re-sort may be added (the
    // CEO's 한국어/korean/koreanisch/한글/KO pins depend on that order).
    // Returns true when at least one row is offered.
    bool SetQuery(std::string_view utf8) {
        query_.assign(utf8.data(), utf8.size());
        RefreshHits();
        selection_ = hits_.empty() ? -1 : 0;
        return !hits_.empty();
    }

    // Back to the invocation's starting state (empty query, whole pool,
    // selection on the role's current language).
    void ClearQuery() {
        query_.clear();
        RefreshHits();
        ReselectRoleCurrent();
    }

    const std::string& query() const noexcept { return query_; }

    // True when the query actually filters. A whitespace-only query is the
    // unfiltered state: FoldLanguageAliasText collapses it to empty, which is
    // exactly what SearchLanguages treats as "no filter".
    bool Filtering() const { return !FoldLanguageAliasText(query_).empty(); }

    // ---- result list -------------------------------------------------------
    const std::vector<LanguageSearchHit>& hits() const noexcept { return hits_; }
    bool HasHits() const noexcept { return !hits_.empty(); }

    // The merged engine-filtered view this invocation searches. Registry
    // pointers are process-stable; synthetic user-row pointers stay valid until
    // the next query/role rebuild. Hits and the pool are rebuilt together.
    const std::vector<const LanguageInfo*>& pool() const noexcept { return combined_pool_; }

    // 261209_0001 U4: TRUE only for an owned synthetic user row, never a
    // registry row that merely shares its code.
    bool IsUserRow(const LanguageInfo* row) const noexcept {
        return UserForRow(row) != nullptr;
    }

    const UserLanguage* UserForRow(const LanguageInfo* row) const noexcept {
        if (row == nullptr) {
            return nullptr;
        }
        for (const auto& owner : user_row_owners_) {
            if (owner.first == row) {
                return owner.second;
            }
        }
        return nullptr;
    }

    std::wstring RowLabel(const LanguageInfo& row) const;

    // ---- selection ---------------------------------------------------------
    int selection() const noexcept { return selection_; }

    // The row under the selection, or nullptr (empty result list).
    const LanguageInfo* selected() const noexcept {
        if (selection_ < 0 || static_cast<std::size_t>(selection_) >= hits_.size()) {
            return nullptr;
        }
        return hits_[static_cast<std::size_t>(selection_)].language;
    }

    // ↑ / ↓ with wraparound (designer §4.5 "Move selection (wraps)"): +1 from
    // the last row lands on row 0, -1 from row 0 lands on the last row.
    // `delta` is any signed step, normalized modulo the hit count. Returns
    // false — leaving the selection at -1 — when nothing is offered.
    // 261116_0003 PR5-04(d): the intermediate arithmetic is widened to long
    // long — `base + delta` computed in int is signed-overflow UB for an
    // extreme delta (production callers pass ±1, but the documented contract
    // is any signed step); the in-range result is cast back to int.
    bool MoveSelection(int delta) {
        const long long n = static_cast<long long>(hits_.size());
        if (n <= 0) {
            selection_ = -1;
            return false;
        }
        const long long base =
            (selection_ < 0) ? -1 : static_cast<long long>(selection_);
        selection_ = static_cast<int>(((base + delta) % n + n) % n);
        return true;
    }
    bool MoveUp() { return MoveSelection(-1); }
    bool MoveDown() { return MoveSelection(1); }

    // A click / hover landing on row `index` (LB_GETCURSEL sync). Out-of-range
    // input is refused and leaves the selection untouched — a click can never
    // fabricate a row that is not in the result list.
    bool SelectRow(int index) {
        if (index < 0 || static_cast<std::size_t>(index) >= hits_.size()) {
            return false;
        }
        selection_ = index;
        return true;
    }

    // ---- resolution --------------------------------------------------------
    // Enter commits the selected row. A double-click commits the row it landed
    // on. Both return nullptr when there is nothing to commit, which is the
    // "Enter is a no-op on an empty state" rule (designer §4.5).
    const LanguageInfo* Commit() const noexcept { return selected(); }
    const LanguageInfo* CommitRow(int index) const noexcept {
        if (index < 0 || static_cast<std::size_t>(index) >= hits_.size()) {
            return nullptr;
        }
        return hits_[static_cast<std::size_t>(index)].language;
    }

    // The dispatch payload: a registry row's own name_en bytes, or a user
    // row's stored name, untouched. This is the flat menu's callback contract,
    // so a pick made in the picker has the same payload as the same menu pick.
    static std::string_view PayloadOf(const LanguageInfo* row) noexcept {
        return row == nullptr ? std::string_view{} : std::string_view{row->name_en};
    }

    // ---- the single command entry (the window layer's ONLY mutation path) ---
    // See PickerCommand / PickerResolution below. `row_index` is used by
    // ActivateRow only (the index the LISTBOX reported). Enter on an empty
    // result list commits nothing and does NOT close (designer §4.5: Enter is
    // a no-op there).
    PickerResolution Apply(PickerCommand command, int row_index = -1) {
        PickerResolution out;
        switch (command) {
            case PickerCommand::MoveUp:
                out.changed = MoveUp();
                return out;
            case PickerCommand::MoveDown:
                out.changed = MoveDown();
                return out;
            case PickerCommand::Commit:
                out.row = Commit();
                out.committed = (out.row != nullptr);
                return out;
            case PickerCommand::Cancel:
                out.cancelled = true;
                return out;
            case PickerCommand::FlipRole:
                // 261119_0001 U2: the resolution reports whether the flip
                // actually moved anything. Every translation surface always
                // flips (FlipRole() returns true, so this stays byte-identical
                // for them); the UI-language mode refuses the flip outright, so
                // the window layer can skip a dead re-seat/repaint.
                out.changed = FlipRole();
                return out;
            case PickerCommand::ActivateRow:
                out.row = CommitRow(row_index);
                out.committed = (out.row != nullptr);
                return out;
        }
        return out; // unreachable: the enum is closed
    }

    // ---- roles (Tab / Shift+Tab) ------------------------------------------
    PickerRole role() const noexcept { return role_; }
    PickerSurface surface() const noexcept { return init_.surface; }
    LanguageEngine engine() const noexcept { return init_.engine; }
    const PickerInit& init() const noexcept { return init_; }

    // The current value of `role` exactly as the caller seeded it.
    std::string_view CodeForRole(PickerRole role) const noexcept {
        return role == PickerRole::Source ? std::string_view{init_.source_code}
                                          : std::string_view{init_.target_code};
    }
    std::string_view CurrentCode() const noexcept { return CodeForRole(role_); }

    // Tab (and Shift+Tab — there are exactly two roles, so both land here).
    // The flip changes the engine VIEW (source keeps AUTO, target never offers
    // it) and re-seats the selection on the new role's current language
    // (designer §4.5). The QUERY IS KEPT on purpose: "type the name once, Tab,
    // pick the other role" is the flow the flip exists for.
    //
    // 261119_0001 U2: the tray's UI-language mode has ONE role - there is no
    // translation direction to flip to - so Tab is a pure no-op there. It
    // returns false and touches NOTHING (role, pool, query, hits, selection),
    // which is what makes the refusal observable to the window layer through
    // PickerResolution::changed. Every other surface keeps the flip verbatim.
    bool FlipRole() {
        if (init_.surface == PickerSurface::TrayUiLanguage) {
            return false;
        }
        role_ = (role_ == PickerRole::Source) ? PickerRole::Target : PickerRole::Source;
        RefreshHits();
        ReselectRoleCurrent();
        return true;
    }

    // ---- ghost row (plan §4 "Ghost row") -----------------------------------
    // The ACTIVE role's pinned language, returned ONLY when the active engine
    // does not offer it (e.g. a cloud-only pin while the local engine is
    // selected). nullptr when it is offered, unknown to the registry, empty, or
    // AUTO (AUTO is a source-only marker, never a "pinned language").
    //
    // P5 owns the PREDICATE only. The ghost ROW itself — the greyed, checked
    // row pinned above the list with its warning outline — is P6 menu scope:
    // a plain LISTBOX cannot express that visual without owner-draw, and the
    // P5 unit must not pre-empt P6's row model. 261209_0001 U4 keeps this
    // registry-only; user ghosts stay in the tray/tooltip menus.
    //
    // 261119_0001 U2: the UI-language mode has no engine view and no engine
    // capability gate, so "pinned but not offered" cannot exist there - the
    // concept is a translation-engine one. nullptr, always, before any lookup.
    const LanguageInfo* PinnedAbsentLanguage() const {
        if (init_.surface == PickerSurface::TrayUiLanguage) {
            return nullptr;
        }
        const std::string_view wanted = CurrentCode();
        if (wanted.empty()) {
            return nullptr;
        }
        const LanguageInfo* row = FindLanguageByCode(wanted);
        if (row == nullptr) {
            row = FindLanguageByName(wanted);
        }
        if (row == nullptr || row->code == "AUTO") {
            return nullptr;
        }
        // Registry-only ghost predicate. User ghosts belong to the tray/tooltip
        // menus, not this list (261209_0001 U4). A registry code claimed by an
        // offered user row is no longer offered as a separate ghost either.
        for (const LanguageInfo* offered :
             GetLanguagesForEngine(init_.engine, /*include_auto=*/true)) {
            if (offered == row) {
                return nullptr;
            }
        }
        return row;
    }

private:
    // Re-derives the view + the ranked hit list from the current (role, query).
    void RefreshHits() {
        user_rows_.clear();
        combined_pool_.clear();
        user_row_owners_.clear();
        hits_.clear();

        // 261119_0001 U2: the UI-language mode keeps its authored pool verbatim,
        // ignoring the translation engine and user-language vector.
        if (init_.surface == PickerSurface::TrayUiLanguage) {
            const auto& authored = GetSupportedUiLocalePickerPool();
            combined_pool_.assign(authored.begin(), authored.end());
            hits_ = SearchLanguages(query_, combined_pool_);
            return;
        }

        // 261209_0001 U4: one merge/capability authority for every translation
        // picker. The view owns Google filtering, local exclusion and dedupe.
        const LanguageMenuView merged = BuildLanguageMenuView(
            init_.engine, role_ == PickerRole::Source, init_.user_languages);
        combined_pool_.reserve(merged.registry.size() + merged.user_group.size());
        for (const LanguageInfo* row : merged.registry) {
            combined_pool_.push_back(row);
        }

        // Two passes (architect 14.3): fill ALL synthetic storage before taking
        // any &user_rows_[i]. Reserving both vectors also prevents reallocation
        // if a malformed view ever contains a null owner.
        user_rows_.reserve(merged.user_group.size());
        user_row_owners_.reserve(merged.user_group.size());
        for (const LanguageMenuRow& menu_row : merged.user_group) {
            if (menu_row.user == nullptr) {
                continue;
            }
            const UserLanguage& user = *menu_row.user;
            LanguageInfo synthetic;
            synthetic.code = user.code;
            synthetic.name_en = UserLanguageStoredName(user);
            synthetic.name_native = user.native_name;
            synthetic.display_short = user.code.empty() ? synthetic.name_en : user.code;
            // Stored-name-backed storage; the picker only searches/prints it.
            synthetic.bcp47 = "en";
            synthetic.engine_mask = 0;
            user_rows_.push_back(std::move(synthetic));
            user_row_owners_.push_back({&user_rows_.back(), &user});
        }
        for (const auto& owner : user_row_owners_) {
            combined_pool_.push_back(owner.first);
        }
        hits_ = SearchLanguages(query_, combined_pool_);

        // 261209_0001 U4 / architect 14.7 follow-up: a coded user row's alias
        // group describes the registry language, not the user's custom native /
        // English names. Search code-less copies through the same matcher so
        // those names work too, then merge only the best match per user row.
        if (!user_rows_.empty()) {
            std::vector<LanguageInfo> name_rows;
            std::vector<const LanguageInfo*> name_pool;
            name_rows.reserve(user_rows_.size());
            name_pool.reserve(user_rows_.size());
            for (const LanguageInfo& row : user_rows_) {
                LanguageInfo name_row = row;
                name_row.code.clear();
                name_rows.push_back(std::move(name_row));
            }
            for (const LanguageInfo& row : name_rows) {
                name_pool.push_back(&row);
            }
            const std::vector<LanguageSearchHit> name_hits = SearchLanguages(query_, name_pool);
            for (const LanguageSearchHit& name_hit : name_hits) {
                if (name_hit.language == nullptr) {
                    continue;
                }
                const std::size_t name_index =
                    static_cast<std::size_t>(name_hit.language - name_rows.data());
                const LanguageInfo* actual =
                    name_index < user_rows_.size() ? &user_rows_[name_index] : nullptr;
                if (actual == nullptr) {
                    continue;
                }
                auto existing = std::find_if(
                    hits_.begin(), hits_.end(),
                    [actual](const LanguageSearchHit& hit) {
                        return hit.language == actual;
                    });
                if (existing == hits_.end()) {
                    LanguageSearchHit user_hit = name_hit;
                    user_hit.language = actual;
                    hits_.push_back(user_hit);
                } else if (name_hit.tier < existing->tier ||
                           (name_hit.tier == existing->tier &&
                            name_hit.match < existing->match)) {
                    *existing = name_hit;
                    existing->language = actual;
                }
            }
            std::stable_sort(hits_.begin(), hits_.end(),
                             [](const LanguageSearchHit& a, const LanguageSearchHit& b) {
                                 if (a.tier != b.tier) {
                                     return a.tier < b.tier;
                                 }
                                 return a.match < b.match;
                             });
        }
    }

    // Selection := the role's current language when the current result list
    // contains it, else row 0 (or -1 when the list is empty).
    void ReselectRoleCurrent() {
        selection_ = -1;
        if (hits_.empty()) {
            return;
        }
        const std::string_view wanted = CurrentCode();
        if (!wanted.empty()) {
            const LanguageInfo* row = FindLanguageByCode(wanted);
            if (row == nullptr) {
                row = FindLanguageByName(wanted);
            }
            if (row != nullptr) {
                for (std::size_t i = 0; i < hits_.size(); ++i) {
                    if (hits_[i].language == row) {
                        selection_ = static_cast<int>(i);
                        return;
                    }
                }
            }
            // 261209_0001 U4: stored names have no registry row. Resolve the
            // owning entry, then match its exact synthetic row by pointer.
            if (const UserLanguage* user = FindUserLanguage(init_.user_languages, wanted)) {
                for (std::size_t i = 0; i < hits_.size(); ++i) {
                    if (UserForRow(hits_[i].language) == user) {
                        selection_ = static_cast<int>(i);
                        return;
                    }
                }
            }
        }
        selection_ = 0;
    }

    PickerInit init_;
    PickerRole role_ = PickerRole::Source;
    std::vector<LanguageInfo> user_rows_;
    std::vector<const LanguageInfo*> combined_pool_;
    std::vector<std::pair<const LanguageInfo*, const UserLanguage*>> user_row_owners_;
    std::string query_;
    std::vector<LanguageSearchHit> hits_;
    int selection_ = -1;
};

// ---- 261116_0003 P6b fix round (PR6-28), re-anchored to the landed P6c
// state (PR6-43 sweep): the shared ghost-suppression gate --------------------
// TRUE when the pinned-absent ghost row must be SUPPRESSED for this request.
// ONE DECISION, consumed by the tray's four language menus (tray.cpp) AND the
// tooltip's two dropdowns (tooltip.cpp) — but the INPUTS are NOT shared: each
// surface resolves its own is_auto / local_host_available view at its own
// menu-open time. Since P6c BOTH halves are wired (PR6-35): main.cpp's
// controller wires the tray's resolver AND the tooltip's SetEngineResolver
// (one call site, deriving all three values from the same persisted config
// snapshot through the tray's own engine mapper). That shared source is why
// the two surfaces now agree in practice; the contract is still
// shared-DECISION / unshared-INPUTS, so each surface stays responsible for
// feeding the live values, never a cached copy. The suppression itself is the
// ROUTER-AWARE decision carried over from the tray's P6a gate (hardened
// across fix rounds r1-r5): only a persisted "auto" whose local host leg is
// live AND whose pair the router would serve locally may treat a pin the
// Google view does not offer as servable. Every other state keeps the
// truthful single-view ghost (the P6a r1-r5 defect class was WRONGFUL
// SUPPRESSION, so a missing/unresolved input must never suppress).
// `preferred_engine` is the tray's collapsed engine index (0 = the Google row
// covering both "google" and "auto"); the tooltip maps its LanguageEngine
// onto the same zero-vs-nonzero axis. Pure: LocalPairReliable (config.hpp)
// is reachable through this header's config.hpp include.
inline bool SuppressPinnedAbsentGhost(const PickerInit& req,
                                      int preferred_engine,
                                      bool is_auto,
                                      bool local_host_available) {
    if (preferred_engine != 0 || !is_auto || !local_host_available) {
        return false;
    }
    return LocalPairReliable(req.source_code, req.target_code);
}

// V10F FUP-02: the picker's window class, defined HERE (SECTION A, one shared
// definition) because the pure exemption predicate below and the Win32
// registration in the .cpp must never drift apart. main.cpp's global-input
// callbacks (mouse-down / drag-release / ESC on the hook threads) exempt our
// own picker window from outside-click dismissal / drag-icon summon / overlay
// Esc through IsLanguagePaletteWindowClass + a same-pid check at the call site.
inline constexpr wchar_t kLanguagePaletteWindowClass[] = L"Emebalachat_LanguageSearchPalette";

// Pure half of the FUP-02 exemption: does this window class name belong to our
// language picker? (The caller owns the WindowFromPoint/ancestor walk and the
// GetWindowThreadProcessId same-pid check; the class compare itself is pure so
// the decision is unit-testable headlessly.)
inline bool IsLanguagePaletteWindowClass(std::wstring_view class_name) noexcept {
    return class_name == kLanguagePaletteWindowClass;
}

// 261209_0001 U2 (owned picker keyboard authority, architect U2): the pure
// half of the keyboard hook's foreground-ownership check. TRUE only when ALL
// THREE hold:
//   - the class name is EXACTLY the language picker's window class (the
//     IsLanguagePaletteWindowClass predicate above; one shared definition);
//   - the window's owning PID is non-zero (GetWindowThreadProcessId reports 0
//     on failure and must never match anything);
//   - that PID is the CURRENT process (the picker runs in-process; a foreign
//     window that happens to reuse our class name is never ours).
// The caller supplies the looked-up class name / window PID so the whole
// matrix is unit-testable headlessly (the Win32 lookup itself lives in
// LanguagePickerOwnsForegroundWindow, SECTION B). Deliberately NOT "any
// same-process window": the settings hub, About, and any console/editor must
// keep their ordinary Enter behaviour while a picker is open somewhere.
inline bool IsLanguagePickerForegroundClass(std::wstring_view class_name,
                                            DWORD window_pid,
                                            DWORD current_pid) noexcept {
    return window_pid != 0 && window_pid == current_pid &&
           IsLanguagePaletteWindowClass(class_name);
}

// 261209_0001 U2: the hook-side per-keydown decision, expressed as DATA so the
// guard's authority boundary is pinned headlessly (architect U2 test
// "reset decision table"). Inputs mirror what LowLevelKeyboardProc computes:
//   generation_changed - the picker session generation moved since the last
//                        keydown (open/close transition, mouse-only included);
//   picker_showing     - LanguagePickerShowing() (a picker modal loop is live);
//   owned_foreground   - LanguagePickerOwnsForegroundWindow() (the foreground
//                        GA_ROOT window is THIS process's palette window).
// Outputs:
//   reset_translation_state - retire the hook's stale K/IME/anchor/double-Ctrl-C
//                             context on a session transition;
//   pass_through_to_picker  - CallNextHookEx so the key (Enter / IME / F9 / …)
//                             reaches the picker instead of changing
//                             translation state.
// Both effects are independent on purpose: the FIRST key typed into a freshly
// opened picker resets AND passes through, and a mouse-only close resets on
// the next editor keydown while taking the normal translation path.
struct OwnedPickerKeyAction {
    bool reset_translation_state = false;
    bool pass_through_to_picker = false;
};

inline OwnedPickerKeyAction DecideOwnedPickerKeyAction(bool generation_changed,
                                                       bool picker_showing,
                                                       bool owned_foreground) noexcept {
    OwnedPickerKeyAction out;
    out.reset_translation_state = generation_changed;
    out.pass_through_to_picker = picker_showing && owned_foreground;
    return out;
}

// 261209_0001 L-02/L-08: one conditional seed for every translation producer.
// A registered user language keeps the raw stored spelling so PickerState can
// resolve its owned row by stored/native/English name or code. Every other
// token keeps the registry normalizer's result, including a registry-name pin
// whose row is claimed by a coded user entry (raw would lose that pin).
inline std::string PickerSeedFromStored(const std::vector<UserLanguage>& user_languages,
                                        std::string_view raw_stored) {
    if (FindUserLanguage(user_languages, raw_stored) != nullptr) {
        return std::string(raw_stored);
    }
    return NormalizeLanguageCode(raw_stored);
}

// 261209_0001 L-04/L-06: translation guidance has three measured forms. The
// selector is pure so the threshold order is testable; the window supplies
// GetTextExtentPoint32W extents from the header's current font and client width.
// Tab / Shift+Tab are unchanged keyboard names (L-03 waiver), not new i18n prose.
enum class TranslationHeaderVariant : unsigned char {
    Full = 0,
    ActiveAndTab = 1,
    ActiveOnly = 2,
};

inline TranslationHeaderVariant SelectTranslationHeaderVariant(
    PickerSurface surface, int available_cx, int full_cx,
    int active_and_tab_cx) noexcept {
    if (surface == PickerSurface::TrayUiLanguage || available_cx <= 0 ||
        full_cx < 0 || active_and_tab_cx < 0) {
        return TranslationHeaderVariant::ActiveOnly;
    }
    if (full_cx > available_cx) {
        return active_and_tab_cx <= available_cx
                   ? TranslationHeaderVariant::ActiveAndTab
                   : TranslationHeaderVariant::ActiveOnly;
    }
    return TranslationHeaderVariant::Full;
}

inline std::wstring TranslationHeaderText(PickerSurface surface,
                                          PickerRole role,
                                          const std::wstring& surface_name,
                                          const std::wstring& source_name,
                                          const std::wstring& target_name,
                                          TranslationHeaderVariant variant =
                                              TranslationHeaderVariant::Full) {
    if (surface == PickerSurface::TrayUiLanguage) {
        return surface_name;
    }
    const std::wstring& current =
        role == PickerRole::Source ? source_name : target_name;
    if (variant == TranslationHeaderVariant::ActiveOnly) {
        return surface_name + current;
    }
    std::wstring text = surface_name + L"  \u21C4  " + current + L"  (Tab)";
    if (variant == TranslationHeaderVariant::Full) {
        const std::wstring& other =
            role == PickerRole::Source ? target_name : source_name;
        text = surface_name + L"  \u21C4  " + current + L"  \u00B7  " + other +
               L"  (Tab / Shift+Tab)";
    }
    return text;
}

} // namespace language_palette

// ===========================================================================
// SECTION B — the Win32 window (never entered by a test, never by a build)
// ===========================================================================

// One invocation's outcome. `committed == false` means Esc / click-outside /
// no row to commit (nothing may be dispatched). `surface`/`role` are echoed
// back so P6 can pick the callback without re-deriving the invocation state,
// and `name_en` is the registry row's name_en (byte-identical payload).
struct LanguagePickerResult {
    bool committed = false;
    language_palette::PickerSurface surface = language_palette::PickerSurface::TrayTyping;
    language_palette::PickerRole role = language_palette::PickerRole::Source;
    std::string code;    // committed registry code ("KO")
    std::string name_en; // committed registry name_en ("Korean")
};

// REQ-047 D3 (plan §4 "Search"): the deferred-open wake-up the P6 tray code
// posts. Distinct WM_APP band: 0x503 verified unused (main.cpp owns 0x400
// engine-modal, 0x500 OpenAI settings, 0x501 gguf manager; 0x502 is FREE —
// load-settings retired, 270101 W1R-3C; tooltip 0x2xx, drag_icon 0x1xx,
// about 0x3xx, language_sync 0x300).
inline constexpr UINT kMsgOpenLanguagePalette = WM_APP + 0x503;

// Latches one pending open and posts a PURE (0,0) wake-up to `controller`
// (no pointer ever crosses PostMessageW — the SEC-ADJ house contract). MUST be
// called from the GUI thread, after the TrackPopupMenuEx dispatch decided the
// user picked the "검색…" row: entering a modal loop synchronously while the
// menu modality tear-down is still in flight is the REQ-047 D3 "minimized
// window, no input" defect. 261116_0003 P6c (PR6-32): the latch is PER-SURFACE
// — `init.surface` selects the slot — so a second post on the SAME surface
// while one is pending is still coalesced (the popup is single-instance per
// surface by design) but can never starve another surface. Returns false when
// the request was coalesced, the post failed (the slot is rolled back,
// nothing consumed it), or the surface tag is out of range (defensive; the
// enum is closed and every producer passes a literal).
bool PostDeferredLanguagePaletteOpen(HWND controller,
                                     const language_palette::PickerInit& init);

// Consumes the latched request for ONE surface (PR6-32; called by the two
// P6c consumers — main.cpp's controller arm for TrayTyping/TrayTooltip, the
// tooltip WndProc for TooltipPill). Returns nullopt when that surface's slot
// is empty. GUI thread only.
//
// The DEFAULT argument is PickerSurface::TooltipPill because the tooltip's
// WndProc arm is the historical no-arg caller: its window is the picker's
// controller for the pill surfaces, and a bare Take() must keep consuming the
// pill slot. main.cpp's controller arm owns the two TRAY surfaces and ALWAYS
// passes its surface explicitly — a defaulted take can never swallow a tray
// slot, and each consumer naming its own surface is what keeps a foreign
// request from ever being dispatched to the wrong pair (defence-in-depth on
// top of the per-surface slots themselves).
std::optional<language_palette::PickerInit> TakeDeferredLanguagePaletteOpen(
    language_palette::PickerSurface surface = language_palette::PickerSurface::TooltipPill);

// Shows the modal picker and runs its OWN message loop, then returns the
// outcome. GUI thread only; the call blocks until the popup closes.
//   owner   - owner HWND for z-order/activation (may be null)
//   init    - the invocation inputs (see PickerInit)
//   anchor  - physical-pixel screen point the popup is clamped around;
//             nullptr = the current cursor position (the tray/REQ-047 D3 path)
LanguagePickerResult ShowLanguageSearchPalette(HWND owner,
                                               const language_palette::PickerInit& init,
                                               const POINT* anchor = nullptr);

// 261116_0003 P6c fix round (PR6-42): TRUE while a language picker's modal
// loop is running (the module's single-instance guard state).
// V10F FUP-02: the flag is a std::atomic<bool> (acquire loads / release
// stores) — it is still written only from the GUI thread (ShowLanguageSearch
// Palette's entry + its OpenGuard), but it is now read from the keyboard/mouse
// HOOK threads too (main.cpp's ESC/dismissal exemptions), so the read side
// needs the atomic + acquire to stay data-race-free. The latch/take module
// state stays GUI-thread-only, same discipline as before. The deferred-open
// arms' contract: an arm that takes the deferred latch MUST consult this
// BEFORE taking — a
// wake-up delivered while a picker is already open arrives NESTED through that
// picker's own hand-rolled pump (GetMessageW(nullptr) drains every message on
// the GUI thread), and a take at that moment would consume a request the
// single-instance guard inside ShowLanguageSearchPalette then refuses to show
// (the PR6-42 silent drop). The nested delivery therefore leaves its request
// latched and exits; the arm whose show() owns the running loop re-takes the
// latched requests after its popup closes and serves them (the drain pass).
bool LanguagePickerShowing();

// ---- 261209_0001 U2 (owned picker keyboard authority) ---------------------
// TRUE when the foreground GA_ROOT window is THIS process's language-picker
// window (exact class + same PID — see the pure
// language_palette::IsLanguagePickerForegroundClass half). Hook-thread-safe:
// the body reads only GetForegroundWindow / GetAncestor / GetClassNameW /
// GetWindowThreadProcessId / GetCurrentProcessId and emits no per-call log.
// It never sends a message, never runs a GUI
// callback, never enumerates HWNDs, never takes a lock, never logs content,
// and never waits. Failure to identify the window (null foreground, class
// lookup 0 or truncated, PID lookup 0) returns false, which leaves the
// ordinary translation path in charge — documented fail-open: at worst one
// Enter typed into the picker is treated as a translation request, no data
// loss. The predicate says nothing about whether a picker is open; the hook
// combines it with LanguagePickerShowing() (and ONLY then probes it, so an
// idle hook thread pays no Win32 lookup and emits no log line per keystroke).
bool LanguagePickerOwnsForegroundWindow();

// The picker session generation: +1 when a picker open is committed
// (ShowLanguageSearchPalette entry) and +1 when its OpenGuard tears the
// session down (every close path — Esc, commit, deactivate, exception). The
// hook thread reads it on each keydown; a change retires the stale
// translation context (K/epoch/line-break, IME composing, anchor,
// double-Ctrl-C time) BEFORE any translation side effect, which is what makes
// a mouse-only open/close (zero keystrokes inside the picker) clean up after
// itself on the next real editor input. Atomic acquire load / release bump;
// safe from any thread. Monotonic for the process lifetime.
uint64_t LanguagePickerSessionGeneration() noexcept;

// The two generation bump sites, named so the session-transition contract is
// headlessly testable without ever creating a window (a unit test never
// reaches ShowLanguageSearchPalette). Production calls them from exactly
// those two places; each bumps by exactly 1.
void NoteLanguagePickerSessionOpened() noexcept;
void NoteLanguagePickerSessionClosed() noexcept;

} // namespace emebalachat
