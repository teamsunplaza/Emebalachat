#include "config_json_codec.hpp"

#include "unicode_utils.hpp"

#include <cctype>
#include <cstdio>

namespace emebalachat::config_json {

// Fast JSON string escaping
std::string EscapeJsonString(std::string_view str) {
    std::string out;
    out.reserve(str.size() + 16);
    for (char c : str) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                    out += buf;
                } else {
                    out += c;
                }
                break;
        }
    }
    return out;
}

// Minimal robust JSON parser for key-value dictionary

SimpleJsonReader::SimpleJsonReader(std::string_view src) : src_(src), pos_(0) {}

bool SimpleJsonReader::ParseObject(std::vector<std::pair<std::string, std::string>>& out_pairs,
                 bool raw_values) {
    // REQ-051-1: Strip a leading UTF-8 BOM (EF BB BF) before the opening
    // brace. Windows editors (Notepad, PowerShell Set-Content/Out-File)
    // prepend a BOM when saving UTF-8 text; without this skip the parser
    // saw byte 0xEF instead of '{' and rejected — then the startup path
    // overwrote the user's config with defaults, resetting every setting.
    // The app itself never writes a BOM (SaveToFileLocked emits raw UTF-8),
    // but external edits must not brick the config.
    if (src_.size() >= 3 &&
        static_cast<unsigned char>(src_[0]) == 0xEF &&
        static_cast<unsigned char>(src_[1]) == 0xBB &&
        static_cast<unsigned char>(src_[2]) == 0xBF) {
        pos_ = 3;
    }
    SkipWhitespace();
    if (pos_ >= src_.size() || src_[pos_] != '{') return false;
    pos_++; // skip '{'

    while (pos_ < src_.size()) {
        SkipWhitespace();
        if (pos_ >= src_.size()) break;
        if (src_[pos_] == '}') {
            pos_++;
            return true;
        }

        // Parse key
        std::string key;
        if (!ParseString(key)) return false;

        SkipWhitespace();
        if (pos_ >= src_.size() || src_[pos_] != ':') return false;
        pos_++; // skip ':'

        SkipWhitespace();
        std::string value;
        if (pos_ >= src_.size()) return false;

        if (raw_values || key == "user_languages") {
            // 261116_0003 P9a fix PR9-04: the block's value is captured RAW
            // (its exact source bytes, never escape-decoded). The
            // forward-compat carrier re-emits these bytes verbatim on the
            // next save; decoding a string value and re-emitting it
            // unquoted was the sibling-key fabrication path.
            if (!CaptureRawValue(value)) return false;
        } else if (src_[pos_] == '\"') {
            if (!ParseString(value)) return false;
        } else if (src_[pos_] == 't' || src_[pos_] == 'f') {
            if (!ParseBool(value)) return false;
        } else if (src_[pos_] == '{' || src_[pos_] == '[') {
            // 261116_0003 P9a fix4 PR12-01: nested object/array value
            // (the "engine_host" block). Its raw text is captured by the
            // shared comment-aware CaptureRawValue below; the caller
            // re-parses that substring with a second SimpleJsonReader.
            // 261116_0003 P9a fix3 PR11-01: the capture goes through the
            // comment-aware CaptureRawValue below (the same scanner the
            // user_languages block uses). The former dedicated group scan
            // was comment-blind at the group level, so a "// }" note
            // inside an object/array value ended the scan early and the
            // remaining text bound as top-level sibling keys
            // (probe-proven: an object-typed user_languages_version or
            // engine_host value flipped cloud_fallback_enabled and
            // redirected openai.base_url, laundered by the next save).
            // The shared capture also enforces the PR10-03 separator
            // check for these values.
            if (!CaptureRawValue(value)) return false;
        } else {
            // Read raw primitive (number/null/etc) until comma or brace
            size_t start = pos_;
            while (pos_ < src_.size() && src_[pos_] != ',' && src_[pos_] != '}' && !std::isspace(static_cast<unsigned char>(src_[pos_]))) {
                pos_++;
            }
            value = std::string(src_.substr(start, pos_ - start));
        }

        out_pairs.emplace_back(std::move(key), std::move(value));

        SkipWhitespace();
        // 261116_0003 P9a fix3 PR11-03: a value must be followed by a
        // separator. The pre-fix loop consumed a comma only when present,
        // so a missing comma after a string/bool/primitive value
        // ("\"ui_language\": \"ko\" \"cloud_fallback_enabled\": true")
        // bound the next key as a sibling and laundered the edit on the
        // next save. Object/array values already fail closed inside
        // CaptureRawValue (PR10-03).
        if (pos_ >= src_.size()) return false; // unterminated object
        if (src_[pos_] == ',') {
            pos_++;
        } else if (src_[pos_] != '}') {
            return false; // no separator: fail closed, bind nothing
        }
    }
    return false;
}

// 261116_0003 P9a fix PR9-04: captures ONE value's raw source text,
// whatever its type (string, number, object, array), string-, bracket-,
// and comment-aware (PR9-08: a commented "}" must not end the scan early,
// matching the inner array scanner) so the terminating top-level ',' or
// '}' is found correctly. Returns false when the value never terminates
// (unbalanced brackets or an unterminated string), so a malformed block
// fails the whole parse like every other value routed through this
// shared capture (261116_0003 P9a fix4 PR12-01).
// 261116_0003 P9a fix2 PR10-03: the value's OWN syntactic end is located
// first (the closing quote of a string, the matching bracket of an
// object/array, or a primitive's delimiter) and the separator check runs
// against that end. The pre-fix scan ran to the next top-level ',' the
// document happened to contain, so a missing comma after the value
// ("[...] \"ui_language\": \"ko\"") re-entered string mode and absorbed the
// following keys into the value: the parse SUCCEEDED and the next save
// persisted the loss. A value not followed by ',' or '}' now fails the
// parse closed instead.
bool SimpleJsonReader::CaptureRawValue(std::string& out) {
    SkipWhitespace(); // leading trivia (comments included) is not the value
    const std::size_t start = pos_;
    if (pos_ >= src_.size()) {
        return false;
    }
    const char first = src_[pos_];
    if (first == '\"') {
        // String value: raw bytes through its closing quote (escapes kept).
        ++pos_;
        bool closed = false;
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == '\\') {
                if (pos_ + 1 >= src_.size()) {
                    return false; // truncated escape
                }
                pos_ += 2;
                continue;
            }
            ++pos_;
            if (c == '\"') {
                closed = true;
                break;
            }
        }
        if (!closed) {
            return false; // unterminated string: the document is malformed
        }
        out = std::string(src_.substr(start, pos_ - start));
        SkipWhitespace();
        if (pos_ >= src_.size() || (src_[pos_] != ',' && src_[pos_] != '}')) {
            return false;
        }
        return true;
    } else if (first == '{' || first == '[') {
        // Object/array value: balanced scan that stops just past the
        // matching close, so the enclosing object's '}' can never be
        // mistaken for the value's end.
        // 261116_0003 P9a fix3 PR11-02: the unmatched openers live on a
        // stack so a closer must match its OWN group. The former single
        // depth counter accepted a mismatched closer ("[1}", "[{\"a\":1]")
        // as the value's end. The top-level reader routes every
        // object/array value through this capture (PR11-01), so this
        // scan is also the outer group's strictness gate.
        std::vector<char> openers;
        bool in_string = false;
        bool in_line_comment = false;
        bool in_block_comment = false;
        bool closed = false;
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (in_line_comment) {
                if (c == '\n') {
                    in_line_comment = false;
                }
                ++pos_;
                continue;
            }
            if (in_block_comment) {
                if (c == '*' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '/') {
                    in_block_comment = false;
                    pos_ += 2;
                    continue;
                }
                ++pos_;
                continue;
            }
            if (in_string) {
                // 261116_0003 P9a fix4 PR12-05: the same pos+1 < size
                // bounds guard the sibling scanners below carry. A
                // trailing backslash now steps to end of input instead
                // of overshooting it; the final in_string check still
                // fails the value closed either way.
                if (c == '\\' && pos_ + 1 < src_.size()) {
                    pos_ += 2; // skip the escaped character
                    continue;
                }
                if (c == '\"') {
                    in_string = false;
                }
                ++pos_;
                continue;
            }
            if (c == '\"') {
                in_string = true;
            } else if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '/') {
                in_line_comment = true;
                pos_ += 2;
                continue;
            } else if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '*') {
                in_block_comment = true;
                pos_ += 2;
                continue;
            } else if (c == '{' || c == '[') {
                openers.push_back(c);
            } else if (c == '}' || c == ']') {
                if (openers.empty() ||
                    (openers.back() == '{' && c != '}') ||
                    (openers.back() == '[' && c != ']')) {
                    return false; // a closer with the wrong opener: malformed
                }
                openers.pop_back();
                if (openers.empty()) {
                    ++pos_;
                    closed = true;
                    break;
                }
            }
            ++pos_;
        }
        if (!closed || in_string || in_block_comment) {
            return false; // unterminated value: the document is malformed
        }
    } else {
        // Primitive (number/null/...): runs to its delimiter.
        while (pos_ < src_.size() && src_[pos_] != ',' && src_[pos_] != '}' &&
               !std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }
    // The captured raw text stays "value start through the enclosing
    // separator", the pre-fix shape: trivia between the value and the ','
    // or '}' is skipped by both consumers of this text (the block splitter
    // and the carrier's bracket scan), and keeping it lets the carrier
    // prove it trims a trailing note (PR10-04).
    SkipWhitespace();
    if (pos_ >= src_.size() || (src_[pos_] != ',' && src_[pos_] != '}')) {
        return false; // the value is not terminated by a separator
    }
    out = std::string(src_.substr(start, pos_ - start));
    return true;
}

void SimpleJsonReader::SkipWhitespace() {
    while (pos_ < src_.size()) {
        char c = src_[pos_];
        if (std::isspace(static_cast<unsigned char>(c))) {
            pos_++;
        } else if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '/') {
            // Line comment support
            pos_ += 2;
            while (pos_ < src_.size() && src_[pos_] != '\n') pos_++;
        } else if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '*') {
            // Backend P2-6 (v0.10.5 handoff section 4.4 item 10): block
            // comment support ("/* ... */") alongside the line comments.
            pos_ += 2;
            while (pos_ + 1 < src_.size() && !(src_[pos_] == '*' && src_[pos_ + 1] == '/')) {
                pos_++;
            }
            if (pos_ + 1 < src_.size()) {
                pos_ += 2; // consume the closing marker
            } else {
                pos_ = src_.size(); // unterminated block comment swallows the rest
            }
        } else {
            break;
        }
    }
}

bool SimpleJsonReader::ParseString(std::string& out) {
    SkipWhitespace();
    if (pos_ >= src_.size() || src_[pos_] != '\"') return false;
    pos_++; // skip opening quote
    out.clear();

    while (pos_ < src_.size()) {
        char c = src_[pos_++];
        if (c == '\"') {
            return true;
        }
        if (c == '\\') {
            if (pos_ >= src_.size()) return false;
            char esc = src_[pos_++];
            switch (esc) {
                case '\"': out += '\"'; break;
                case '\\': out += '\\'; break;
                case '/':  out += '/';  break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'u': {
                    // REF-3.5 (session 260910_0006 T4): the former inline
                    // read_hex4 + I2-surrogate-defense + UTF-8 encoder block
                    // (the reference implementation, behavior unchanged) now
                    // lives in unicode_utils::AppendJsonUnicodeEscape, shared
                    // with google_translate.cpp. The helper's contract is a
                    // line-for-line move of this case: false on truncated /
                    // non-hex input (propagated to string-parse failure
                    // exactly as before), lone surrogates -> U+FFFD, valid
                    // pairs -> astral code point, failed lookahead rolls
                    // pos_ back so the next escape re-parses normally.
                    if (!AppendJsonUnicodeEscape(out, src_, pos_)) return false;
                    break;
                }
                default:
                    out += esc;
                    break;
            }
        } else {
            out += c;
        }
    }
    return false;
}

bool SimpleJsonReader::ParseBool(std::string& out) {
    if (src_.substr(pos_, 4) == "true") {
        out = "true";
        pos_ += 4;
        return true;
    }
    if (src_.substr(pos_, 5) == "false") {
        out = "false";
        pos_ += 5;
        return true;
    }
    return false;
}

std::string_view src_;
size_t pos_;



} // namespace emebalachat::config_json
