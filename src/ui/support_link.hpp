#pragma once

// 261205_0002 (designer heart-links) / fix round 1 R1-20: the ONE shared
// heart-support destination. Both heart surfaces (the About card's footer
// heart pill and the settings hub's footer heart button) open this exact URL
// through the validated ShellExecuteW external-link primitive, so a future
// URL change edits this single constant and cannot drift between the two
// surfaces. Universal factual data, never translated; the visible/accessible
// copy (StringId::SupportEmebalaLink) carries no donation wording.

namespace emebalachat::ui {

inline constexpr const wchar_t* kSupportLinkUrl =
    L"https://teamsunplaza.gumroad.com/l/emebala";

} // namespace emebalachat::ui
