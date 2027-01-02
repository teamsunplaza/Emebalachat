#pragma once

#include "config.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace emebalachat::config_detail {

inline constexpr std::string_view kOpenAiMigrationNameTemplate = "{h} / {m}";

std::string_view TrimAsciiSpaceView(std::string_view text);
std::string SanitizeUserLanguageField(std::string_view text);
std::string CapUserLanguageField(std::string_view text, std::size_t max_bytes);
std::string CleanUserLanguageField(std::string_view text, std::size_t max_bytes);
std::string CapOpenAiConfigField(std::string_view text, std::size_t max_bytes);
float ClampOpenAiTemperature(float value);
AppConfig& UnboundAppConfigFallback();
SystemPromptScopeState MakeSystemPromptScopeState(std::string_view override_token,
                                                  std::string_view text,
                                                  bool override_key_present,
                                                  bool text_key_present);

} // namespace emebalachat::config_detail
