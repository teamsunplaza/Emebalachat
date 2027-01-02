#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace emebalachat::config_json {

std::string EscapeJsonString(std::string_view str);

class SimpleJsonReader {
public:
    explicit SimpleJsonReader(std::string_view src);

    bool ParseObject(std::vector<std::pair<std::string, std::string>>& out_pairs,
                     bool raw_values = false);

private:
    bool CaptureRawValue(std::string& out);
    void SkipWhitespace();
    bool ParseString(std::string& out);
    bool ParseBool(std::string& out);

    std::string_view src_;
    std::size_t pos_;
};

} // namespace emebalachat::config_json
