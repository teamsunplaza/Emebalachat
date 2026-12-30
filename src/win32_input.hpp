#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

// 261108_0002 (WS2): the same-line prefix splitter below needs the script
// predicates (ContainsKorean/ContainsLatin/...) and DecodeNextCodePoint /
// EqualsIgnoreCaseAscii. Both headers are dependency-free (STL only), and
// smart_bypass.hpp is already included by worker.cpp/run_tests.cpp BEFORE this
// header, so the include order stays harmless (pragma once).
#include "smart_bypass.hpp"
#include "unicode_utils.hpp"

namespace emebalachat {

// Synthetic input marker placed in dwExtraInfo to prevent recursive hook
// re-entry. L2 fix: this is now a per-process random value chosen at process
// startup instead of the old compile-time constant 0x1337BEEF, which any local
// process could hardcode to make our hooks silently ignore spoofed synthetic
// events. Note (accepted-risk documentation): dwExtraInfo filtering remains a
// heuristic dedupe hint, NOT an integrity boundary - a determined local
// attacker with read access to this process's memory can still observe the
// value. Raising the bar from "trivially guessable constant" to "per-process
// secret" closes the casual-spoofing path with zero behavior change, because
// every producer and consumer resolves the same symbol within this process.
extern const DWORD EXTRA_INFO_MARKER;

// Snapshot of clipboard state across translation swaps
struct ClipboardBackup {
    std::optional<std::wstring> text;
    std::vector<std::pair<UINT, std::vector<uint8_t>>> formats;

    // R1-6 (v0.10.4 sweep, 261029_0001): the clipboard sequence number observed
    // while BackupClipboard held the clipboard OPEN, i.e. the sequence of the
    // exact state this snapshot reproduces (nobody else can write while we own
    // the open clipboard). 0 = never sampled (default-constructed / caller-built
    // backup). RestoreClipboard uses it to prove the clipboard still holds that
    // same state: a snapshot that matches the live sequence needs no replay, and
    // an EmptyClipboard-based replay of it could only destroy data.
    DWORD seq_at_backup = 0;
    // R1-20: true when at least one format exceeded kClipboardBackupFormatCap
    // and was therefore NOT captured. The snapshot is PARTIAL - replaying it
    // empties the clipboard and cannot reproduce the skipped format, so the
    // restore decision treats a partial snapshot as "never empty on top of it"
    // (see DecideClipboardRestore) and only reports the shape in the diag log.
    bool partial = false;
    // Input P2-3 (v0.10.5): true when the clipboard held ZERO formats at
    // backup time (CountClipboardFormats() == 0 while we owned the open
    // clipboard). The snapshot then has no payload, so the restore ladder
    // refuses to replay it - but the paste path's temporary translated text
    // must not LINGER on a clipboard that was originally empty. RestoreClipboard
    // uses this flag (plus the own-write sequence guard) to EmptyClipboard()
    // back to the original empty state; it never destroys a write made after
    // ours. Default false keeps every caller-built backup on the legacy path.
    bool was_originally_empty = false;
};

// Returns true if format is a GDI handle (CF_BITMAP, CF_PALETTE, CF_METAFILEPICT, CF_ENHMETAFILE)
// which cannot be duplicated via GlobalAlloc/GlobalLock.
bool IsGdiClipboardFormat(UINT format);

// Flushes Korean/CJK IME composition buffer by sending synthetic VK_RIGHT with EXTRA_INFO_MARKER + 10ms delay.
void FlushIme();

// Multi-line block fix: selects the message block from the start of the text
// flow to the cursor (Shift+Home then Ctrl+Shift+Home, extending the selection
// from line start back to the beginning of the input's text). Replaces the old
// line-only boundary, which captured ONLY the last physical line of a multi-line
// typed/pasted block, so Enter-translate replaced just that last line in every
// non-whitelisted app (browser chat boxes, editors) and left the preceding
// lines untranslated. Works identically for every script/language because the
// selection primitive is pure keyboard geometry, not text inspection.
bool SelectMessageBlock();

// Sends Ctrl+C to copy current selection to clipboard.
bool CopySelection();

// Sends Ctrl+V to paste clipboard contents into target control.
bool PasteSelection();

// Backs up clipboard contents safely skipping GDI objects.
bool BackupClipboard(ClipboardBackup& out, DWORD timeout_ms = 100);

// Restores previously backed up clipboard formats.
//
// R1-6/R1-20 (v0.10.4 sweep, 261029_0001): this primitive NEVER destroys
// clipboard content it cannot reproduce. It writes only when the snapshot is
// non-empty AND the live clipboard still holds the caller's own last write (the
// calling TASK's, when a ClipboardTaskScope is installed - see the FIX-B1 note
// below); every other case leaves the clipboard BYTE-IDENTICAL and reports
// through the return value (see DecideClipboardRestore for the exact ladder):
//   - failed/empty backup (BackupClipboard returned false, or the clipboard
//     carried nothing capturable) -> no EmptyClipboard, returns false. The old
//     code emptied the clipboard first and restored nothing, permanently
//     wiping whatever the user had copied.
//   - anything written after OUR last write (the user copied during the
//     multi-second translation, a clipboard manager wrote, ...) -> user content
//     WINS: no restore, returns false, shape-only log line.
//   - nothing written since the snapshot (current sequence == seq_at_backup)
//     -> nothing to do, returns true: the ORIGINAL content is confirmed in
//     place. This is also the R1-20 guard: a live >4 MiB format that the
//     backup cap skipped survives because no EmptyClipboard is ever issued.
//   - Input P2-3 (v0.10.5): a snapshot that captured an ORIGINALLY EMPTY
//     clipboard (was_originally_empty) has no payload, so the ladder below
//     still refuses to replay it; RestoreClipboard then empties the clipboard
//     back IF AND ONLY IF the live sequence proves it still holds this
//     process's OWN write (the translated paste text) - a user copy made
//     after the paste always wins and is left untouched.
// FIX-B1 (R2-2, 261029_0001): "OUR last write" is the calling TASK's own write
// when a ClipboardTaskScope is installed (the pipeline worker), not the
// process's last write, so a tooltip copy during the translation is a foreign
// write here. The paste path additionally re-baselines BEFORE it overwrites the
// clipboard (RebaselineClipboardBeforePaste), so a mid-task user copy is
// re-published instead of being destroyed by the paste write.
bool RestoreClipboard(const ClipboardBackup& in, DWORD timeout_ms = 100);

// ---- R1-6 / R1-20 restore-safety contract (261029_0001) ---------------------
// Four independent review seats (code step5 F-01, sec k3agent SRV-3, sec
// mimopro F3, env F1/F5) confirmed the same three data-loss paths. The
// decision below is a PURE function of the three sequence numbers so the whole
// matrix is unit-testable without touching the session's real clipboard.
enum class ClipboardRestoreAction : unsigned char {
    SkipEmptyBackup,  // snapshot carries nothing -> never EmptyClipboard
    SkipForeignWrite, // someone else wrote after our last write -> keep it
    AlreadyIntact,    // sequence is still the snapshot's -> nothing to do
    Restore,          // clipboard holds OUR last write -> replay the snapshot
};

// Decision ladder, in this order (the order IS the contract):
//   1. no payload                         -> SkipEmptyBackup
//   2. current == backup.seq_at_backup    -> AlreadyIntact
//   3. own_write_seq == 0 || current != own_write_seq -> SkipForeignWrite
//   4. otherwise                          -> Restore
// Rules 1-3 never write; rule 4 is the only LADDER branch that may
// EmptyClipboard, and it does so only when the clipboard provably holds this
// process's own last write (so the data being replaced is ours, never a copy
// the user just made). RestoreClipboard has ONE further EmptyClipboard site
// outside this pure ladder: the Input P2-3 originally-empty restore (see the
// RestoreClipboard contract above), gated on the same own-write proof.
// FIX-B1 (R2-2): `own_write_seq` is the CALLING TASK's stamp when a
// ClipboardTaskScope is active (OwnClipboardWriteSeq() resolves it), so a
// concurrent writer of this process (the tooltip copy) can never satisfy rule 4
// and have the pre-task snapshot replayed over it.
ClipboardRestoreAction DecideClipboardRestore(const ClipboardBackup& backup, DWORD current_seq,
                                              DWORD own_write_seq);

// What RestoreClipboard reports for the non-writing decisions. AlreadyIntact
// means the ORIGINAL content is confirmed in place (the F7 contract callers
// disarm on), while the two skip decisions report false: nothing of the user's
// was put back, so the caller must keep its own fallback armed.
constexpr bool ClipboardRestoreReportsConfirmed(ClipboardRestoreAction action) {
    return action == ClipboardRestoreAction::AlreadyIntact;
}

// True when the snapshot carries anything worth replaying (text or formats).
constexpr bool HasClipboardBackupPayload(const ClipboardBackup& backup) {
    return backup.text.has_value() || !backup.formats.empty();
}

// R1-6: may a caller ARM its scope-exit restorer for this backup? A backup that
// failed, or that captured nothing capturable (a clipboard holding only GDI
// formats), has nothing to restore - arming it is how the old code reached the
// empty-snapshot EmptyClipboard. One shared definition for worker.cpp's
// RestorerGuard and the unit tests.
constexpr bool ClipboardRestoreArmable(bool backup_ok, const ClipboardBackup& backup) {
    return backup_ok && HasClipboardBackupPayload(backup);
}

// Sequence number of this process's last clipboard WRITE (SetClipboardText, a
// confirmed Ctrl+C capture, or a completed restore). 0 = this process has not
// written the clipboard since startup (unknown -> treat as "not ours").
//
// FIX-B1 (R2-2, 261029_0001): the value is TASK-SCOPED when the calling thread
// has a ClipboardTaskScope installed (see below) - the scope's own stamp - and
// the process-wide stamp otherwise. A translation task therefore never shares
// its "my write" slot with another writer of this process.
DWORD OwnClipboardWriteSeq();

// Records that the clipboard NOW holds a payload this process just wrote, i.e.
// re-samples OwnClipboardWriteSeq(). Every writer in this module calls it. It is
// exported because RestoreClipboard's sequence guard needs EVERY writer to
// participate: a raw Win32 clipboard write that skips it (test fixtures, a
// future module) makes the next restore REFUSE (fail-safe: nothing destroyed)
// instead of replaying a snapshot over it.
// With an active ClipboardTaskScope the stamp lands in that scope only; the
// process-wide slot then keeps whatever the last NON-task writer left there.
void NoteOwnClipboardWrite();

// ---- FIX-B1 (R2-2/R2-4, 261029_0001): per-task clipboard write ownership ----
// R1-6 recorded "this process's last clipboard write" in ONE process-wide
// slot. A translation task lives for seconds (capture chord -> engine ->
// paste), so that slot was shared with every other writer of the process. The
// tooltip's user-initiated "copy" button writes through the same slot: when the
// user copied the translation while a task was in flight, the task's restore
// saw current == own and replayed the PRE-TASK snapshot over the user's copy
// (code-mimo F-02 / sec-mimo R2-2 / sec-gemini F-03, three seats).
//
// A task now installs a ClipboardTaskScope for its whole body (worker.cpp
// ExecuteTask). While it is active on the calling thread, NoteOwnClipboardWrite()
// and OwnClipboardWriteSeq() resolve to THAT task's stamp, so no other writer
// can satisfy its rule-4 ("the clipboard holds our write") test:
//   - the tooltip copy writes through SetClipboardTextAsUserCopy(): a USER
//     write, which clears the process slot and never touches a task scope, so a
//     concurrent task restore sees a foreign sequence (SkipForeignWrite);
//   - the unit tests install no scope and keep the exact pre-fix process-wide
//     behaviour (the fallback slot);
//   - the DRAG path installs its own scope too (FIX-B2: main.cpp's
//     run_drag_translate declares one before the capture chord), so a drag
//     capture and a pipeline paste can never read each other's stamp.
// Scopes nest (the destructor restores the outer one). A scope is a plain stack
// object in the task body - never copied, never shared across threads.
class ClipboardTaskScope {
public:
    ClipboardTaskScope() noexcept;
    ~ClipboardTaskScope();
    ClipboardTaskScope(const ClipboardTaskScope&) = delete;
    ClipboardTaskScope& operator=(const ClipboardTaskScope&) = delete;

private:
    // Written by NoteOwnClipboardWrite()/NoteUserClipboardCopy() only, read by
    // OwnClipboardWriteSeq(). 0 = this task has not written the clipboard yet.
    DWORD own_write_seq_ = 0;
    ClipboardTaskScope* previous_ = nullptr; // enclosing scope on this thread
    bool installed_ = false;
    friend DWORD OwnClipboardWriteSeq();
    friend void NoteOwnClipboardWrite();
    friend void NoteUserClipboardCopy();
};

// Products of RebaselineClipboardBeforePaste(), in decision order:
//   1. the live clipboard still holds this task's own write -> SameAsTaskWrite
//   2. a foreign write was observed AND re-stashed       -> StashedUserCopy
//   3. a foreign write was observed but unreadable       -> StashFailed
//   4. no usable sequence on one side                    -> SequenceUnknown
enum class ClipboardPrePasteRebaseline : unsigned char {
    SameAsTaskWrite,
    StashedUserCopy,
    StashFailed,
    SequenceUnknown,
};

// True only on positive evidence of a foreign write: both sequence numbers are
// known AND differ. A zero on either side means "unknown" (no window-station
// access, or the task never wrote), and the caller keeps the pre-fix behaviour
// instead of re-stashing on a guess.
constexpr bool ClipboardForeignWriteObserved(DWORD live_seq, DWORD task_seq) {
    return live_seq != 0 && task_seq != 0 && live_seq != task_seq;
}

// FIX-B1: the pre-paste re-baseline (fix-list R2-4 option (a), "stash and
// re-publish"). Called immediately BEFORE PasteAndRestore's SetClipboardText.
// PasteAndRestore destroys whatever the clipboard holds, so a copy the user made
// during the multi-second translation is lost before the restore ladder even
// runs (the unrebaselined restore then sees our own paste write and replays the
// pre-task snapshot - F-02). When ClipboardForeignWriteObserved() holds, the
// LIVE clipboard is captured into `out_stash` (same per-format cap as
// BackupClipboard) and the caller must restore THAT after the paste, so the
// user's latest copy is re-published instead of the pre-task snapshot.
// `task_seq` is resolved like the restore ladder does: this task's own write
// when it has one, otherwise `backup.seq_at_backup` (a task whose capture chord
// never confirmed must still notice a mid-task copy).
ClipboardPrePasteRebaseline RebaselineClipboardBeforePaste(const ClipboardBackup& backup,
                                                           ClipboardBackup& out_stash,
                                                           DWORD timeout_ms = 100);

// Retrieves CF_UNICODETEXT from Windows clipboard.
std::wstring GetClipboardText(DWORD timeout_ms = 100);

// 261229 W6 (vision explain): the SINGLE file path of a CF_HDROP clipboard
// payload (the Explain capture copy produced a file drop — the user selected
// or dropped a file). Returns empty when the clipboard holds no drop, more
// than one file, or a non-file payload, so the caller keeps the text-only
// behavior. Read-only; never takes clipboard ownership.
std::wstring GetClipboardDroppedFile(DWORD timeout_ms = 100);

// ---- 261229_0003 B (U6, vision explain): clipboard-image capture leg -------
// A Ctrl+C over a picture (webpage image drag) puts CF_PNG / CF_DIBV5 /
// CF_DIB / CF_BITMAP on the clipboard with EMPTY text, so the W6 text + file
// legs find nothing and the popover says "no text to explain". This block
// normalizes such a payload to PNG bytes IN MEMORY (WIC, no temp files, ever)
// so main.cpp's explain trigger can stage it on the EXISTING attach channel.
// Everything here is fail-soft: any error returns empty and the caller keeps
// today's notices byte-identical. Staging only — the explain consent planner
// still owns egress (unchanged ordering in main.cpp).

// Hard caps for a clipboard image candidate (source-side facts):
//   * bytes   <= 15 MiB — the SAME number as the file leg's
//              kMaxExplainImageFileBytes (openai_compatible_client.hpp);
//              tests/261229_b_image_capture_tests.inc pins the equality;
//   * pixels  <= 16 MP (4096^2) — a larger source is an abuse shape: reject;
//   * long edge <= 4096 — a larger source is DOWNSCALED inside the WIC chain
//              (aspect preserved, never upscaled), not rejected.
inline constexpr std::size_t kClipboardImageMaxSourceBytes = 15u * 1024u * 1024u;
inline constexpr std::uint64_t kClipboardImageMaxPixels = 16ull * 1024ull * 1024ull;
inline constexpr std::uint32_t kClipboardImageMaxLongEdge = 4096;

// The registered "PNG" clipboard format id (RegisterClipboardFormatW(L"PNG");
// the SDK defines no CF_PNG constant). Cached per process; never 0 after the
// first call unless the OS refuses the registration.
UINT ClipboardImagePngFormatId();

// Pure read-order table (the format-priority contract for the explain image
// leg): CF_PNG (the registered id, PASSED IN so the unit test can pin the
// ordering without touching the real clipboard) > CF_DIBV5 > CF_DIB >
// CF_BITMAP. Returns the first priority format present in `available`, or 0
// when the clipboard carries no image format at all. No Win32 contact.
UINT SelectClipboardImageFormat(UINT png_format, const UINT* available,
                                std::size_t available_count);

// Source-side cap verdict (pure). width/height == 0 means "dimensions not
// known yet" and only the byte cap is evaluated (the pre-decode call site);
// the post-decode call passes the real dimensions for the pixel cap.
enum class ClipboardImageSourceCap : unsigned char {
    kWithinCaps,
    kBytesTooLarge,  // > kClipboardImageMaxSourceBytes (15 MiB)
    kPixelsTooLarge, // > kClipboardImageMaxPixels (16 MP)
};

constexpr ClipboardImageSourceCap ClassifyClipboardImageSourceCap(
    std::size_t source_bytes, std::uint32_t width, std::uint32_t height) {
    if (source_bytes > kClipboardImageMaxSourceBytes) {
        return ClipboardImageSourceCap::kBytesTooLarge;
    }
    if (width != 0 && height != 0 &&
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) >
            kClipboardImageMaxPixels) {
        return ClipboardImageSourceCap::kPixelsTooLarge;
    }
    return ClipboardImageSourceCap::kWithinCaps;
}

// Aspect-preserving downscale target for the long-edge cap (pure). NEVER
// upscales: a source already within `max_edge` returns unchanged. Rounds to
// nearest (half up) with a minimum of 1 px per side, so an extremely thin
// source (e.g. 100000x1) still decodes after the scale.
struct ClipboardImageScale {
    std::uint32_t width;
    std::uint32_t height;
    // C++20 defaulted equality so the unit tests pin the downscale math
    // field-wise (261229_0003 B).
    constexpr bool operator==(const ClipboardImageScale&) const = default;
};

constexpr ClipboardImageScale ScaleClipboardImageToLongEdge(std::uint32_t width,
                                                            std::uint32_t height,
                                                            std::uint32_t max_edge) {
    if (width == 0 || height == 0 || max_edge == 0) {
        return {width, height};
    }
    const std::uint32_t long_edge = width > height ? width : height;
    if (long_edge <= max_edge) {
        return {width, height}; // within the cap: byte-identical pass-through
    }
    const auto scaled = [max_edge, long_edge](std::uint32_t dim) -> std::uint32_t {
        const std::uint64_t num =
            static_cast<std::uint64_t>(dim) * max_edge + long_edge / 2;
        const std::uint64_t out = num / long_edge;
        if (out == 0) return 1;
        if (out > UINT32_MAX) return UINT32_MAX;
        return static_cast<std::uint32_t>(out);
    };
    return {scaled(width), scaled(height)};
}

// The normalized product: PNG bytes (every source metadata/textual chunk
// dropped by the WIC re-encode) plus the FINAL dimensions after the downscale.
struct ClipboardImagePng {
    std::vector<std::uint8_t> png;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    explicit operator bool() const { return !png.empty(); }
};

// Byte-source normalizer — the unit-test seam AND the reader's shared body:
// decode CF_PNG / CF_DIBV5 / CF_DIB bytes with WIC -> cap checks (bytes
// before the decode, pixels after) -> downscale to kClipboardImageMaxLongEdge
// when needed (aspect preserved, never upscale) -> PNG encode IN MEMORY.
// The re-encode IS the metadata strip: only decoded pixels are written.
// Fail-soft: returns empty on every error (bad format id, corrupt bytes,
// over-cap source, WIC failure). CF_BITMAP is refused here by design — it is
// a GDI handle, not bytes; ReadClipboardImagePng owns that path. Every
// staging copy made inside is zeroized before return; no temp files ever.
ClipboardImagePng NormalizeClipboardImageSource(const void* data, std::size_t size,
                                                UINT format);

// Full read: opens the clipboard (the ScopedClipboard backoff idiom — the
// same open contract as GetClipboardText/GetClipboardDroppedFile), picks the
// highest-priority available image format through SelectClipboardImageFormat,
// and normalizes it in memory. Read-only (never takes clipboard ownership),
// fail-soft empty on any failure, no temp files. Call it while the capture's
// own copy chord output is still live on the clipboard (main.cpp reads
// BEFORE RestoreNow), inside an active ClipboardTaskScope capture.
ClipboardImagePng ReadClipboardImagePng(DWORD timeout_ms = 100);

// 261230: GDI-bitmap entry into the SAME WIC normalization chain used by the
// CF_BITMAP clipboard leg (pixel cap BEFORE the WIC conversion, long-edge
// downscale to 4096, PNG re-encode in memory). The bitmap is borrowed
// read-only (never DeleteObject'd here). Exported for the screen-region
// capture below AND for the headless unit tests, which construct a synthetic
// DIB section in memory and pin the DIB -> PNG product without a real screen.
ClipboardImagePng NormalizeClipboardImageFromHbitmap(HBITMAP hbm);

// ---- 261230: screen-region pixel capture fallback for Explain -------------
// A drag-select over an IMAGE inside a PDF / image viewer puts NOTHING on the
// clipboard (no text, no file, no bitmap), so the clipboard image leg above
// finds nothing. The explain capture then falls back to BitBlt of the EXACT
// drag rectangle in physical screen pixels. Scope is hard-bounded: only the
// drag rect (never the full screen), only at the explicit explain trigger,
// and only after the console/password pre-capture gates have passed.
//
// Rects with either extent below 8px (zero/negative area and accidental
// 1-3px clicks) are refused BEFORE any GDI work.
// The capture reuses NormalizeClipboardImageFromHbitmap, so the SAME caps
// apply: >16 MP source refused before allocation, encoded PNG >15 MiB fails
// closed, long edge downscaled to 4096, metadata stripped by the re-encode.
// The DIB bits are zeroized and the GDI objects released on every path.
constexpr bool ScreenCaptureRectUsable(const RECT& screen_rect_physical) {
    // 261230: double/triple-click gestures can produce a 1-3px rect. Refuse
    // either extent below 8px (above the 4px default drag threshold) so an
    // accidental click can never offer a meaningless screenshot.
    constexpr int kMinScreenCaptureExtentPx = 8;
    return screen_rect_physical.right - screen_rect_physical.left >=
               kMinScreenCaptureExtentPx &&
           screen_rect_physical.bottom - screen_rect_physical.top >=
               kMinScreenCaptureExtentPx;
}

// BitBlt the rect (physical virtual-screen pixels; the app is Per-Monitor V2
// aware, so the low-level mouse hook coordinates are already physical) into a
// top-down 32bpp DIB and normalize it to PNG. Fail-soft empty on every error
// (degenerate rect, over the pixel cap, GDI/BitBlt/WIC failure). No clipboard
// contact of any kind, no temp files, no caching: the bytes live only in the
// returned buffer, which the caller scrubs after staging.
ClipboardImagePng CaptureScreenRectPng(const RECT& screen_rect_physical);

// ---- 261230: UIA element expansion for a SMALL drag over an image --------
// A small drag across an embedded webpage image selects only a few pixels of
// it. The explain fallback can ask UI Automation for the whole ELEMENT under
// the drag center and capture that instead, so the model sees the picture
// rather than a sliver. Everything below is fail-soft: a gesture that does
// not qualify, or any UIA/COM error, keeps the original drag rect.
//
// Pure geometry, NO UIA ControlType dependency (Chrome/Edge expose <img>
// loosely; the IMPURE helper below applies the Image ControlType gate): the
// ancestor walk decides what counts as an element. Bounds:
//   * the gesture is SMALL: max(drag width, height) <= 48 px, and the drag
//     must still pass ScreenCaptureRectUsable (the 8 px floor);
//   * the element CONTAINS the drag rect with a +/-4 px per-edge tolerance;
//   * both element extents are >= 32 px (a real picture, not a strip);
//   * element area is between 4x and 400x the drag area (a few pixels never
//     expand into a whole-page screenshot, and a barely-larger box is not
//     worth a UIA round trip).
inline constexpr std::int64_t kScreenCaptureSmallGestureMaxExtentPx = 48;
inline constexpr std::int64_t kScreenCaptureElementMinExtentPx = 32;
inline constexpr std::int64_t kScreenCaptureElementContainsTolerancePx = 4;
inline constexpr std::int64_t kScreenCaptureElementMinAreaRatio = 4;
inline constexpr std::int64_t kScreenCaptureElementMaxAreaRatio = 400;
// Ancestor-walk cap for the impure helper below: the element under the drag
// center is depth 0 and at most this many levels are visited.
inline constexpr int kScreenCaptureElementExpandMaxAncestorDepth = 8;
// 261230 review (both security seats): total wall-clock budget of the whole
// UIA query (GetTickCount64). Over budget -> abort, keep the drag rect.
inline constexpr unsigned long long kScreenCaptureElementExpandBudgetMs = 2000;
// 261231 FIX 3: node cap for the Group-candidate text probe. Chrome/Edge
// expose an <img> WITHOUT alt text as UIA_GroupControlTypeId, so a Group may
// win the walk when a bounded subtree scan (this many nodes through
// GetFirstChildElement/GetNextSiblingElement) finds no Text/Edit/Document
// descendant and no non-empty Name on the candidate or any descendant (a
// Hyperlink/Button/Static name carries text too). Image candidates never pay
// this scan.
inline constexpr int kScreenCaptureElementTextScanMaxNodes = 64;

// 261231 FIX 3 hardening: the probe's text-bearing classes, mapped from the
// UIA ControlType ids by the real adapter below. The scan itself is a pure
// traversal over this seam so the fake-tree behavior tests need no COM.
enum class ElementTextProbeType : unsigned char {
    kOther = 0,
    kText,     // UIA_TextControlTypeId
    kEdit,     // UIA_EditControlTypeId
    kDocument, // UIA_DocumentControlTypeId
    kGroup,    // UIA_GroupControlTypeId
    kImage,    // UIA_ImageControlTypeId
};

// Opaque raw-view tree the bounded probe walks. The real adapter keeps every
// element alive for the probe's duration; the tests drive a fake tree.
class ElementTextProbeTree {
public:
    virtual ~ElementTextProbeTree() = default;
    virtual ElementTextProbeType ControlType(const void* node) const = 0;
    virtual bool HasNonEmptyName(const void* node) const = 0;
    virtual bool FirstChild(const void* node, void*& out) = 0;
    virtual bool NextSibling(const void* node, void*& out) = 0;
};

// 261231 FIX 3 hardening: true = TEXT-BEARING, i.e. a Group candidate must be
// REJECTED. The candidate's OWN non-empty Name rejects it (the scan starts at
// the first child of the root, so a named text-wrapper Group used to pass),
// and every descendant whose type is Text/Edit/Document or whose Name is
// non-empty rejects it. Budget exhaustion FAILS CLOSED (true): an unfinished
// scan has proven nothing, so the Group is not accepted as image-only.
bool ElementSubtreeHasText(ElementTextProbeTree& tree, const void* root,
                           int& budget);

constexpr bool ScreenCaptureDragIsSmallGesture(const RECT& drag) {
    const std::int64_t w = static_cast<std::int64_t>(drag.right) - drag.left;
    const std::int64_t h = static_cast<std::int64_t>(drag.bottom) - drag.top;
    if (w <= 0 || h <= 0) return false;
    const std::int64_t longest = w > h ? w : h;
    return longest <= kScreenCaptureSmallGestureMaxExtentPx;
}

constexpr bool ClassifyElementExpandCandidate(const RECT& drag, const RECT& element) {
    if (!ScreenCaptureRectUsable(drag) || !ScreenCaptureDragIsSmallGesture(drag)) {
        return false;
    }
    const std::int64_t drag_w = static_cast<std::int64_t>(drag.right) - drag.left;
    const std::int64_t drag_h = static_cast<std::int64_t>(drag.bottom) - drag.top;
    const std::int64_t elem_w = static_cast<std::int64_t>(element.right) - element.left;
    const std::int64_t elem_h = static_cast<std::int64_t>(element.bottom) - element.top;
    if (elem_w < kScreenCaptureElementMinExtentPx ||
        elem_h < kScreenCaptureElementMinExtentPx) {
        return false;
    }
    const std::int64_t tol = kScreenCaptureElementContainsTolerancePx;
    if (static_cast<std::int64_t>(element.left) >
            static_cast<std::int64_t>(drag.left) + tol ||
        static_cast<std::int64_t>(element.top) >
            static_cast<std::int64_t>(drag.top) + tol ||
        static_cast<std::int64_t>(element.right) <
            static_cast<std::int64_t>(drag.right) - tol ||
        static_cast<std::int64_t>(element.bottom) <
            static_cast<std::int64_t>(drag.bottom) - tol) {
        return false;
    }
    // The small-gesture gate bounds the drag area (<= 48*48), so max_area is
    // at most 921,600 px; rejecting an oversized extent against it keeps the
    // product below in range and never overflows.
    const std::int64_t drag_area = drag_w * drag_h;
    const std::int64_t min_area = drag_area * kScreenCaptureElementMinAreaRatio;
    const std::int64_t max_area = drag_area * kScreenCaptureElementMaxAreaRatio;
    if (elem_w > max_area || elem_h > max_area) return false;
    const std::int64_t elem_area = elem_w * elem_h;
    return elem_area >= min_area && elem_area <= max_area;
}

// Query UI Automation for the element under the drag center and walk up to
// kScreenCaptureElementExpandMaxAncestorDepth ancestors (the raw view walker's
// GetParentElement); read each CurrentBoundingRectangle (physical pixels) and
// take the FIRST rect passing ClassifyElementExpandCandidate that also clears
// ScreenCaptureRectUsable and the 16 MP cap (kClipboardImageMaxPixels). On
// success writes the winning rect to *out and returns true. COM is
// initialized per call (ScopedCoUninit idiom: the explain worker thread has no
// apartment) - the caller needs no COM setup.
//
// 261230 review (security HIGH): ONLY a UIA Image control may win the walk.
// Every visited element must report CurrentControlType ==
// UIA_ImageControlTypeId; geometry alone is not enough (a text selection
// inside a paragraph would otherwise fall inside the 4x-400x area band and
// swallow the drag rect). The type gate also keeps our own popover / tooltip
// out: those windows are Panes, never Images. 261231 FIX 3 (real-world
// expansion gap): Chrome/Edge expose an <img> WITHOUT alt text as
// UIA_GroupControlTypeId, so a Group candidate is also accepted, but ONLY
// when a bounded subtree scan (kScreenCaptureElementTextScanMaxNodes) finds
// no text-bearing node: the candidate's own Name and every descendant Name
// must be empty and no descendant may be Text/Edit/Document (a paragraph
// always owns text runs; a bare <img> never does). Running out of the node
// budget rejects the Group (fail closed). Image candidates stay accepted
// unconditionally. The geometry classifier, the 16 MP cap, the ancestor
// depth, the budget and the cancel checks are unchanged.
//
// 261230 review (cancel/deadline): `cancel` (nullptr = no cancel) is polled
// between elements; a tripped flag aborts with false. The whole query runs
// under kScreenCaptureElementExpandBudgetMs (GetTickCount64); over budget
// aborts with false. Fail-soft: false on any error (null out, non-small
// drag, cancel, budget, COM/UIA failure, no qualifying Image ancestor) and
// *out is left untouched.
bool TryExpandDragRectToImageElement(const RECT& drag, RECT* out,
                                     const std::atomic_bool* cancel);

// ---- the consent-unit seam (261229_0003 B) ---------------------------------
// Pure verdict over a NORMALIZED candidate — the interception point the later
// consent unit gates BEFORE any egress. The staging fields main.cpp sets on
// kAttach (image_mime / image_base64 / mirror text) never egress on their
// own: the explain planner's consent gates still stop the run without
// consent, exactly as before this leg existed.
enum class ExplainImageCandidateVerdict : unsigned char {
    kNoCandidate, // no normalized image -> the text/file path runs byte-identical
    kAttach,      // within every cap -> stage on the attach channel (staging only)
    kRejectedCap, // over a hard cap -> keep the existing "nothing to explain" notice
};

// `present` = the normalizer produced bytes; png_bytes/width/height are the
// candidate's facts. Post-normalize contract: the WIC chain already
// downscaled to kClipboardImageMaxLongEdge, so a longer edge here means the
// normalizer was bypassed and the verdict fails CLOSED (kRejectedCap).
constexpr ExplainImageCandidateVerdict ClassifyExplainImageCandidate(
    bool present, std::size_t png_bytes, std::uint32_t width, std::uint32_t height) {
    if (!present || png_bytes == 0 || width == 0 || height == 0) {
        return ExplainImageCandidateVerdict::kNoCandidate;
    }
    if (ClassifyClipboardImageSourceCap(png_bytes, width, height) !=
        ClipboardImageSourceCap::kWithinCaps) {
        return ExplainImageCandidateVerdict::kRejectedCap;
    }
    if (width > kClipboardImageMaxLongEdge || height > kClipboardImageMaxLongEdge) {
        return ExplainImageCandidateVerdict::kRejectedCap;
    }
    return ExplainImageCandidateVerdict::kAttach;
}

// Places Unicode text onto Windows clipboard as CF_UNICODETEXT.
bool SetClipboardText(std::wstring_view text, DWORD timeout_ms = 100);

// FIX-B1 (R2-2): the USER-intent write. Identical write shape to
// SetClipboardText, but the result is attributed to the USER, not to whatever
// translate task happens to be in flight:
//   - the process-wide own-write slot is CLEARED (0), so a caller without a
//     scope (the drag path) refuses to replay its snapshot over this copy;
//   - no active ClipboardTaskScope is stamped, and a scope on the calling
//     thread is invalidated too: the clipboard now holds the user's content,
//     which is never "a task's own write".
// This is what TooltipWindow::CopyToClipboard (the card's copy button) calls -
// the user clicking "copy" must never look like the pipeline's own paste.
bool SetClipboardTextAsUserCopy(std::wstring_view text, DWORD timeout_ms = 100);

// FIX-B1: declares that the clipboard now holds a USER write. Clears the
// process-wide own-write slot and, on the calling thread only, the active task
// scope's stamp. Exported for the same reason NoteOwnClipboardWrite() is: a
// writer outside this module must be able to declare its intent, and a raw
// Win32 write that skips it makes the next restore REFUSE (fail-safe).
void NoteUserClipboardCopy();

// Phase 5 (REQ-011, amended by F4/A2 for session 260908_0002): keyboard-
// pipeline app category. CategoryA = chat/command apps where Enter means
// "send/execute" (KakaoTalk, Slack, Discord, WhatsApp, terminals-as-command-
// pipelines, etc.): the whole input is selected (Ctrl+A), replaced, and the
// synthetic Enter sends it. CategoryB = editor-type apps (Notepad, IDE text
// editors, browser text areas) where the caret-line/block context is replaced
// and a real newline is always injected afterwards (REQ-012/023).
// Classification is a pure static exe-name table lookup; anything not in the
// CategoryA table is CategoryB (fail-open to the editor path, which is the
// pre-Phase-5 default for all non-chat apps).
//
// F4/A2 (REQ-011 reversal): the VS Code family (Code.exe / Code - Insiders.exe
// / Cursor.exe / Windsurf.exe / VSCodium.exe) and the AI CLI editors
// (opencode.exe / claude.exe / codex.exe) are NO LONGER CategoryA. They are
// IDE/editor apps whose bare Enter must insert a native newline - never select
// and replace the whole source document (V3 verify: 2076-char overwrite).
// They are classified by IsEditorExeNameForEnterExclusion and excluded from
// the ENTER translate pipeline at the hook gate (pass-through) and inside
// CopySelectedText (empty capture), while drag-to-translate stays untouched.
// The capture-size guard (kMaxEnterTranslateChars / kMaxEnterTranslateNewlines)
// is the category-independent safety net for any residual misclassification.
enum class AppCategory : unsigned char { CategoryA, CategoryB };

// Phase 5 (REQ-011): classifies the process owning hwnd into the keyboard
// pipeline category. Same process-name resolution as the old
// IsChatApplicationWindow (QueryFullProcessImageNameW -> basename ->
// case-insensitive compare), but returns the category instead of a bool.
// Fails closed to CategoryB on any resolution failure (null hwnd, bad pid,
// OpenProcess/Query failure): the editor path is the safe default because it
// never sends the message on the user's behalf beyond a newline.
// F4/A2 diagnostics: every fail-open stage and the final table miss log an
// attributed reason (WIN32_INPUT/ClassifyAppWindow/001-005) so a runtime
// log can pinpoint where a window fell to CategoryB.
AppCategory ClassifyAppWindow(HWND hwnd);

// F4 (A2 W1 결정 2/3): true when the process owning hwnd is an editor/IDE
// excluded from the ENTER translate pipeline (kEditorApps: VS Code family +
// AI CLI editors). Same process-name resolution and case-insensitive compare
// as ClassifyAppWindow, but the FAIL-OPEN polarity is inverted: any
// resolution failure returns FALSE (not excluded), so the app flows through
// normal classification where the capture-size guard (EnterCaptureWithinGuard)
// remains the last line of defense. Never consulted by the drag path.
// V10F FUP-01: consoles/terminals are ALSO excluded (IsConsoleCaptureUnsafe:
// the conhost / Windows Terminal / pseudo-console window classes plus the
// mintty / PuTTY / Alacritty / WezTerm classes and the mintty.exe /
// alacritty.exe / wezterm-gui.exe / pwsh.exe exe-name fallback): a bare or
// IME-composing Enter passes through untouched and CopySelectedText aborts
// BEFORE any selection primitive / synthetic Ctrl+C (a console reads those
// chords as SIGINT).
// 261227 P1-05: every window owned by THIS process is excluded too (the
// translation editor, user-language dialogs, OpenAI/GGUF settings) - an Enter
// typed there must not be swallowed into the in-place pipeline.
// 261227 FR-1 (R1 P1): the ONE carve-out is the first-run "Try it here"
// sandbox card (class Emebalachat_TryItSandbox), whose only translation path
// IS this hook; it keeps flowing through normal classification.
bool IsEnterTranslateExcludedApp(HWND hwnd);

// Pure basename matchers over the classifier tables, exposed for the headless
// unit tests (same single-definition discipline as CopyChordRetryWarranted /
// EnterCaptureWithinGuard). Case-insensitive.
bool IsChatAppExeNameForEnterTranslation(std::wstring_view basename);
bool IsEditorExeNameForEnterExclusion(std::wstring_view basename);
// V10F FUP-01: terminal-emulator exe names matched by IsConsoleCaptureUnsafe's
// process-name fallback (kTerminalApps): mintty.exe / alacritty.exe /
// wezterm-gui.exe / pwsh.exe. The class-based consoles (conhost / Windows
// Terminal, incl. the cmd.exe / powershell.exe shells hosted inside them)
// are caught by IsKnownConsoleWindowClass instead.
bool IsTerminalExeNameForConsoleUnsafe(std::wstring_view basename);
// V10F D3: pure window-class matcher behind IsConsoleCaptureUnsafe
// (kConsoleWindowClasses): ConsoleWindowClass / CASCADIA_HOSTING_WINDOW_CLASS
// / PseudoConsoleWindow + mintty / PuTTY / Alacritty / org.wezfurlong.wezterm.
// Case-insensitive.
bool IsKnownConsoleWindowClass(std::wstring_view class_name);

// F4 (A2 W2 결정 4): Enter-pipeline capture-size guard. Language-neutral
// thresholds (UTF-16 char count + newline-char count - no script/language
// weighting). A whole-block capture above these is document-sized (V3:
// 2076-char overwrite), never a chat message: the Enter translate must abort
// to an empty capture. The EM tail path is exempt by construction (its
// geometry is bounded by the previous translation end, so it never trips the
// guard - see CopySelectedText).
// F3 RAISE (session 260908_0003, verify 220750 §5-2): the old 512/16 limits
// conflicted with the 예시1 contract - on the non-EM fallback the capture is
// the WHOLE [0..caret) accumulation, so 6+ translated sentences (each ~100
// chars + terminator) exceeded 512 and the guard aborted the translation of
// the CURRENT block together with it. 4096/64 covered a comfortably long
// accumulation (≈40 sentences of 100 chars) while still rejecting pasted
// documents; 64 newlines is the abuse ceiling aligned with the hook's
// Shift+Enter counter cap (ShiftEnterKNext clamps K to this constant, so the
// block slice can never ask for more than 65 lines). Whole-document captures
// above these limits are still rejected outright; captures UNDER these
// limits but spanning multiple blocks are now handled safely by the F3
// block-slice (worker.hpp FindCurrentBlockStart), which is what the raise
// makes reachable.
// E9 RAISE (v0.10.7, session 261111_0001): 4096/64 still aborted 1-2 pages
// of Shift+Enter text (a long chat message or a pasted-in code snippet never
// translated, with a misleading "no selection" notice). The ceilings moved
// to 16384 UTF-16 units / 256 newlines (≈160 sentences of 100 chars, 256
// logical lines).
// U-E RAISE (v0.10.9, session 261121_0001, report §3.2 Enter-guard row): the
// guard counts \r and \n SEPARATELY, so 256 newline chars aborted a CRLF
// text at just 128 logical lines - a long multi-line message was silently
// dropped and the app showed a false "no selection" tooltip. The ceilings
// move to 262144 UTF-16 units / 16384 newline chars (≈2600 sentences of 100
// chars, ≈8192 CRLF logical lines): an entire realistic multi-line paste
// passes, document-sized captures are still rejected. Multi-block safety is
// NOT weakened: the non-EM capture is the whole [0..caret) accumulation and
// the F3 block-slice (SliceWholeCaptureToBlock here, FindCurrentBlockStart
// in the worker) still re-bounds the guard to the CURRENT block (the last
// K+1 logical lines) - the raise only lets a legitimately long CURRENT block
// through, while a document-sized single block keeps the GuardAbort
// semantics. The hook's K cap follows automatically (ShiftEnterKNext /
// ShiftEnterKAdvance clamp to the same constant), and the BUG-003
// saturated-K invariant still holds: a guard-passing capture carries at most
// 16384 newline chars, so FindCurrentBlockStart can never cross a saturated
// K+1 = 16385 terminators.
inline constexpr size_t kMaxEnterTranslateChars = 262144;
inline constexpr size_t kMaxEnterTranslateNewlines = 16384;

// Pure guard predicate (single shared definition for CopySelectedText and the
// unit tests - same discipline as CopyChordRetryWarranted). True when the
// capture shape is inside the Enter-translate limits.
constexpr bool EnterCaptureWithinGuard(size_t chars, size_t newlines) {
    return chars <= kMaxEnterTranslateChars &&
           newlines <= kMaxEnterTranslateNewlines;
}

// ---------------------------------------------------------------------------
// Session 260913_0001 (Reddit long-post capture fix, debug report 022121 §7
// Step 2): FindCurrentBlockStart was RELOCATED here from worker.hpp so the
// capture seam (CopySelectedText slice-before-guard below) and the worker's
// F3 block slice share the ONE definition (pure-predicate discipline).
// worker.hpp includes this header, so worker.cpp and run_tests.cpp keep the
// name visible and compile unchanged - this was a pure move, no semantics.
// ---------------------------------------------------------------------------
// F3 (session 260908_0003, verify 220750 §6 "수정-Ananke" adopted design):
// block-slice-from-whole-capture. The non-EM CategoryB fallback selection is
// the WHOLE [0..caret) accumulation; the CURRENT block is the last K+1
// logical lines, K = the Shift+Enter passthroughs the hook counted since the
// last bare-Enter capture. Everything before the slice point is earlier
// (already-translated) content and MUST be preserved verbatim - the worker
// recomposes [prefix][translation of block] with the SAME machinery as the
// REQ-F2 PrefixWithTail branch, so 예시1/2/3 hold even when the ledger chain
// broke (the R2/R4 whole-document destruction path of verify 220750 §2).
//
// Pure helper (no Win32 calls, unit-testable headlessly). Input should be
// CRLF-normalized (ExecuteTask normalizes at the capture seam) but lone-LF /
// lone-CR separators are tolerated: a \r\n PAIR is one logical newline, and
// a lone \r or \n is one too. Two ADJACENT terminators ("AAA\r\n\r\nBBB")
// are TWO boundaries with an empty logical line between them - exactly the
// split() semantics the "last K+1 LOGICAL lines" contract needs (merging
// them would under-count Shift+Enters and reach back into translated
// content). Returns the START INDEX of the current block within `capture`:
//   - empty capture, negative K, or fewer than K+1 terminators in the text
//     -> 0 (whole capture is the block: first-block geometry, legacy safe);
//   - otherwise: the index immediately after the (K+1)-th terminator
//     counted from the END. A capture ending in a terminator (caret on a
//     fresh empty line) with K=0 therefore yields index == capture.size() -
//     the "empty tail" the worker turns into a plain send-through (041)
//     instead of re-translating the prefix;
//   - K over-count (fewer terminators than K+1) clamps to 0, never out of
//     bounds. Word-wrap is irrelevant BY DESIGN: the clipboard capture only
//     ever contains LOGICAL newlines (the app's own line breaks), never the
//     display-line folds - exactly why the rejected Shift+Up x K geometry
//     (verify 220750 §6-(i)) is not needed here.
// Surrogate safety: 0x0D/0x0A never participate in UTF-16 surrogate pairs,
// and the returned index always sits immediately after a terminator.
constexpr size_t FindCurrentBlockStart(std::wstring_view capture, int shift_enter_count) {
    if (capture.empty() || shift_enter_count < 0) {
        return 0;
    }
    const int want = shift_enter_count + 1; // terminators to cross from the end
    int crossed = 0;
    size_t i = capture.size();
    while (i > 0) {
        const wchar_t c = capture[i - 1];
        if (c != L'\r' && c != L'\n') {
            --i;
            continue;
        }
        // One logical terminator ends at `i`: a \r\n pair (two units) or a
        // lone \r / \n (one unit). A lone \r BEFORE another \r (or end-of-
        // scan) is its own line break; the \n of a pair swallows its \r.
        size_t term_start = i - 1;
        if (c == L'\n' && term_start > 0 && capture[term_start - 1] == L'\r') {
            --term_start;
        }
        ++crossed;
        if (crossed == want) {
            // The block starts right after this terminator (`i` is the index
            // one past its end). When the capture ENDS in a terminator,
            // i == capture.size(): the empty-tail shape the worker trims to
            // a send-through.
            return i;
        }
        i = term_start;
    }
    return 0; // fewer than K+1 terminators: the whole capture is the block
}

// Session 260913_0001 (Phase B diagnostics, debug report §8-1): the shape-only
// verdict of the Enter capture seam. CopySelectedText reports it through the
// optional out-param so the worker's capture log can distinguish WHY a
// capture came back empty (guard_abort vs copy_chord_failed vs
// empty_selection vs empty_tail) or why it differs from the raw selection
// (block_sliced). The old logs collapsed all of these into one
// `capture len=0` line, which made the Reddit long-post incident (debug
// report §3, H-A vs H-B indistinguishable) undiagnosable from the user's
// description alone. ENUMS AND LENGTHS ONLY - never user content, so every
// consumer stays compatible with the diag_log_content=false default.
enum class EnterCaptureResult {
    Ok,              // non-empty capture returned unchanged (within guard)
    BlockSliced,     // whole capture over guard; guard re-vetted against the current
                     // block and the WHOLE capture returned (worker F3 owns the split)
    GuardAbort,      // single block itself over guard; empty returned (V3 abuse defense)
    EmptyTail,       // current block empty (capture ends at a separator); empty returned
    CopyChordFailed, // Ctrl+C not confirmed within the retry budget; empty returned
    EmptySelection,  // copy confirmed but the clipboard text was empty; empty returned
    EditorExcluded,  // F4 editor/IDE exclusion backstop (/005); no selection attempted
    // REQ-051 (session 260921, symptom A-2): the chord attempts were exhausted
    // WITHOUT the provably-empty exemption on a capture geometry that can hold
    // a real selection (the BUG-002 class: structured contenteditable /
    // Electron editor targets where the user TYPED text and the synthetic
    // Ctrl+C never committed). Distinct from CopyChordFailed (the benign
    // REQ-034 F3-B paste-window geometry, where Ctrl+C over an empty EM
    // selection legitimately changes nothing): the worker surfaces this
    // verdict through the dropped-chord streak policy (hold + the existing
    // TooltipCopyFailed notice once per streak), while CopyChordFailed keeps
    // its established behavior (paste-window suppress / no-selection notice).
    CopyChordDropped,
};

constexpr const char* EnterCaptureResultName(EnterCaptureResult result) {
    switch (result) {
        case EnterCaptureResult::Ok:              return "ok";
        case EnterCaptureResult::BlockSliced:     return "block_sliced";
        case EnterCaptureResult::GuardAbort:      return "guard_abort";
        case EnterCaptureResult::EmptyTail:       return "empty_tail";
        case EnterCaptureResult::CopyChordFailed: return "copy_chord_failed";
        case EnterCaptureResult::EmptySelection:  return "empty_selection";
        case EnterCaptureResult::EditorExcluded:  return "editor_excluded";
        case EnterCaptureResult::CopyChordDropped: return "copy_chord_dropped";
    }
    return "unknown"; // unreachable; keeps the function total for constexpr use
}

// Session 260913_0001 root fix (debug report §7 Step 3): slice-before-guard for
// the NON-EM whole-capture geometry. SelectMessageBlock() selects [0..caret)
// - the whole accumulation of an editing session - because keyboard geometry
// cannot address a mid-document block on surfaces without EM_ support
// (Chrome contenteditable, e.g. the Reddit composer). The capture-size guard
// was written to vet a BLOCK, not an accumulation, so a long post crossed
// 4096 chars at roughly the 5th-6th Enter and the guard aborted the CURRENT
// block's translation together with the accumulation (symptom 2). This pure
// function re-bounds what the guard measures: under the guard the capture
// passes through byte-identical (result Ok - the slice NEVER engages, so every
// currently-working flow is untouched); over it, the current block (last K+1
// logical lines, leading separator run stripped by the same rule as the
// worker's F3 slice) is re-vetted instead. A single block that is itself
// over-guard is still a document-sized abuse shape and keeps the abort
// semantics (result GuardAbort). NOTE (P5 review 260913_0001, corrected):
// the slice NEVER changes the live selection in the target app - it stays
// [0..caret), the whole accumulation - so the seam MUST return the WHOLE
// capture (block-scoped re-vetting only); returning the block alone would
// make the worker paste a block-only replacement over the whole live
// selection and DESTROY the already-translated prefix (the worker can only
// recompose a prefix it actually received). The worker's F3 slice
// (FindCurrentBlockStart on the whole capture, its native input shape) then
// owns the prefix/block split, the engine sees only the block, and the paste
// recomposes [verbatim prefix][translated block] over the whole selection -
// byte-identical to the established sub-guard whole-capture flow.
struct WholeCaptureSlice {
    EnterCaptureResult result; // Ok | BlockSliced | EmptyTail | GuardAbort
    std::wstring_view block;   // meaningful when result is Ok or BlockSliced
};

constexpr WholeCaptureSlice SliceWholeCaptureToBlock(std::wstring_view capture,
                                                     int shift_enter_count) {
    size_t nl = 0;
    for (wchar_t c : capture) { if (c == L'\n' || c == L'\r') ++nl; }
    if (EnterCaptureWithinGuard(capture.size(), nl)) {
        return {EnterCaptureResult::Ok, capture}; // sub-limit: byte-identical passthrough
    }
    size_t block_start = FindCurrentBlockStart(capture, shift_enter_count);
    // Move a leading separator run into the verbatim prefix (same rule as the
    // worker's F3 slice, worker.cpp ExecuteTask: the engine must never see a
    // leading bare newline, and an all-separator tail is the empty block).
    while (block_start < capture.size() &&
           (capture[block_start] == L'\r' || capture[block_start] == L'\n')) {
        ++block_start;
    }
    if (block_start >= capture.size()) {
        return {EnterCaptureResult::EmptyTail, {}};
    }
    const std::wstring_view block = capture.substr(block_start);
    size_t block_nl = 0;
    for (wchar_t c : block) { if (c == L'\n' || c == L'\r') ++block_nl; }
    if (EnterCaptureWithinGuard(block.size(), block_nl)) {
        return {EnterCaptureResult::BlockSliced, block};
    }
    return {EnterCaptureResult::GuardAbort, {}};
}

// ---------------------------------------------------------------------------
// S2 F1 (session 260914_0001, adversarial review 080100 Q4b): the F3
// block-slice REFINE stage as ONE definition shared by worker.cpp
// ExecuteTask and the unit tests (same pure-helper discipline as
// FindCurrentBlockStart above - the tests must exercise the real production
// composition, not a re-derived simulation).
//
// Inputs are the ExecuteTask F3 state exactly as the worker holds it:
//   line              the CRLF-normalized whole capture (worker.cpp capture seam)
//   k_block           hook-counted Shift+Enters of the current composition
//   line_canonical    CanonicalFormForLedger(line) when the S2 ledger verdict
//                     ran (non-empty then), empty otherwise (fast-path: the
//                     verdict guard never pays NFC without a live ledger)
//   pasted_prefix_text / untranslated_tail
//                     the (prefix, tail) pair - filled by the S2 reader for
//                     the ledger-protected PrefixWithTail arm, both empty
//                     otherwise
//
// Semantics (worker.cpp F3 block contract, transplanted verbatim):
//   1. block_start = FindCurrentBlockStart(line, k_block) - the raw-space
//      whole-capture geometry;
//   2. ledger floor: a non-empty untranslated_tail proves the ledger
//      byte-matched as a prefix, so the split can only move LATER (never
//      shrink the verbatim prefix below what the ledger proved);
//   3. separator sweep: a run of line breaks at the block start joins the
//      verbatim prefix (the engine never sees a leading bare newline);
//   4. empty block (capture ends at a separator with nothing typed after):
//      empty_block=true, the worker hands the Enter to the app (041 arm);
//   5. otherwise the (prefix, tail) pair is (re)assigned from the capture
//      (sliced=true) and recomposed downstream as
//      [verbatim prefix][translated block].
//
// Representation note (Q4b): steps 2+5 must agree on WHICH representation
// they measure. The ledger floor below is stated in canonical units (the
// reader split is canonical, spec v2 222500 §2.3), while the sweep and the
// re-slice run on the RAW line. See the F1 fix: the refine case is moved to
// canonical space so floor and slice share one representation.
// ---------------------------------------------------------------------------
struct F3BlockSliceSplit {
    bool empty_block;     // capture ends at a separator run -> worker /041 arm
    bool sliced;          // the (prefix, tail) pair was (re)assigned
    bool refines_ledger;  // the ledger-protected PrefixWithTail split refined
};

inline F3BlockSliceSplit F3BlockSliceRefine(const std::wstring& line,
                                            int k_block,
                                            const std::wstring& line_canonical,
                                            std::wstring& pasted_prefix_text,
                                            std::wstring& untranslated_tail) {
    F3BlockSliceSplit r{false, false, false};
    const bool ledger_refine = !untranslated_tail.empty() && !line_canonical.empty();
    // ---- Ledger-protected PrefixWithTail refine: CANONICAL space (S2 F1
    // fix, adversarial review 080100 Q4b / spec v2 222500 §2.3) ----
    // The reader proved the capture == canonical(ledger) + canonical tail,
    // so the only representation in which the prefix boundary is well-defined
    // is canonical (CRLF -k / NFC -4 destroy the raw byte-prefix invariant).
    // The refine therefore floors the block start at the canonical ledger
    // end and re-slices the CANONICAL capture - floor and slice source share
    // one representation, so no unit of the user's newly typed tail can be
    // absorbed into the verbatim prefix (the mixed-space amputation this
    // fix removes). This is exactly the §2.5 adopted option (i): the
    // raw-space alternative needs the canonical->raw index mapping the spec
    // rejected.
    if (ledger_refine) {
        size_t block_start = FindCurrentBlockStart(line_canonical, k_block);
        if (block_start < pasted_prefix_text.size()) {
            block_start = pasted_prefix_text.size(); // ledger is a proven prefix
        }
        // Separator sweep + re-slice in the SAME canonical representation.
        while (block_start < line_canonical.size() &&
               (line_canonical[block_start] == L'\r' ||
                line_canonical[block_start] == L'\n')) {
            ++block_start;
        }
        if (block_start >= line_canonical.size()) {
            r.empty_block = true;
            return r;
        }
        if (block_start > 0) {
            r.refines_ledger = true;
            pasted_prefix_text.assign(line_canonical, 0, block_start);
            untranslated_tail.assign(line_canonical, block_start,
                                     line_canonical.size() - block_start);
            r.sliced = true;
        }
        return r;
    }
    // ---- No-ledger-proved path (NoMatch / foreign / no ledger):
    // byte-identical to the pre-S2 F3 block slice - raw space IS the only
    // representation here (no canonical verdict exists to trust).
    size_t block_start = FindCurrentBlockStart(line, k_block);
    // Move a separator run at the block start into the verbatim prefix
    // (block starts at real content, or is empty).
    while (block_start < line.size() &&
           (line[block_start] == L'\r' || line[block_start] == L'\n')) {
        ++block_start;
    }
    if (block_start >= line.size()) {
        r.empty_block = true;
        return r;
    }
    if (block_start > 0) {
        pasted_prefix_text.assign(line, 0, block_start);
        untranslated_tail.assign(line, block_start, line.size() - block_start);
        r.sliced = true;
    }
    return r;
}

// ---------------------------------------------------------------------------
// 261108_0002 (WS2) - v0.10.6 "appended sentences stay untranslated" bundle.
//
// Pure, headless-testable helpers for the three ExecuteTask seams this
// workstream owns (tests/ws2_capture_tests.inc drives them directly):
//   item 1  TrimLeadingHorizontalSpace   - the separator space the ledger/
//                                          block split leaves at the front of
//                                          untranslated_tail must not reach
//                                          the engine;
//   item 4  SplitSameLineTargetPrefix    - a single-line capture whose leading
//                                          run is already in the TARGET
//                                          language and whose suffix carries
//                                          SOURCE-script characters splits at
//                                          that boundary (prefix verbatim,
//                                          suffix translated);
//   both    ScriptMaskOfText /
//           ScriptMaskForLanguageCode    - the script masks those two need.
//
// Script-mask boundary note (verified against CMakeLists.txt, session
// 261108_0002): worker.cpp is compiled into Emebalachat_core, and
// Emebalachat_core links NO engine_core (the T1 boundary "no core->
// engine_core reverse link" keeps the Chat exe llama-free). The masks
// therefore CANNOT come from engine_core's TargetScriptClasses /
// TextScriptClasses here - doing so would leave the Chat exe with unresolved
// externals. These two helpers are built from the SAME smart_bypass
// predicates engine_core's TextScriptClasses calls (ContainsLatin /
// ContainsKorean / ...), and the bit values below mirror engine_core's
// ScriptClass ordinals one for one. tests/ws2_capture_tests.inc pins BOTH
// equalities against the engine_core definitions for the whole language
// registry, so the two tables cannot drift silently.
// ---------------------------------------------------------------------------

// Bit values MUST equal emebalachat::ScriptClass's ordinals in
// src/engine_core/translation_common.hpp (pinned by tests/ws2_capture_tests.inc).
inline constexpr std::uint32_t kScriptMaskLatin = 1u << 0;
inline constexpr std::uint32_t kScriptMaskHangul = 1u << 1;
inline constexpr std::uint32_t kScriptMaskHan = 1u << 2;
inline constexpr std::uint32_t kScriptMaskKana = 1u << 3;
inline constexpr std::uint32_t kScriptMaskCyrillic = 1u << 4;
inline constexpr std::uint32_t kScriptMaskThai = 1u << 5;
inline constexpr std::uint32_t kScriptMaskArabic = 1u << 6;
inline constexpr std::uint32_t kScriptMaskDevanagari = 1u << 7;
inline constexpr std::uint32_t kScriptMaskBengali = 1u << 8;
inline constexpr std::uint32_t kScriptMaskKhmer = 1u << 9;
inline constexpr std::uint32_t kScriptMaskLao = 1u << 10;
inline constexpr std::uint32_t kScriptMaskHebrew = 1u << 11;
inline constexpr std::uint32_t kScriptMaskGreek = 1u << 12;
inline constexpr std::uint32_t kScriptMaskMyanmar = 1u << 13;
// 261116_0003 P1: the 4 new classes for the 9 Hy-MT2 official targets. Bit
// numbers continue after kScriptMaskMyanmar (13) and MUST equal engine_core's
// ScriptClass ordinals (translation_common.hpp); tests/ws2_capture_tests.inc
// pins the equality.
inline constexpr std::uint32_t kScriptMaskTamil = 1u << 14;
inline constexpr std::uint32_t kScriptMaskTelugu = 1u << 15;
inline constexpr std::uint32_t kScriptMaskGujarati = 1u << 16;
inline constexpr std::uint32_t kScriptMaskTibetan = 1u << 17;
// 261116_0003 P3: the 8 new classes for the tranche-B cloud languages. Bit
// numbers continue after kScriptMaskTibetan (17) and MUST equal engine_core's
// ScriptClass ordinals (translation_common.hpp); tests/ws2_capture_tests.inc
// pins the equality.
inline constexpr std::uint32_t kScriptMaskArmenian = 1u << 18;
inline constexpr std::uint32_t kScriptMaskGeorgian = 1u << 19;
inline constexpr std::uint32_t kScriptMaskSinhala = 1u << 20;
inline constexpr std::uint32_t kScriptMaskMalayalam = 1u << 21;
inline constexpr std::uint32_t kScriptMaskKannada = 1u << 22;
inline constexpr std::uint32_t kScriptMaskGurmukhi = 1u << 23;
inline constexpr std::uint32_t kScriptMaskOdia = 1u << 24;
inline constexpr std::uint32_t kScriptMaskEthiopic = 1u << 25;
// 261203_0001 U2b (MT3 phase B): the 1 new class for the U2a-appended MN-MONG
// row. The bit number continues after kScriptMaskEthiopic (25) and MUST equal
// engine_core's ScriptClass ordinal (translation_common.hpp);
// tests/ws2_capture_tests.inc pins the equality AND the literal value.
inline constexpr std::uint32_t kScriptMaskMongolian = 1u << 26;

// Script mask of every class present in `text` (bitwise OR). Same predicates
// and same OR order as engine_core's TextScriptClasses, so the two agree by
// construction (pinned by the test inc).
inline std::uint32_t ScriptMaskOfText(std::wstring_view text) {
    std::uint32_t mask = 0;
    if (ContainsLatin(text)) mask |= kScriptMaskLatin;
    if (ContainsKorean(text)) mask |= kScriptMaskHangul;
    if (ContainsHanzi(text)) mask |= kScriptMaskHan;
    if (ContainsKana(text)) mask |= kScriptMaskKana;
    if (ContainsCyrillic(text)) mask |= kScriptMaskCyrillic;
    if (ContainsThai(text)) mask |= kScriptMaskThai;
    if (ContainsArabic(text)) mask |= kScriptMaskArabic;
    if (ContainsDevanagari(text)) mask |= kScriptMaskDevanagari;
    if (ContainsBengali(text)) mask |= kScriptMaskBengali;
    if (ContainsKhmer(text)) mask |= kScriptMaskKhmer;
    if (ContainsLao(text)) mask |= kScriptMaskLao;
    if (ContainsHebrew(text)) mask |= kScriptMaskHebrew;
    if (ContainsGreek(text)) mask |= kScriptMaskGreek;
    if (ContainsMyanmar(text)) mask |= kScriptMaskMyanmar;
    // 261116_0003 P1: same predicate order as engine_core's TextScriptClasses.
    if (ContainsTamil(text)) mask |= kScriptMaskTamil;
    if (ContainsTelugu(text)) mask |= kScriptMaskTelugu;
    if (ContainsGujarati(text)) mask |= kScriptMaskGujarati;
    if (ContainsTibetan(text)) mask |= kScriptMaskTibetan;
    // 261116_0003 P3: the 8 tranche-B predicates, same order as engine_core.
    if (ContainsArmenian(text)) mask |= kScriptMaskArmenian;
    if (ContainsGeorgian(text)) mask |= kScriptMaskGeorgian;
    if (ContainsSinhala(text)) mask |= kScriptMaskSinhala;
    if (ContainsMalayalam(text)) mask |= kScriptMaskMalayalam;
    if (ContainsKannada(text)) mask |= kScriptMaskKannada;
    if (ContainsGurmukhi(text)) mask |= kScriptMaskGurmukhi;
    if (ContainsOdia(text)) mask |= kScriptMaskOdia;
    if (ContainsEthiopic(text)) mask |= kScriptMaskEthiopic;
    // 261203_0001 U2e: the MN-MONG class (the U2d handoff's proven two-line
    // wiring, chat half). Same predicate, same OR position as engine_core's
    // TextScriptClasses so the parity chain above stays exact.
    if (ContainsMongolian(text)) mask |= kScriptMaskMongolian;
    return mask;
}

// Script mask for a NORMALIZED language code (config NormalizeLanguageCode
// output: "KO", "ZH-CN", "JA", "EN", ...). ASCII case-insensitive. Returns 0
// for AUTO / empty / unknown - and 0 is the splitter's "never split" signal,
// i.e. an unknown target fails OPEN (the pre-WS2 whole-line behavior), never
// into a guess. The Latin family is enumerated explicitly because those codes
// share one script; a language added to the registry without a row here fails
// the ws2 test pin (it compares against engine_core for every registry code).
inline std::uint32_t ScriptMaskForLanguageCode(std::string_view code) {
    auto eq = [&code](std::string_view candidate) {
        return EqualsIgnoreCaseAscii(code, candidate);
    };
    if (eq("KO")) return kScriptMaskHangul;
    if (eq("ZH-CN") || eq("ZH-TW")) return kScriptMaskHan;
    if (eq("JA")) return kScriptMaskHan | kScriptMaskKana;
    if (eq("RU") || eq("UK")) return kScriptMaskCyrillic;
    if (eq("TH")) return kScriptMaskThai;
    if (eq("AR") || eq("FA") || eq("UR")) return kScriptMaskArabic;
    if (eq("HI")) return kScriptMaskDevanagari;
    if (eq("BN")) return kScriptMaskBengali;
    if (eq("KM")) return kScriptMaskKhmer;
    if (eq("LO")) return kScriptMaskLao;
    if (eq("HE")) return kScriptMaskHebrew;
    if (eq("EL")) return kScriptMaskGreek;
    if (eq("MY")) return kScriptMaskMyanmar;
    // 261116_0003 P1: the 9 Hy-MT2 official targets (mirrors engine_core's
    // kLanguageScriptTable one for one; the ws2 parity pin compares both for
    // every registry code, so a row missing on EITHER side fails the suite).
    if (eq("GU")) return kScriptMaskGujarati;
    if (eq("TE")) return kScriptMaskTelugu;
    if (eq("MR")) return kScriptMaskDevanagari;
    if (eq("TA")) return kScriptMaskTamil;
    if (eq("BO")) return kScriptMaskTibetan;
    if (eq("KK")) return kScriptMaskCyrillic;
    if (eq("MN")) return kScriptMaskCyrillic;
    if (eq("UG")) return kScriptMaskArabic;
    if (eq("YUE")) return kScriptMaskHan;
    // 261116_0003 P3: the 43 tranche A+B cloud rows (mirrors engine_core's
    // kLanguageScriptTable one for one; the ws2 parity pin compares both for
    // every registry code, so a row missing on EITHER side fails the suite).
    // SR and UZ are dual-script rows (Cyrillic|Latin, the JA Han|Kana
    // precedent); AM and TI share the Ethiopic bit; PS/SD ride Arabic;
    // NE/SA/MAI/GOM ride Devanagari; AS rides Bengali; DZ rides Tibetan.
    if (eq("HY")) return kScriptMaskArmenian;
    if (eq("KA")) return kScriptMaskGeorgian;
    if (eq("SI")) return kScriptMaskSinhala;
    if (eq("ML")) return kScriptMaskMalayalam;
    if (eq("KN")) return kScriptMaskKannada;
    if (eq("PA")) return kScriptMaskGurmukhi;
    if (eq("OR")) return kScriptMaskOdia;
    if (eq("AM") || eq("TI")) return kScriptMaskEthiopic;
    if (eq("PS") || eq("SD")) return kScriptMaskArabic;
    if (eq("NE") || eq("SA") || eq("MAI") || eq("GOM")) return kScriptMaskDevanagari;
    if (eq("AS")) return kScriptMaskBengali;
    if (eq("DZ")) return kScriptMaskTibetan;
    if (eq("BG") || eq("MK") || eq("BE") || eq("KY") || eq("TG")) return kScriptMaskCyrillic;
    if (eq("SR") || eq("UZ")) return kScriptMaskCyrillic | kScriptMaskLatin;
    // 261203_0001 U2b (MT3 phase B): the 18 rows the U2a registry appended
    // after GOM, in REGISTRY order (mirrors engine_core's kLanguageScriptTable
    // one for one; the ws2 parity pin compares both for every registry code,
    // so a row missing on EITHER side fails the suite). Latin: NN/GD/LB/MT/TK/
    // JV/SU/CEB/WAR/SO/MG/KU. Cyrillic: TT/BA (KK/MN above stay Cyrillic).
    // Hebrew: YI. Arabic: CKB/KK-ARAB. Mongolian: MN-MONG (the U2b class).
    if (eq("NN")) return kScriptMaskLatin;
    if (eq("GD")) return kScriptMaskLatin;
    if (eq("LB")) return kScriptMaskLatin;
    if (eq("MT")) return kScriptMaskLatin;
    if (eq("YI")) return kScriptMaskHebrew;
    if (eq("TK")) return kScriptMaskLatin;
    if (eq("TT")) return kScriptMaskCyrillic;
    if (eq("BA")) return kScriptMaskCyrillic;
    if (eq("JV")) return kScriptMaskLatin;
    if (eq("SU")) return kScriptMaskLatin;
    if (eq("CEB")) return kScriptMaskLatin;
    if (eq("WAR")) return kScriptMaskLatin;
    if (eq("SO")) return kScriptMaskLatin;
    if (eq("MG")) return kScriptMaskLatin;
    if (eq("KU")) return kScriptMaskLatin;
    if (eq("CKB")) return kScriptMaskArabic;
    if (eq("KK-ARAB")) return kScriptMaskArabic;
    if (eq("MN-MONG")) return kScriptMaskMongolian;
    if (eq("EN") || eq("VI") || eq("ES") || eq("FR") || eq("DE") || eq("PT") ||
        eq("IT") || eq("ID") || eq("MS") || eq("FIL") || eq("TR") || eq("PL") ||
        eq("NL") || eq("CS") || eq("HU") || eq("SV") || eq("RO") || eq("DA") ||
        eq("FI") || eq("NO") || eq("BS") || eq("HR") || eq("SL") || eq("SK") ||
        eq("LT") || eq("LV") || eq("ET") || eq("AF") || eq("CA") || eq("IS") ||
        eq("SQ") || eq("CY") || eq("GA") || eq("EU") || eq("GL") || eq("SW") ||
        eq("HT") || eq("AZ") || eq("EO")) {
        return kScriptMaskLatin;
    }
    return 0; // AUTO / unknown: the splitter refuses (fail-open to legacy)
}

// 261108_0002 (WS2) item 1: strip the leading horizontal-whitespace run. The
// ledger/block split leaves the separator space at the FRONT of the tail
// (CanonicalFormForLedger trims per-line TRAILING whitespace only, so
// "<ledger> :laughing: ..." splits into tail " :laughing: ..."), and that
// space has no business in the engine prompt. NBSP joins the run for the same
// reason CanonicalFormForLedger treats it as whitespace. The caller keeps the
// ORIGINAL tail for the recomposition boundary-space decision.
inline std::wstring TrimLeadingHorizontalSpace(std::wstring_view text) {
    std::size_t start = 0;
    while (start < text.size() && (text[start] == L' ' || text[start] == L'\t' ||
                                   text[start] == L'\u00A0')) {
        ++start;
    }
    return std::wstring(text.substr(start));
}

// A character the splitter may absorb into the prefix after a boundary marker
// (horizontal whitespace only: a newline would mean a multi-line capture,
// which the splitter refuses outright).
inline bool IsSameLineBoundarySpace(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\u00A0';
}

// Emoji / pictographic boundary code points. Deliberately a fixed range list
// (no Unicode table, no category lookup): the splitter must be deterministic
// and unit-testable without locale or ICU. Ranges cover arrows, the misc-
// symbols/dingbats blocks, the supplemental symbol-arrow block and the whole
// 1F000-1FAFF emoji area (emoticons, transport, supplemental, extended-A,
// regional-indicator flags), plus VS16 and ZWJ which only ever appear inside
// emoji sequences.
inline bool IsEmojiBoundaryCodePoint(std::uint32_t cp) {
    return (cp >= 0x2190u && cp <= 0x21FFu) ||
           (cp >= 0x2600u && cp <= 0x27BFu) ||
           (cp >= 0x2B00u && cp <= 0x2BFFu) ||
           (cp >= 0x1F000u && cp <= 0x1FAFFu) ||
           cp == 0xFE0Fu || cp == 0x200Du;
}

// ":shortcode:" ending at `colon_pos` (which MUST index a ':'). Returns the
// index one past the closing ':' or npos. The body is [A-Za-z0-9_+-]{1,32};
// it must carry at least one ASCII letter or start with a sign, which rejects
// clock/ratio shapes ("12:30:45" -> body "30" carries neither) while keeping
// Discord/GitHub forms (":laughing:", ":+1:", ":-1:") valid.
inline std::size_t SameLineShortcodeEnd(std::wstring_view line, std::size_t colon_pos) {
    std::size_t p = colon_pos + 1;
    const std::size_t body_start = p;
    bool has_letter = false;
    while (p < line.size() && (p - body_start) < 32) {
        const wchar_t c = line[p];
        const bool letter = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
        const bool digit = (c >= L'0' && c <= L'9');
        if (!letter && !digit && c != L'_' && c != L'+' && c != L'-') break;
        if (letter) has_letter = true;
        ++p;
    }
    if (p == body_start || p >= line.size() || line[p] != L':') {
        return std::wstring_view::npos;
    }
    const bool signed_body = (line[body_start] == L'+' || line[body_start] == L'-');
    if (!has_letter && !signed_body) {
        return std::wstring_view::npos;
    }
    return p + 1;
}

struct SameLinePrefixSplit {
    bool split = false;         // the split fired
    std::size_t prefix_len = 0; // line[0, prefix_len) is the verbatim prefix
};

// Script mask of `text` with every ":shortcode:" span removed. The shortcode
// BODY is ASCII letters ("tada"), so a plain ScriptMaskOfText would report
// Latin for a Korean prefix that merely ends with ":tada:" and the splitter
// would refuse its own boundary. Removing the spans first keeps the mask test
// about the languages the text is actually written in. Emoji, ZWSP and the
// ellipsis are already non-linguistic and need no filtering.
inline std::uint32_t SameLineLinguisticMask(std::wstring_view text) {
    std::wstring filtered;
    filtered.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] == L':') {
            const std::size_t end = SameLineShortcodeEnd(text, i);
            if (end != std::wstring_view::npos) {
                i = end; // drop the whole ":body:" span
                continue;
            }
        }
        filtered.push_back(text[i]);
        ++i;
    }
    return ScriptMaskOfText(filtered);
}

// 261108_0002 (WS2) item 4: same-line target-language prefix splitter.
//
// WHY: after a first translation, a user who keeps typing in the SAME input
// box produces ONE logical line = [already-translated text][newly typed
// source text]. FindCurrentBlockStart can only split on '\r'/'\n', so on a
// single-line capture the whole mixed line reaches the engine (or, when the
// new text does not shift the script detection, the whole line is
// smart-bypassed and NOTHING is translated - the reported symptom).
//
// CONTRACT (deterministic, ADR-001-safe: no fuzzy matching, no similarity,
// no edit distance - a strict positional scan over a fixed boundary set):
//   * single-line captures only (any '\r'/'\n' -> refuse);
//   * boundary markers:
//       - '.' / '!' / '?' immediately followed by horizontal whitespace;
//       - ":shortcode:" (SameLineShortcodeEnd);
//       - an emoji / pictographic code point (IsEmojiBoundaryCodePoint);
//       - ZWSP U+200B, BOM/ZWNBSP U+FEFF, HORIZONTAL ELLIPSIS U+2026;
//     the horizontal-whitespace run AFTER the marker is absorbed into the
//     prefix (so the prefix keeps the user's own separator space and the
//     recomposition adds none);
//   * the prefix must carry at least one TARGET-script character and NO
//     non-target script character (shortcode spans excluded from the mask);
//   * the suffix must be non-empty and carry at least one non-target
//     ("source") script character;
//   * target_script_mask == 0 (AUTO / unknown target) -> never split.
// Emoji, shortcodes and zero-width characters therefore always land on the
// PREFIX side (they are non-linguistic, so they cannot satisfy either mask
// test on their own).
//
// LAST qualifying boundary wins, not the first: the prefix is the text the
// user has ALREADY translated, so the split must keep as much of it verbatim
// as the contract allows. "Ah... I fell asleep yesterday. :laughing: 사실..."
// must split after ":laughing: ", not after "Ah... " (the first boundary),
// otherwise the already-translated English would be re-translated.
//
// The caller owns the remaining guards: it must only call this when the F3
// slice left untranslated_tail EMPTY (a real ledger/block tail always wins),
// and it must not call it on an ExactMatch ledger verdict (that capture is
// our own output; re-splitting it would re-translate our own translation).
inline SameLinePrefixSplit SplitSameLineTargetPrefix(std::wstring_view line,
                                                     std::uint32_t target_script_mask) {
    SameLinePrefixSplit result{};
    if (line.empty() || target_script_mask == 0) {
        return result;
    }
    for (const wchar_t c : line) {
        if (c == L'\r' || c == L'\n') {
            return result; // multi-line capture: FindCurrentBlockStart owns it
        }
    }
    std::size_t idx = 0;
    // 261108_0002 (FIX-R1, v0.10.6): incremental decision input.
    //
    // The three mask tests below used to rebuild SameLineLinguisticMask over a
    // growing prefix (and, worse, over the suffix) at EVERY candidate boundary:
    // each call allocates a filtered copy and runs 26 full Contains* scans
    // (261116_0003 P3: 18 -> 26 after the 8 tranche-B predicates landed), so a
    // 100 KB single-line capture with ~2000 boundaries cost seconds on the
    // pipeline worker thread.
    //
    // SameLineLinguisticMask(text) is ScriptMaskOfText(text with shortcode spans
    // removed), and ScriptMaskOfText is a bitwise OR of the per-code-point class
    // sets (each Contains* predicate is a pure "some cp matches" scan). Therefore,
    // for ANY boundary b, with the shortcode spans excluded exactly as the filter
    // does:
    //   (prefix_mask & target)  != 0  <=>  an included cp STARTING BEFORE b has a TARGET class
    //   (prefix_mask & ~target) == 0  <=>  NO included cp starting before b has a non-target class
    //   (suffix_mask & ~target) != 0  <=>  an included cp starting AT/AFTER b has a NON-target class
    // The last two together mean "all non-target characters sit at/after b", so
    // the whole decision collapses to two first-hit positions:
    //   first_target     - first included cp carrying a target class
    //   first_nontarget  - first included cp carrying a non-target class
    // and a boundary b qualifies EXACTLY when first_target < b <= first_nontarget.
    // No mask is ever rebuilt per boundary, so the scan is O(n) with no
    // allocation, and the split DECISION is unchanged (tests/ws2_capture_tests.inc
    // is the oracle: same last-qualifying-boundary-wins result for every cell).
    //
    // Boundary/shortcode disjointness (why the exclusion is boundary-independent):
    // a shortcode body is [A-Za-z0-9_+-]{1,32}, so no boundary marker can fall
    // inside a span - a '.'/'!'/'?'-before-space, ZWSP/BOM/ellipsis or emoji
    // cannot start one, and the closing ':' is the span's own end. A prefix slice
    // therefore never truncates a span, and this whole-line exclusion equals the
    // per-slice filter for every boundary the scanner can produce.
    std::size_t first_target = std::wstring_view::npos;
    std::size_t first_nontarget = std::wstring_view::npos;
    while (idx < line.size() &&
           (first_target == std::wstring_view::npos ||
            first_nontarget == std::wstring_view::npos)) {
        const std::size_t cp_start = idx;
        const std::uint32_t cp = DecodeNextCodePoint(line, idx);
        if (cp == static_cast<std::uint32_t>(L':')) {
            const std::size_t span_end = SameLineShortcodeEnd(line, cp_start);
            if (span_end != std::wstring_view::npos) {
                idx = span_end; // whole ":body:" span dropped from the mask
                continue;
            }
        }
        // Per-code-point class set, through the SAME entry point the filter uses
        // (no second classification table to drift). OR over code points equals
        // the mask of their concatenation for every class predicate.
        const std::uint32_t cp_mask = ScriptMaskOfText(line.substr(cp_start, idx - cp_start));
        if (first_target == std::wstring_view::npos && (cp_mask & target_script_mask) != 0) {
            first_target = cp_start;
        }
        if (first_nontarget == std::wstring_view::npos && (cp_mask & ~target_script_mask) != 0) {
            first_nontarget = cp_start;
        }
    }
    if (first_target == std::wstring_view::npos || first_nontarget == std::wstring_view::npos) {
        // One of the two runs is missing from the whole capture, so no boundary
        // can satisfy both the prefix and the suffix test.
        return result;
    }
    idx = 0;
    while (idx < line.size()) {
        const std::size_t cp_start = idx;
        const std::uint32_t cp = DecodeNextCodePoint(line, idx);
        std::size_t marker_end = std::wstring_view::npos;
        if (cp == static_cast<std::uint32_t>(L'.') ||
            cp == static_cast<std::uint32_t>(L'!') ||
            cp == static_cast<std::uint32_t>(L'?')) {
            if (idx < line.size() && IsSameLineBoundarySpace(line[idx])) {
                marker_end = idx; // the terminator itself; spaces absorbed below
            }
        } else if (cp == static_cast<std::uint32_t>(L':')) {
            marker_end = SameLineShortcodeEnd(line, cp_start);
        } else if (cp == 0x200Bu || cp == 0xFEFFu || cp == 0x2026u) {
            marker_end = idx;
        } else if (IsEmojiBoundaryCodePoint(cp)) {
            marker_end = idx;
        }
        if (marker_end == std::wstring_view::npos) {
            continue;
        }
        std::size_t boundary = marker_end;
        while (boundary < line.size() && IsSameLineBoundarySpace(line[boundary])) {
            ++boundary;
        }
        if (boundary == 0 || boundary >= line.size()) {
            continue; // empty prefix or empty suffix: nothing to split
        }
        if (boundary <= first_target) {
            continue; // the leading run has no target-script character yet
        }
        if (boundary > first_nontarget) {
            // The source-script run starts BEFORE this boundary, so the leading
            // run already mixes scripts: not a clean target prefix. Boundaries
            // only grow, so no later candidate can pass either.
            break;
        }
        // Qualifying boundary: remember it and keep scanning (last one wins).
        result.split = true;
        result.prefix_len = boundary;
    }
    return result;
}

// Phase 8 Batch 1 (REQ-005, plan 225900 §1.5/§4.1): true when hwnd belongs to
// a console/terminal surface where a SYNTHETIC Ctrl+C is interpreted as
// SIGINT (process interrupt) instead of "copy selection". Detection is by
// window class name - ConsoleWindowClass (conhost), CASCADIA_HOSTING_WINDOW_CLASS
// (Windows Terminal hosting frame), PseudoConsoleWindow (OpenConsole/pseudo
// console, also what GetConsoleWindow() returns under WT) - checked on the
// window itself AND its GA_ROOT ancestor, because the foreground hwnd may be
// the top-level frame or a nested console child. Class-name matching is more
// precise than exe-name matching: the selected-text hwnd in a terminal tab is
// owned by conhost/WT, not by the shell exe running inside it.
// Fails OPEN (returns false = keep existing behavior) on null/invalid hwnd
// or any class-query failure, so every non-terminal app retains the exact
// pre-Phase-8 clipboard capture path (regression blocker by construction).
// This gate was introduced for the DRAG CAPTURE path (run_drag_translate);
// the double-Ctrl+C path is deliberately not gated (user-initiated
// keystrokes). V10F FUP-01/D3 additionally routes it into the ENTER translate
// pipeline via IsEnterTranslateExcludedApp, and extends detection with the
// third-party terminal window classes plus a terminal-emulator exe-name
// fallback for emulators that own a non-console-class window (see the .cpp).
bool IsConsoleCaptureUnsafe(HWND hwnd);

// Sends Ctrl+A to select all text in the active control.
bool SelectAll();

// ---- REQ-R04: clipboard copy-settle polling (Electron IPC robustness) ----
//
// Replaces the old fixed Sleep(35) after Ctrl+C. BackupClipboard() never calls
// EmptyClipboard(), so reading the clipboard before the target app's copy
// handler has written returns STALE text (audit 2.3: smart bypass then treats
// the stale English text as "already in target language" and skips
// translation - Electron apps like Discord/Slack commit the clipboard over IPC
// with unbounded latency). GetClipboardSequenceNumber() is a per-desktop
// counter incremented on every clipboard write (EmptyClipboard/SetClipboardData),
// so we wait until the number provably leaves its pre-Ctrl+C baseline and then
// until it holds stable. The stability window is required because handlers that
// write EmptyClipboard() first and SetClipboardData() second bump the sequence
// twice; reading on the first bump would observe an EMPTY clipboard.

// Max wait for the sequence number to move off the pre-Ctrl+C baseline.
// REQ-001 (session 260910_0003, Issue A): shrunk 180 -> 80 ms. The 180 ms
// budget was tuned for slow Electron clipboard commits, but it also taxes
// every confirmed-empty copy (Discord empty input: Ctrl+C over an empty
// selection changes nothing, so the WHOLE chord budget burns before the
// worker's has_text=0 send-through - the reported 1.55 s freeze). 80 ms
// stays generous for real commits (field logs: a legit copy moves the
// sequence within <50 ms) while capping the empty-input penalty. The
// single-shot callers sharing this default (drag path, double-Ctrl+C
// handler) accept the same 80 ms timeline (user-approved).
inline constexpr uint32_t kClipboardChangeTimeoutMs = 80;
// The sequence must hold this long after the last observed change before reading.
inline constexpr uint32_t kClipboardStableWindowMs = 16;
// Poll cadence for the real-clipboard driver (delegation: 5-10 ms).
inline constexpr uint32_t kClipboardPollIntervalMs = 8;
// Hard wall-clock deadline for the whole wait (change detection + settling).
inline constexpr uint64_t kClipboardCopyDeadlineMs =
    kClipboardChangeTimeoutMs + kClipboardStableWindowMs;

// ---- REQ-039 (chat-window Enter capture: Chromium dropped-chord) ----------
//
// Electron/Chromium targets intermittently drop a synthetic Ctrl+C chord:
// the selection commands were delivered, SendInput reports success, but the
// renderer-side clipboard write never lands (GetClipboardSequenceNumber
// stays on the pre-chord baseline), so CopySelectionWithSequenceWait's
// REQ-R04 stale-read refusal fires on a chord the app silently discarded
// (user log emebalachat_260907204046 L1782/L1860/L1939 - Discord, class
// Chrome_WidgetWin_1; same signature as PowerToys issue #46485). One such
// drop on the bare-Enter path means an EMPTY capture, which the worker's R5
// hold turns into a swallowed Enter. The fix re-runs the full
// selection+copy cycle a bounded number of times: every selection primitive
// (SelectAll / keyboard geometry / EM_SETSEL(last, caret)) is idempotent,
// and the sequence-wait re-baselines each attempt, so a late commit from an
// earlier chord is read as a confirmed copy rather than stale text.
inline constexpr int kClipboardCopyChordAttempts = 2;
// Settle between chord attempts so the target's input pipeline can drain -
// a half-processed chord is one drop hypothesis this gap addresses.
inline constexpr uint32_t kClipboardCopyChordRetryGapMs = 30;

// Backoff schedule (REQ-001, session 260910_0003 Issue A; SUPERSEDES the
// Option D {180, 400, 800} schedule from session 260910_0001): on a
// non-EM control with an EMPTY input (Discord et al., CategoryA), Ctrl+C
// legitimately changes nothing, the sequence never moves, and the
// stale-read refusal burns EVERY attempt at its full timeout - the old
// schedule stacked 180+400+800 ms (+ Sleep/gap overhead) into a ~1.5 s
// freeze before the worker's has_text=0 send-through, during which the
// user's impatient second Enter passed the hook (worker_busy) and the
// worker's late send-through then delivered BOTH Enters (duplicate Enter).
// The fix shrinks the whole cycle: attempt 1 waits the (now 80 ms)
// single-shot budget, attempt 2 waits 120 ms, and the schedule sums to
// <=200 ms. Real text-bearing copies move the sequence within ~50 ms
// (field logs: Option D showed attempt-2 confirming 400 ms writes, but
// those commits were still no-change-at-180 cases on EMPTY-selection
// targets; an actual text commit is confirmed in the sub-80 ms fast path).
// The stale-read refusal semantics are unchanged: a sequence that never
// moves is still Failed - only the patience shrinks.
inline constexpr uint32_t kClipboardCopyAttemptTimeoutMs[kClipboardCopyChordAttempts] =
    {80, 120};
static_assert(kClipboardCopyAttemptTimeoutMs[0] == kClipboardChangeTimeoutMs,
              "REQ-001: attempt 1 must equal the single-shot 80 ms budget");
static_assert(kClipboardCopyAttemptTimeoutMs[0] + kClipboardCopyAttemptTimeoutMs[1] <= 200,
              "REQ-001: the chord retry schedule must stay within the 200 ms cap");

// ---- REQ-051 (session 260921, symptom A-1): ONE shared copy-chord retry ----
// policy for the drag and Enter paths. The per-attempt change-timeout rule is
// a single pure function parameterized by the cycle's total attempt count:
//   * attempt 0 always waits the single-shot 80 ms budget (REQ-R04/REQ-001);
//   * the LAST attempt of a multi-attempt cycle waits the extended 120 ms
//     patience (the REQ-001 retry pattern: a late Electron IPC commit gets a
//     longer window on the final try);
//   * middle attempts wait 80 ms;
//   * out-of-range indices fall back to the single-shot budget (the
//     established CopyAttemptTimeoutMs contract, pinned by the REQ-001 tests).
// The two paths keep SEPARATE attempt budgets: the Enter chord cycle stays at
// kClipboardCopyChordAttempts = 2 (its REQ-001 ~200 ms empty-input cap is a
// shipped regression fix and must not regress), while the drag path grows to
// kDragCopyChordAttempts = 3 - the confirmed symptom-A root cause is slow-
// focus Electron targets missing the synthetic Ctrl+C, and the documented
// ~100-200 ms focus-transition latency can outlive a 2-attempt / ~230 ms
// cycle; the third attempt (after another kDragCopyRetryBackoffMs settle)
// lands at ~300 ms with the extended 120 ms patience.
constexpr uint32_t CopyChordRetryAttemptTimeoutMs(int attempt, int total_attempts) {
    if (attempt <= 0) {
        return kClipboardChangeTimeoutMs; // attempt 1 / single-shot / fallback
    }
    if (total_attempts >= 2 && attempt == total_attempts - 1) {
        return kClipboardCopyAttemptTimeoutMs[1]; // extended final patience (120)
    }
    return kClipboardChangeTimeoutMs; // middle attempts
}

// 0-based attempt index -> per-attempt change timeout. Out-of-range indices
// fall back to the attempt-1 budget (the safe, established timeline); the
// retry loop only ever passes in-range values under the CopyChordRetryWarranted
// budget. Single shared definition for CopySelectedText and the unit tests.
// REQ-051 (symptom A-1): re-expressed as the Enter-path profile (2 attempts)
// of the ONE shared schedule CopyChordRetryAttemptTimeoutMs above - every
// pinned value is preserved (80/120 in-range, single-shot fallback outside).
constexpr uint32_t CopyAttemptTimeoutMs(int attempt) {
    return CopyChordRetryAttemptTimeoutMs(attempt, kClipboardCopyChordAttempts);
}

// Pure retry-warrant predicate (single definition shared by
// CopySelectedText and the unit tests; same discipline as
// SelectionReleaseRequired / EmptyCaptureNeedsHold). attempt_index is
// 0-based. False when the attempt budget is exhausted or when the
// established selection is PROVABLY EMPTY - the REQ-034 F3-B paste-window
// geometry (EM_SETSEL(last, last): Ctrl+C over an empty selection
// legitimately changes nothing, so re-sending the chord can only add
// latency before the worker's silent send-through).
constexpr bool CopyChordRetryWarranted(int attempt_index, bool selection_provably_empty) {
    return (attempt_index + 1 < kClipboardCopyChordAttempts) && !selection_provably_empty;
}

// Drag-path strengthened retry cycle (REQ-051 symptom A). Replaces the old
// fixed 2-attempt drag retry (2 x 80 ms + one 70 ms backoff); the 3rd attempt
// is the slow-focus Electron recovery. Worst case on the drag worker thread:
// 80 + 70 + 80 + 70 + 120 = 420 ms (the GUI pump stays free - the cycle runs
// on SingleSlotWorker thread, same contract as the REQ-R1 offload).
inline constexpr int kDragCopyChordAttempts = 3;
inline constexpr uint32_t kDragCopyAttemptTimeoutMs[kDragCopyChordAttempts] = {80, 80, 120};
static_assert(kDragCopyAttemptTimeoutMs[0] == kClipboardChangeTimeoutMs,
              "REQ-051: drag attempt 1 must equal the single-shot 80 ms budget");
static_assert(kDragCopyAttemptTimeoutMs[kDragCopyChordAttempts - 1] ==
                  kClipboardCopyAttemptTimeoutMs[1],
              "REQ-051: drag final attempt reuses the established 120 ms patience");
// REQ-005 (session 260910_0003 Task B) settle time between drag copy-chord
// attempts, MOVED here from main.cpp so the drag retry cycle and any future
// caller share ONE definition. The click that starts the job lands on our
// WS_EX_NOACTIVATE drag icon, so the text-source window may need a moment to
// (re-)acquire the foreground before the re-sent Ctrl+C chord reaches it.
inline constexpr uint32_t kDragCopyRetryBackoffMs = 70;
static_assert(kDragCopyRetryBackoffMs >= 60 && kDragCopyRetryBackoffMs <= 80,
              "REQ-005: drag copy retry backoff must stay inside the 60-80 ms directive");
static_assert(kDragCopyAttemptTimeoutMs[0] + kDragCopyAttemptTimeoutMs[1] +
                      kDragCopyAttemptTimeoutMs[2] +
                      kDragCopyRetryBackoffMs * (kDragCopyChordAttempts - 1) <=
                  500,
              "REQ-051: worst-case 3-attempt drag copy cycle stays <= 500 ms");

// The shared copy-chord retry driver behind the drag path (REQ-051): runs
// CopySelectionWithSequenceWait up to total_attempts times, sleeping
// settle_ms between attempts so the target's input pipeline can drain (the
// established kDragCopyRetryBackoffMs pattern). THE REQ-R04 INVARIANT HOLDS
// FOR EVERY ATTEMPT: CopySelectionWithSequenceWait re-reads the clipboard
// sequence number as its baseline IMMEDIATELY BEFORE its own Ctrl+C, so a
// late commit from an earlier chord is absorbed into the fresh baseline and
// can never be read as stale text. Per-attempt budgets come from the unified
// schedule above. Runs on a worker thread; the Sleep never blocks the GUI.
bool CopyChordWithSettledRetry(int total_attempts, uint32_t settle_ms);

// ---- BUG-002 (session 260913_0002): SelectAll rescue for structured ---------
// contenteditable targets (Reddit composer class) -----------------------------
// The non-EM CategoryB capture selects via the Home-keyboard geometry
// (SelectMessageBlock). Chromium structured-content editors (Lexical/
// ProseMirror-class: Reddit, Facebook, Discord web, ...) reconcile their own
// selection model against the DOM while the user types. Documented failure
// class: the editor's selectionchange reconciliation replaces the anchor's
// text node and the NEXT synthetic caret-motion key silently fails to extend
// the selection (Playwright issue #40986); Chromium's own select-all
// collapses outright when non-editable elements sit at the editing host's
// content edges (portabletext/editor PR #2912), which is why these editors
// bind and re-apply their OWN select-all (ProseMirror Mod-a) instead of
// trusting native gestures. Net effect on the Enter pipeline: the geometry
// chord copies an empty/collapsed selection, the clipboard sequence never
// moves (or commits an empty payload), CopySelectedText returns empty, and
// the worker's R5 hold surfaces the false 'no selection' notice while the
// user's Enter is swallowed (BUG-002: '번역할 텍스트가 선택되어있지 않습니다'
// on Reddit).
// The rescue re-attempts the capture ONCE with SelectAll (Ctrl+A): the
// editor-owned gesture structured editors re-apply themselves, and already
// the field-proven primary primitive for the Chromium/Electron CategoryA
// chat class (Discord/Slack/Teams). Scope gates (never widen):
//   - EM path excluded: real EDIT/RichEdit controls keep their synchronous
//     EM_SETSEL(last, caret) geometry and their own dropped-chord retry.
//   - CategoryA excluded: SelectAll is already its primary primitive, so a
//     rescue would only repeat an identical chord.
// The rescued capture is a whole-input span; the existing slice-before-guard
// and the worker's F3 recomposition ([prefix verbatim][translated block]
// covering the whole captured span exactly, worker.cpp ExecuteTask comment)
// keep the paste-back byte-safe under the same contract as every
// SelectMessageBlock whole-capture today.
constexpr bool SelectAllRescueWarranted(bool em_path, AppCategory category) {
    return !em_path && category == AppCategory::CategoryB;
}

// BUG-003 (session 260913_0002, 23:23 report): paste-saturated K on a -----
// rescued whole-document capture ----------------------------------------------
// The hook SATURATES K to kMaxEnterTranslateNewlines on a user Ctrl+V
// (hook.cpp: a paste deposits an unknown number of logical newlines that no
// Shift+Enter keystroke announced, so the next bare Enter translates the
// WHOLE capture once - sound for the [0..caret) accumulation geometry the
// saturation was written for). A SelectAll-rescued capture is a
// WHOLE-DOCUMENT span by construction, so "whole capture = the pasted block"
// is provably false there: on a guard-passing capture (<= 8192 CRLF
// boundaries after CRLF normalization, 16384 newline chars / 2 per CRLF)
// FindCurrentBlockStart can never cross a saturated K+1 = 16385 terminators,
// so block_start stays 0, the worker's F3
// slice never engages, the engine re-translates every previously translated
// block, and the paste-back replaces the whole document with it (the user's
// "위 문단까지 재번역" BUG-003 report; reachable only after the BUG-002
// rescue made whole-document captures on structured contenteditables
// succeed at all).
// Re-anchor a saturated K to the document-end block (K=0 semantics: the last
// logical line - the one boundary FindCurrentBlockStart can still prove from
// the capture bytes). This is the F3 design's own safe direction: an
// under-slice misses text, an over-claimed block DESTROYS already-translated
// content. Scope: ONLY the rescue's whole-document span; a saturated K on a
// non-rescue capture (the paste-accumulation geometry that motivated the
// saturation) keeps its established whole-capture semantics.
constexpr int EffectiveBlockSliceK(int shift_enter_count, bool select_all_rescued) {
    if (select_all_rescued &&
        shift_enter_count >= static_cast<int>(kMaxEnterTranslateNewlines)) {
        return 0; // document-end block: the last logical line
    }
    return shift_enter_count;
}

// S1 (session 260914_0001, HANDOFF §2 recommended design): the SelectAll
// rescue's scattered provenance out-param (bool* select_all_rescued) is
// consolidated into ONE struct so every consumer reads the same source of
// truth. ZERO behavior change: `rescued` carries the exact boolean the old
// out-param carried (false unless a /009 or /010 rescue cycle confirmed the
// capture), and `origin` records WHICH rescue site confirmed it (shape-only
// enum, never user content) - the worker's /043 //044 DIAG lines may print
// it, but the existing needle text stays byte-identical.
// `explicit operator bool` keeps the condition algebra (`if (provenance)`)
// equivalent to the old `if (select_all_rescued)` reads; the truth-table
// pure predicates (PostPasteCollapseRequired / RescueLiveSelectionNeedsConsume)
// still take plain bool - the struct only tidies the TRANSFER path, the
// condition algebra is frozen (S0 golden G1/G5).
struct RescueProvenance {
    bool rescued = false;
    enum class Origin { none, chord_rescue_009, chord_rescue_010 } origin = Origin::none;
    explicit operator bool() const { return rescued; }
};

enum class ClipboardCopyOutcome { Pending, Confirmed, Failed };

// Pure, time-parameterized state machine behind CopySelectionWithSequenceWait().
// Deliberately free of Win32 calls so the complete timeline matrix (including
// the two-step EmptyClipboard->SetClipboardData race) is unit-testable
// headlessly with synthetic timestamps; see TestClipboardSequencePolling().
class ClipboardCopyWatcher {
public:
    // change_timeout_ms: per-attempt change budget (backoff schedule above).
    // The hard wall-clock deadline is derived as change_timeout_ms +
    // kClipboardStableWindowMs. The default keeps every single-shot caller on
    // the single-shot 80 ms / 96 ms REQ-R04 timeline (REQ-001 shrink).
    ClipboardCopyWatcher(uint32_t pre_copy_seq, uint64_t start_ms,
                         uint32_t change_timeout_ms = kClipboardChangeTimeoutMs)
        : pre_seq_(pre_copy_seq), start_ms_(start_ms), last_seq_(pre_copy_seq),
          change_timeout_ms_(change_timeout_ms) {}

    // Feed the clipboard sequence number observed at now_ms (same clock epoch
    // as start_ms; now_ms must be monotonically non-decreasing).
    ClipboardCopyOutcome Update(uint32_t current_seq, uint64_t now_ms);

    ClipboardCopyOutcome Outcome() const { return outcome_; }

private:
    uint32_t pre_seq_;
    uint64_t start_ms_;
    uint32_t last_seq_;
    uint32_t change_timeout_ms_;
    uint64_t last_change_ms_ = 0;
    bool advanced_ = false;
    ClipboardCopyOutcome outcome_ = ClipboardCopyOutcome::Pending;
};

// Sends Ctrl+C via CopySelection() and waits for the clipboard write using
// GetClipboardSequenceNumber() polling with the constants above. The baseline
// sequence number is captured IMMEDIATELY before the keystroke, so sequence
// jumps caused by the worker's earlier BackupClipboard()/RestoreClipboard()
// writes are absorbed by this fresh read (REQ-R04 directive).
// Returns true only when the clipboard provably changed (fresh data is safe to
// read). Returns false on SendInput failure or timeout: callers MUST NOT read
// the clipboard afterwards - it would still hold stale content.
// change_timeout_ms is the per-attempt change budget (see the backoff
// constants above); the default keeps single-shot callers (main.cpp
// double-Ctrl+C handler, drag path) on the same 80 ms timeline as attempt 1.
bool CopySelectionWithSequenceWait(uint32_t change_timeout_ms = kClipboardChangeTimeoutMs);

// ---- REQ-R13 (overlaps this batch): OpenClipboard contention backoff ----
inline constexpr int kClipboardOpenMaxAttempts = 5;
inline constexpr uint32_t kClipboardOpenBaseDelayMs = 5;
// Exponential retry schedule: attempts 1..4 yield 5, 10, 20, 40 ms sleeps
// (total 75 ms, inside the ~100 ms budget); 0 means "stop retrying".
constexpr uint32_t ClipboardOpenBackoffDelayMs(int attempt) {
    if (attempt < 1 || attempt >= kClipboardOpenMaxAttempts) {
        return 0;
    }
    return kClipboardOpenBaseDelayMs << (attempt - 1);
}

// ---- REQ-027 (Phase A §A-2): editor caret-offset tracker ----
//
// REQ-027 (Phase A §A-2): EM_*를 실제 처리하는 컨트롤 한정 "직전 번역 지점
// 오프셋" 추적기. CategoryB 에디터에서 Enter 시 SelectMessageBlock(전체~캐럿)
// 대신 EM_SETSEL(last_offset, caret)로 새로 입력한 부분만 선택한다.
// B-6b (design 192100 §2.3): 진입 판정은 클래스명 화이트리스트가 아니라
// 능력 프로브(ProbeEmCapability/ClassifyEmProbe)다. EM_*를 처리하지 않는
// 컨트롤(브라우저/Electron/WinUI/VSCode)은 false를 반환하고 호출자가
// SelectMessageBlock으로 폴백한다. 클래스명은 DIAG 속성 로그로만 기록되며
// 판정에는 절대 사용되지 않는다(미래의 신형 EM 처리 컨트롤 자동 포용).

// ---- REQ-027 B-6b: capability-based EM detection (design 192100 §2.3) ----
//
// PROBE CONTRACT: ProbeEmCapability is READ-ONLY (EM_GETSEL / EM_GETLIMITTEXT /
// WM_GETTEXTLENGTH / EM_GETLINECOUNT / EM_LINEFROMCHAR only - EM_SETSEL is used
// exclusively by the real selection step, never the probe) and its verdict is
// decided WITHOUT window class names. Every message goes through the SendEm
// wrapper (SendMessageTimeoutW, 100 ms cap, SMTO_ABORTIFHUNG) so a hung target
// cannot stall the worker (design §2.5.A2 deadlock budget).
enum class EmCapability { Capable, NotCapable, Unknown };

// Raw observations of one ProbeEmCapability run. Plain data so the decision
// core below is pure (zero Win32 contact) and unit-testable headlessly -
// the same seam pattern as EditCaretTracker_EstimateNextOffset.
// Input P2-1 (v0.10.5): the selection is read through the EM_GETSEL OUT-pointer
// parameters (full 32-bit DWORDs each - win32k marshals both pointers cross-
// process via the SfnOPTOUTLPDWORDOPTOUTLPDWORD thunk, so no 16-bit
// LOWORD/HIWORD saturation at 65,535 code units can occur).
struct EmProbeSignals {
    bool getsel_handled = false; // EM_GETSEL answered within the timeout
    DWORD sel_start = 0;         // 32-bit start offset (EM_GETSEL out-pointer)
    DWORD sel_end = 0;           // 32-bit end offset (EM_GETSEL out-pointer)
    bool limit_ok = false;       // EM_GETLIMITTEXT answered
    ULONG_PTR limittext = 0;
    bool len_ok = false;         // WM_GETTEXTLENGTH answered
    ULONG_PTR textlen = 0;
    bool count_ok = false;       // EM_GETLINECOUNT answered
    ULONG_PTR linecount = 0;
    bool linefromchar_ok = false; // EM_LINEFROMCHAR(-1) answered
};

// Pure decision core behind ProbeEmCapability: design 192100 §2.3 skeleton +
// VP-approved DefWindowProc false-positive hardening (ruling 260907 21:55).
// SendMessageTimeoutW reports SUCCESS even when DefWindowProc answers 0 to an
// UNHANDLED message, so call success alone is not evidence of EM_* handling.
// In the ambiguous (0,0) EM_GETSEL case, Capable requires positive evidence
// from the EM line model: a real EDIT/RichEdit reports linecount >= 1 even
// for an empty document, while a generic window leaves EM_GETLINECOUNT to
// DefWindowProc (reply 0) and is structurally NotCapable. Unknown = partial
// or inconclusive evidence; both Unknown and NotCapable make callers fall
// back to SelectMessageBlock (only the DIAG code differs: /006 vs /007).
constexpr EmCapability ClassifyEmProbe(const EmProbeSignals& s) {
    if (!s.getsel_handled) {
        return EmCapability::NotCapable; // EM_GETSEL timed out: EM path unusable
    }
    if (s.sel_start != 0 || s.sel_end != 0) {
        return EmCapability::Capable;    // meaningful selection/caret: EM_GETSEL handled
    }
    const bool em_line_model = s.count_ok && s.linecount >= 1;
    if (s.len_ok && s.textlen > 0) {
        // Caret at document start in a NON-empty document (e.g. Home pressed):
        // proceed only when the rest of the EM family answers consistently.
        return (em_line_model && s.linefromchar_ok) ? EmCapability::Capable
                                                    : EmCapability::Unknown;
    }
    if (s.len_ok) {
        // Empty document: (0,0) is the only valid caret. A real empty editor
        // has linecount >= 1; a generic text-less window answers 0/DefWindowProc
        // -> the false positive the 21:55 ruling closed (was Capable in §2.3).
        return em_line_model ? EmCapability::Capable : EmCapability::NotCapable;
    }
    // Length query itself silent: at most partial evidence -> conservative fallback.
    return (em_line_model || s.limit_ok) ? EmCapability::Unknown : EmCapability::NotCapable;
}

// hwnd: 포그라운드 최상위 창 (hook이 캡처한 target_hwnd).
// 반환: true = 오프셋 선택 성공(EM_SETSEL 적용됨, 이후 Ctrl+C 진행),
//       false = 폴백 필요(능력 없음 Unknown/NotCapable·교착/실패).
bool EditCaretTracker_TrySelectNewText(HWND hwnd);

// 치환 성공 후 호출 — 직전 번역 지점 오프셋을 갱신한다.
// pasted=true이고 hwnd가 추적 중이면 EM_GETSEL 재조회 우선, 실패 시
// last + pasted_cch 추정치로 갱신. pasted=false면 갱신하지 않는다.
//
// B-6a 호출 시점 계약 (design 210000_architect §2.2 수정안 (a)): 개행이 주입되는
// 경로(CategoryB/inject_enter && h1_ok)에서는 반드시 SendEnterKey + 아래 settle
// 폴 이후에 호출해야 한다. 저장되는 오프셋은 다음 Enter의 EM_SETSEL 시작점이라,
// 개행 전 캐럿을 저장하면 선행 CRLF(UTF-16 2유닛)가 선택에 흡수되고 치환으로
// 소멸한다(ISSUE-1 줄병합). 개행 미주입 경로는 치환 직후 호출이 정확하다(캐럿이
// 이미 치환 끝).
void EditCaretTracker_NotifyReplacement(HWND hwnd, bool pasted, size_t pasted_cch);

// ---- REQ-027 B-6a: post-newline settle (ISSUE-1 line-merge fix) -----------
// SendEnterKey is an async SendInput (down + 35ms hold + up); the target may
// not have written the newline when the worker re-samples the caret. Spec
// (design §2.2 mandatory companion): fixed kNewlineSettleMs wait, then an
// EM_GETSEL visibility poll at kNewlineSettlePollMs intervals, max
// kNewlineSettlePollMax times (poll budget stays inside the §2.5.A2 deadlock
// bound). Exhaustion only logs EditCaretTracker/008 and proceeds: NO +2
// compensation (that is rejected variant (b) - single-LF controls would be
// over-stored); the next Enter's clamp (EditCaretTracker/004) is the last
// safety net ("settle failure allowed", design §2.2).
inline constexpr uint32_t kNewlineSettleMs = 50;
inline constexpr uint32_t kNewlineSettlePollMs = 25;
inline constexpr int kNewlineSettlePollMax = 4;

// Sentinel for a caret sample that could not be taken. EM_GETSEL saturates at
// 65535 (WORD packing), so UINT32_MAX can never collide with a real offset.
inline constexpr DWORD kEditCaretUnknown = UINT32_MAX;

// Read-only caret (selection-end) probe through the same gates as
// NotifyReplacement: focus candidate resolution + EM_* capability probe
// (B-6b: ClassifyEmProbe verdict, class name irrelevant) + EM_GETSEL within
// the 100ms deadlock budget. Returns kEditCaretUnknown when any gate fails.
// Used by the worker to capture the pre-newline caret for the settle
// comparison below.
DWORD EditCaretTracker_SampleCaret(HWND hwnd);

// Block (bounded) until the caret on hwnd moves off pre_newline_caret - proof
// the injected newline is visible to EM_GETSEL - or the settle budget is
// spent. No-op besides the fixed wait when pre_newline_caret is
// kEditCaretUnknown. Call between SendEnterKey and NotifyReplacement.
void EditCaretTracker_SettleNewlineVisible(HWND hwnd, DWORD pre_newline_caret);

// REQ-027 headless test seam (design §3 B-4 item 4): the pure part of the
// NotifyReplacement offset-update rule - the EM_GETSEL-requery-failure
// estimate "last + pasted_cch", saturating at UINT32_MAX (the state map
// stores UTF-16 code-unit offsets in a DWORD). No Win32 contact, so the
// arithmetic is unit-testable without a live editor (TestReq027CaretTracker).
inline constexpr uint32_t EditCaretTracker_EstimateNextOffset(uint32_t last, size_t pasted_cch) {
    const uint64_t sum = static_cast<uint64_t>(last) + pasted_cch;
    return sum > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(sum);
}

// ---- REQ-034 F2-B': leading-CRLF self-correction (design 260907 173700 §4.1) ----
//
// Root cause (debug 260907 173700 §F2): the stored EM_SETSEL start is only
// ever advanced by the pipeline, so out-of-band user edits (manual Shift+
// Enter, paste, backspace) drift it: the next Enter's capture begins with
// the "\r\n" the user typed at the saved boundary, and the replacement
// swallows the line break (line merge - user log emebalachat_260907171452
// L997/L1147). The primary verdict is measured, not inferred: when the
// EM-path CAPTURE starts with a leading CRLF, the stored start pointed at a
// newline - self-correct by re-selecting from 0.
//
// Pure seam (same pattern as ClassifyEmProbe/EstimateNextOffset): narrow by
// design - the CRLF pair only. A lone '\r'/'\n' at index 0 is normal block
// content in single-LF controls and must NOT trigger a re-capture (that is
// the REQ-027 normal-progress contract; TestReq034NoLeadingCrlfNormalProgress
// pins it). Widening is deferred to the D-4 per-app matrix measurement.
inline constexpr bool EditCaretTracker_HasLeadingCrlf(std::wstring_view captured) {
    return captured.size() >= 2 && captured[0] == L'\r' && captured[1] == L'\n';
}

// REQ-036 (docs/260907_0001 session, log emebalachat_260907200313 L247-264/
// L322-326/L437-448): count the CRLF pairs that prefix an EM-path capture.
// A pair proves a hook pass-through Enter inserted a block terminator the
// stored offset never advanced over (out-of-band newline). Unlike the
// HasLeadingCrlf predicate above (single pair, reselect trigger), this counts
// EVERY consecutive pair: each pass-through Enter that terminated a block
// between the stored offset and the caret contributed one pair, and each one
// must push the effective selection start forward by that newline's
// DOCUMENT width - 1 or 2 UTF-16 units, MEASURED via DocNewlineWidth below
// (REQ-F1: the clipboard's 2-unit pair is a normalization artifact, never
// the document's storage width).
// Pure seam: no Win32 contact, unit-testable headlessly.
inline constexpr size_t EditCaretTracker_CountLeadingCrlfPairs(std::wstring_view captured) {
    size_t n = 0;
    while (captured.size() >= 2 * (n + 1) &&
           captured[2 * n] == L'\r' && captured[2 * n + 1] == L'\n') {
        ++n;
    }
    return n;
}

// ---- REQ-F1 (docs/260908_0001 session): clipboard-vs-document newline width ----
//
// Root cause (user log emebalachat_260908062830 L546-550/L787-791/L1120-1124):
// the compensation below advanced the stored start by 2 UTF-16 units per
// leading CRLF pair, but the clipboard NORMALIZES every newline to "\r\n"
// while the document may store each newline as a single LF unit (Notepad's
// RichEditD2DPT: field arithmetic 63 captured vs 60 selected units over 3
// newlines -> 1 unit per document newline). The 2-units-per-pair advance
// overshot the true block start, the re-selection began INSIDE the block,
// and the block's first character(s) stayed outside the replacement - the
// "first char residue" ahead of the pasted translation ("오"/"처"/"왜 ").
// The width must be MEASURED from the capture-vs-selection arithmetic,
// never assumed.
//
// Pure seam: count the newline SEQUENCES in a capture. A "\r\n" pair, a
// lone "\n", and a lone "\r" each count as ONE sequence. No Win32 contact.
inline constexpr size_t EditCaretTracker_CountNewlineSequences(std::wstring_view captured) {
    size_t n = 0;
    for (size_t i = 0; i < captured.size(); ++i) {
        if (captured[i] == L'\n') {
            ++n;
        } else if (captured[i] == L'\r' &&
                   (i + 1 >= captured.size() || captured[i + 1] != L'\n')) {
            ++n;
        }
    }
    return n;
}

// REQ-F1 pure seam: back-compute the DOCUMENT's UTF-16 newline width from
// the capture-vs-selection arithmetic. The capture is the CLIPBOARD text
// (every newline CRLF-normalized, 2 units); the selection span is the same
// range's DOCUMENT unit count. For a uniform-width document:
//   captured == sel_span            -> every document newline is CRLF (width 2)
//   captured == sel_span + sequences-> every document newline is LF (width 1)
// Any other relation is a mixed-width document or a non-normalized capture
// whose leading-newline widths arithmetic cannot recover: return 0 and the
// caller must keep the original capture (refuse - never guess a width; the
// hardcoded-width guess is exactly the F1 defect).
inline constexpr size_t EditCaretTracker_DocNewlineWidth(size_t captured_units,
                                                         size_t sel_span_units,
                                                         size_t newline_sequences) {
    if (newline_sequences == 0 || captured_units < sel_span_units) {
        return 0;
    }
    if (captured_units == sel_span_units) {
        return 2;
    }
    if (captured_units == sel_span_units + newline_sequences) {
        return 1;
    }
    return 0;
}

// REQ-036 surgical FIX-1 worker-sent-newline notification: call AFTER the
// worker's own SendEnterKey when the task ends WITHOUT a paste (IME backstop,
// paste-window send-through, empty/bypass send-through - the full enumeration
// is in the debug-surgical report). The Enter this process just sent inserted
// the CURRENT block's terminator in the document; the stored offset must
// advance past it or the NEXT Enter's capture begins with the CRLF pair that
// splits the two out-of-band block boundaries. pre_newline_caret is sampled
// by the caller BEFORE SendEnterKey (the B-6a pre-sample pattern). Settles
// (same budget as the paste path), then re-queries EM_GETSEL and stores the
// measured caret - measurement, not a +2 assumption, so single-LF controls
// store correctly too. No-op when the hwnd is untracked or any EM gate fails
// (the stored offset is then left alone; FIX-2 compensates at capture time).
void EditCaretTracker_NotifySentNewline(HWND hwnd, DWORD pre_newline_caret);

// REQ-036 surgical FIX-2 data-driven compensation, width-corrected by
// REQ-F1: after an EM-path capture that begins with N leading CRLF pairs
// (N >= 1), the stored start was N newlines behind the true block boundary.
// Instead of re-selecting from 0 (which grabs every PRECEDING already-
// translated block - the whole-document retranslation defect of REQ-036)
// or re-selecting and re-copying at all (extra clipboard round-trip whose
// re-copy can only reproduce bytes we already hold), this advances the
// stored offset by exactly N * width units, where width is the document's
// MEASURED UTF-16 newline width back-computed from the capture text vs the
// live selection span (DocNewlineWidth above - the clipboard normalizes
// newlines to CRLF, but the document may store single-unit LFs; the old
// hardcoded 2-units-per-pair advance overshot LF documents and left the
// block's first character(s) outside the replacement - the F1 residue).
// The capture text is the second argument: the function recounts the
// leading pairs from it, so caller and callee can never disagree. When
// the width is not recoverable (mixed-width document, non-normalized
// capture, or capture shorter than the selection span) the function
// refuses and changes NOTHING: the caller keeps the original capture and
// its fallback budget. The caller then strips the leading pairs from the
// capture text by their 2*N CLIPBOARD units (the newline now sits OUTSIDE
// the replacement, so the block boundary survives) and the pipeline
// proceeds with the corrected text directly. Same gate discipline as
// TrySelfCorrectReSelect (focus resolution + capability probe + stored-
// entry-ahead check + stale clamp); returns false when the hwnd is
// unusable, the entry is missing/already 0, the width is unrecoverable, or
// the advanced start would exceed the measured caret.
bool EditCaretTracker_CompensateLeadingNewlines(HWND hwnd, std::wstring_view captured);

// REQ-039: read-only probe of the CURRENT EM selection range on the focus
// candidate resolved for hwnd. True only when the control is EM-capable AND
// the probe successfully reads an exactly-empty range (start == end >= 0) -
// the REQ-034 F3-B paste-window geometry where a subsequent Ctrl+C
// legitimately leaves the clipboard sequence untouched. All gates fail to
// false (untracked / non-EM / probe timeout), which simply means "retry is
// allowed": a non-EM control's copy failure is not provably legitimate, so
// the chord re-send proceeds and only the attempt budget bounds it. Pure
// read: EM_GETSEL never mutates state (same primitive ProbeEmCapability
// uses, same SendEm 100 ms deadlock bound).
bool EditCaretTracker_SelectionProvablyEmpty(HWND hwnd);

// Self-correction re-selection for the once-per-Enter retry (CopySelectedText
// drives predicate -> re-select -> re-copy). Same gates as TrySelectNewText
// (focus resolution + EM capability + SendEm 100 ms budget), then
// EM_SETSEL(0, caret) and stores start 0 + the REQ-034 baseline_textlen
// auxiliary signal. Returns false - changing nothing - when the hwnd is
// unusable/NotCapable/Unknown, any EM call fails, or the stored start is
// already 0: that is the already-safe whole-block geometry (the document
// itself begins with a newline), so re-capturing identical bytes would only
// add a clipboard round trip and a repeat-retry risk. On true the next Enter
// starts from 0 (safe whole-block) until the following NotifyReplacement
// restores real-caret progress.
bool EditCaretTracker_TrySelfCorrectReSelect(HWND hwnd);

// High-level pipeline helper:
// Classifies the window via ClassifyAppWindow(hwnd) and selects text with
// SelectAll() (CategoryA), the REQ-027 EditCaretTracker EM_SETSEL path
// (CategoryB + standard EDIT/RichEdit classes only), or SelectMessageBlock()
// (CategoryB fallback for everything else), then runs the REQ-R04
// sequence-number copy-settle wait and retrieves clipboard text.
// REQ-036 FIX-2: when the EM-path capture begins with N leading CRLF pairs,
// the stored start lagged N out-of-band block terminators behind - advance
// the stored offset AND the live selection by exactly 2*N units, trim the
// same units from the capture text, and hand the corrected text to the
// pipeline (no re-copy; data-driven from the measured capture). The
// offset-saving contracts (worker post-newline NotifyReplacement /
// NotifySentNewline) are the FIX-1 producers and stay untouched here.
// REQ-039 FIX-1: a sequence-wait failure no longer terminates the capture
// immediately. Electron/Chromium targets intermittently drop synthetic
// Ctrl+C chords (renderer-side commit never lands), so the full
// selection+copy cycle is re-run under the CopyChordRetryWarranted budget:
// all selection primitives are idempotent and each attempt re-baselines
// the sequence wait, so a late commit from an earlier chord reads as a
// confirmed copy, never stale text. The provably-empty EM selection (the
// REQ-034 F3-B paste-window geometry) is exempt (no retry, no latency).
// Returns empty when the copy could not be confirmed (never stale data).
// shift_enter_count (session 260913_0001, Reddit long-post fix): K = the
// hook-counted Shift+Enter depth of the CURRENT composition block, exactly
// the value the worker's F3 slice uses. It is consulted ONLY by the non-EM
// whole-capture slice-before-guard (SliceWholeCaptureToBlock): when the
// [0..caret) accumulation crosses the capture-size guard, the guard re-vets
// the last K+1 logical lines instead of aborting the whole capture. Default
// 0 keeps any caller without block context source-compatible (and behaves
// identically for sub-guard captures, where the slice never engages).
// capture_result (Phase B diagnostics, debug report 022121 §8-1): optional
// out-param reporting the SHAPE-ONLY verdict of the capture seam
// (EnterCaptureResult: ok / block_sliced / guard_abort / empty_tail /
// copy_chord_failed / empty_selection / editor_excluded) so the worker log
// can distinguish empty-capture causes. Never carries user content.
// provenance (S1 consolidation of the BUG-003 select_all_rescued out-param,
// session 260914_0001): optional out-param, reset by the seam to the default
// RescueProvenance (rescued=false, Origin::none) and set rescued=true with the
// originating site's Origin when the returned capture came from the BUG-002
// SelectAll rescue - a WHOLE-DOCUMENT span on the structured-contenteditable
// class (Origin::chord_rescue_009 = the /009 unconfirmed-chord rescue cycle;
// Origin::chord_rescue_010 = the /010 confirmed-but-empty-payload rescue
// cycle). The worker feeds provenance.rescued into EffectiveBlockSliceK so a
// paste-saturated K re-anchors the block slice to the document-end block
// instead of claiming the whole document as the translation block (see the
// EffectiveBlockSliceK contract above), and may print provenance.origin on
// the /043 //044 DIAG lines. Shape-only; never carries user content.
// out_raw_rescue_text (V10F FUP-04 Option C, session 261122_0002 P2-D):
// optional out-param, cleared at entry. The RETURNED capture still collapses to
// empty on the two over-guard rescue verdicts (EmptyTail / GuardAbort) exactly
// as before - no translation input changes - but a RESCUED capture additionally
// hands its raw captured payload out through this pointer. Rationale: on those
// two arms the live Ctrl+A whole-document selection is still in the target app,
// and the worker used to take the R5 "no selection" hold - a false notice for a
// capture that in fact held the whole document, while the paste-window arm
// could hand the Enter through over that LIVE selection (Enter replaces it).
// The worker consumes the reported payload with the BUG-005 identity paste
// before any send-through (RescueRawPayloadNeedsConsume, worker.hpp), so the
// selection can never be replaced by the handed-through Enter. Non-rescued
// captures never fill it (their empty verdicts keep the R5/036 behavior
// byte-identical), and non-empty captures never fill it either (the returned
// capture already carries the payload).
std::wstring CopySelectedText(HWND hwnd, int shift_enter_count = 0,
                              EnterCaptureResult* capture_result = nullptr,
                              RescueProvenance* provenance = nullptr,
                              std::wstring* out_raw_rescue_text = nullptr);

// V10F (L4-C, session 261122_0002 P2-D): capture ONLY the text the USER has
// selected - the explicit "translate my selection, in place" flow's seam.
// Unlike CopySelectedText this function performs NO selection primitive at all:
// no SelectAll (CategoryA), no EditCaretTracker EM_SETSEL, no
// SelectMessageBlock keyboard geometry, and no SelectAll rescue. It sends the
// plain Ctrl+C chord (through the shared CopyChordWithSettledRetry driver, so
// every attempt re-baselines the clipboard sequence - the REQ-R04 stale-read
// invariant) and reads the clipboard, leaving the user's selection live for the
// caller's PasteAndRestore overwrite.
//   * Editor/terminal exclusion: the same IsEnterTranslateExcludedApp gate as
//     CopySelectedText (/005). The injected Ctrl+C of this flow would be read
//     as SIGINT by a console (FUP-01) and an editor document is not ours to
//     translate; both refuse with EditorExcluded before any chord.
//   * Capture-size guard: the deliberate-selection equivalent of the Enter
//     path's V3 abuse defense. A selection over EnterCaptureWithinGuard is
//     refused with GuardAbort (a whole document is never shipped to the
//     engine), the same bound the Enter capture applies to whole captures.
//   * capture_result reports the shape-only verdict: Ok / EmptySelection (the
//     chord committed but the payload was empty - nothing selected),
//     CopyChordFailed (the chord never committed), EditorExcluded, GuardAbort.
//     Never carries user content.
// The capture-time focus control is recorded for the PasteAndRestore Input P1-4
// gate exactly like CopySelectedText does (same thread_local, same worker
// thread).
std::wstring CopyUserSelectionText(HWND hwnd,
                                   EnterCaptureResult* capture_result = nullptr);

// High-level pipeline helper:
// Sets translated text to clipboard, sends Ctrl+V, sleeps the minimal paste settle
// delay (kPasteSettleDelayMs, currently 120ms - see M1 note in win32_input.cpp),
// then restores the original clipboard as soon as the target app has read it.
// If expected_target is non-null, re-verifies the foreground window immediately before
// injecting Ctrl+V and aborts (returns false, no paste) when focus has shifted to a
// different window root. Prevents translated text leaking into the wrong application.
// Input P1-4 (fix-list F-03, review round 1): the abort condition is STRICTER than
// the legacy H1 root-owner tolerance above - the paste additionally refuses when
// the foreground resolves to a different GA_ROOT (owned popup/dialog) OR when the
// captured window thread's focus control drifted since capture (recorded by
// CopySelectedText on this same thread; see t_paste_capture_focus in win32_input.cpp).
// Both gates fail closed; an unavailable capture-time record degrades to the legacy
// behavior. The suppression shape is unchanged: no clipboard write, no Ctrl+V,
// returns false.
//
// F7 (session 260908_0002, log 문제2 clipboard_restored=0): when clipboard_restored
// is non-null it receives whether RestoreClipboard actually confirmed putting the
// ORIGINAL backup (text + extra formats) back before returning. A caller that
// disables its own scope-exit RAII restorer on paste success MUST gate that on this
// flag: disarming after a silently-failed restore leaves the translated text
// permanently on the user's clipboard (backup collected, then discarded).
bool PasteAndRestore(std::wstring_view text, const ClipboardBackup& backup,
                     HWND expected_target = nullptr, bool* clipboard_restored = nullptr);

// Pure foreground-equivalence check for injection gating (H1 wrong-window fix).
// - expected_target == nullptr  -> always true (no target captured; PasteAndRestore default)
// - current_foreground == nullptr -> false (cannot verify -> refuse to inject)
// - true when handles are equal OR share the same GA_ROOTOWNER (survives re-nested
//   child-window focus within the same top-level window).
bool IsSameWindowForInjection(HWND expected_target, HWND current_foreground);

// Sends synthetic Enter key event with modifier release and 35ms hold time.
// release_shift is accepted for call-site clarity (workers pass
// task.is_shift_enter) but intentionally unused: all modifiers are probed
// via GetAsyncKeyState and released unconditionally. Reserved for the
// Phase 5 editor-mode redesign (REQ-023 newline injection).
void SendEnterKey(bool release_shift = false);

// ---- REQ-R17 (audit §5 latent item 5): IME composition state probe ----
//
// True when the CURRENT foreground window has an active, non-empty IME
// composition (Korean jamo being assembled, Japanese conversion candidate
// open). ImmGetContext() SendMessage's the target window's thread, so this
// is WORKER-THREAD / UI-THREAD ONLY: calling it from a low-level hook would
// reintroduce the REQ-R06 LowLevelHooksTimeout stall class (the hook uses the
// O(1) local mirror in hook.hpp instead). Fails closed to false when there
// is no window / no IME / the query cannot tell. ExecuteTask consults it as
// the race-window backstop before touching the clipboard pipeline.
bool ForegroundImeComposing();

// ---- W1 (session 260910_0007) internal test seams --------------------------
//
// Not application API: headless verification hooks for the edit_caret state
// map's dead-entry purge (W1/A3 erase_if refactor). Declared here so
// run_tests.cpp can drive PurgeDeadEntriesLocked directly; the production
// callers keep their mutex-held internal use. Same discipline as the REQ-027
// pure seams above (test-only, documented, zero app call sites).
namespace edit_caret {

// Insert (or overwrite) one map entry under g_mutex. Test helper ONLY.
bool TestInsertEntry(HWND focus_hwnd, DWORD pid, DWORD offset);
// True when the exact composite key {focus_hwnd, pid} is present. Test only.
bool TestHasEntry(HWND focus_hwnd, DWORD pid);
// Lock g_mutex and run the production purge (std::erase_if path). Test only.
void TestPurgeDeadEntries();

} // namespace edit_caret

} // namespace emebalachat

