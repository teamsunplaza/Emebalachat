#pragma once

#include <string>
#include <string_view>

#include "engine_host_protocol.hpp"
#include "engine_host_registry.hpp"

namespace emebalachat {

// 261206_0001 Wave 1A: Pure-Chat typed built-in model identity boundary.
// Lightweight, Win32-free, and llama-free so UI, tray, settings hub, and prompt
// editor layers share one authoritative status/stem/label contract without
// filename-prefix heuristics or welcome-fallback leakage.
enum class BuiltinModelIdentityStatus {
    kOfficialStemKnown,
    kFamilyOnly,
    kAbsent,
    kUnknown
};

struct BuiltinModelIdentity {
    BuiltinModelIdentityStatus status = BuiltinModelIdentityStatus::kUnknown;
    enginehost::BuiltinModelChoice choice = enginehost::BuiltinModelChoice::Absent;
    std::string official_stem; // non-empty ONLY when status == kOfficialStemKnown

    bool operator==(const BuiltinModelIdentity&) const = default;
};

BuiltinModelIdentity ResolveBuiltinModelIdentity();

BuiltinModelIdentity ResolveBuiltinModelIdentityFromInputs(
    bool dir_empty,
    engine_host_registry::LoadStatus load_status,
    std::string_view registry_file,
    bool canonical_exists,
    bool legacy_exists,
    bool io_error,
    bool family_only_signal);

std::wstring FormatBuiltinModelShortLabel(const BuiltinModelIdentity& id);

std::wstring FormatLocalEngineMenuLabel(std::wstring_view base_label,
                                          const BuiltinModelIdentity& id);

std::wstring FormatPromptModelLine(const BuiltinModelIdentity& id);

} // namespace emebalachat
