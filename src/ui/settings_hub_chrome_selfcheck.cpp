// 261129_0200 fix-r2 (review R2-11): the chrome-header-only translation unit.
//
// The fix-list row asked for a chrome-header-only TU so the header's
// self-containment is a build property, not a test-suite claim. The header
// deliberately does NOT include the chrome helper header (the one that defines
// the High Contrast gate): it declares the seam itself, in the namespace the
// helper DEFINES it in. A TU that included both could therefore never detect a
// re-nested declaration - the helper's definition would satisfy the call sites
// regardless.
//
// This TU includes ONLY settings_hub_chrome.hpp and ODR-uses the declarations
// it depends on. If the seam ever returns to a header-local namespace (the
// pre-fix C7 defect) the qualified use below stops compiling here, in every
// build, without any test having to run. It defines no code of its own (the
// src/update_checker.cpp precedent: a header-only module's standalone
// syntax/ODR check), so the linker sees nothing new.
//
// NOTE: the chrome-foundation suite counts the production TUs that name the
// chrome helper header, which is a file-text scan - naming that file here would
// register this TU as a wiring site it is not. The comment above therefore
// describes the header without spelling its filename.

#include "settings_hub_chrome.hpp"

// 261227 3C: <type_traits> is the only addition to the include set - the
// header self-containment rule (source header only, never the chrome helper)
// is unchanged.
#include <type_traits>

namespace {

// The seam: declared by the header, defined in the chrome helper header's TU
// set. Taking its address binds this TU's declaration to that definition.
auto* const kHighContrastGate =
    &emebalachat::ui::chrome::ShouldUseSystemHighContrastColors;

// The paint dispatch and the install/remove mirror: the three entry points the
// header's own contract comments name. ODR-using them proves every dependent
// symbol resolves from this include set alone.
auto* const kPaintDispatch = &emebalachat::ui::hubchrome::HubChromePaintDispatch;
auto* const kInstallControl =
    &emebalachat::ui::hubchrome::InstallHubChromeControl;
auto* const kRemoveControl =
    &emebalachat::ui::hubchrome::RemoveHubChromeControl;

// The pure helper the layout gate drives, so a signature drift here breaks the
// build rather than a numeric expectation.
auto* const kRailCellGutter =
    &emebalachat::settings_hub::HubThemeRailChipGutter;

// 261227 3C: 3A's semantic banner kinds. The ordinals ARE the wire the root
// proc's WM_CTLCOLORSTATIC arm switches on - a reorder would silently hand the
// danger fill to a warning row, so the three semantic kinds stay pinned here,
// in every build.
static_assert(
    static_cast<int>(emebalachat::ui::hubchrome::HubBannerKind::kNone) == 0 &&
        static_cast<int>(emebalachat::ui::hubchrome::HubBannerKind::kDanger) == 1 &&
        static_cast<int>(emebalachat::ui::hubchrome::HubBannerKind::kWarning) == 2 &&
        static_cast<int>(emebalachat::ui::hubchrome::HubBannerKind::kReady) == 3,
    "261227 3C: HubBannerKind keeps kNone/kDanger/kWarning/kReady");

// 261227 3C: the banner brush provider (cached HBRUSH per kind, never a
// paint-time creation) and the control -> kind classifier the root proc calls.
auto* const kBannerBrush = &emebalachat::ui::hubchrome::HubChromeBannerBrush;
auto* const kBannerKindFor = &emebalachat::ui::hubchrome::HubChromeBannerKind;

// 261227 3C: 3A moved hub motion onto ONE root-owned AnimationScheduler. The
// controller member must stay that exact type: the 15 ms tick, the timer-id
// match and HandleMessage are the shared scheduler's contract, not a local
// copy's.
static_assert(
    std::is_same_v<
        decltype(emebalachat::ui::hubchrome::HubChromeMotionController::scheduler),
        emebalachat::ui::AnimationScheduler>,
    "261227 3C: the hub motion controller owns the shared AnimationScheduler");

// 261227 3C: the cached GDI set the paint procs borrow from - Acquire(palette,
// dpi) recreates only on a (DPI, theme key) move, Reset() on destroy/DPI/theme
// change. A signature drift here stops the build rather than letting a paint
// path quietly start creating GDI objects again.
auto const kAcquireResources =
    &emebalachat::ui::hubchrome::HubChromeResourceSet::Acquire;
auto const kResetResources =
    &emebalachat::ui::hubchrome::HubChromeResourceSet::Reset;
auto* const kResources = &emebalachat::ui::hubchrome::HubChromeResources;
auto* const kMotion = &emebalachat::ui::hubchrome::HubChromeMotion;

} // namespace
