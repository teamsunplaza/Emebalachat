#include "config.hpp"

#include "diag_logger.hpp" // R1-13: shape-only line when a malformed config is preserved
#include "engine_client_policy_sync.hpp" // 261231_P2 FIX-054: PathChainHasReparsePoint
#include "i18n.hpp"
#include "unicode_utils.hpp"
// 261116_0003 P9a (plan §3 D5): stage 1 of the user-language code ladder is the
// generated alias matrix's exact-match search (SearchLanguages/FoldLanguageAliasText).
#include "language_alias.hpp"
// 261116_0003 P9a (plan §3 D5/D6): the script vocabulary (kScriptMask* +
// ScriptMaskOfText/ScriptMaskForLanguageCode) is REUSED here rather than copied
// a third time. win32_input.hpp is STL+windows.h+smart_bypass only (no config
// dependency, no link dependency: smart_bypass/unicode_utils are already in
// Emebalachat_core), and its masks are the app's single script-bit definition
// that the ws2 suite pins against engine_core.
#include "win32_input.hpp"
// 261205_0002: the served built-in identity is shared with engine.cpp; this
// header is the existing Chat-side re-export and adds no llama dependency.
#include "engine_host_protocol.hpp"
// 261226_0001 Wave 4a Unit G: IsValidTelemetryUtcDate (header-inline so this
// TU still validates telemetry_last_sent_utc_date in EMEBALA_TELEMETRY=OFF
// builds, where the telemetry sources are excluded).
#include "telemetry_payload.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio> // 261116_0003 P9b-3: std::snprintf for the probe's ISO-8601 UTC stamp
#include <cstdlib> // 261205_0002 R3-06: std::abort for the closed-enum unreachable arm
#include <deque>  // 261116_0003 P9c-1a: the append-only filtered-view cache
#include <fstream>
#include <mutex>
#include <sstream>
#include <windows.h>
// REQ-029-B: SHGetKnownFolderPath(FOLDERID_LocalAppData) for the single-source
// config path. objbase.h for CoTaskMemFree (shell32/ole32 already linked in
// CMakeLists for Emebalachat_core).
#include <shlobj.h>
#include <objbase.h>

namespace emebalachat {

// 261226_0001 Wave 4a Unit G: the schema version the config consent state
// machine compares against. Byte-equal to telemetry::kTelemetrySchemaVersion
// (pinned by tests/telemetry_client_tests.inc); duplicated as a plain constant
// so this TU never calls a telemetry symbol in EMEBALA_TELEMETRY=OFF builds.
inline constexpr int kConfigTelemetrySchemaVersion = 1;
inline constexpr const char* kConfigTelemetryPolicyVersion =
    telemetry::kTelemetryPolicyVersion;
inline constexpr const char* kConfigTelemetrySchemaHash =
    telemetry::kTelemetrySchemaHash;

namespace {

// REF-3.1 (session 260910_0006 T2): the former file-local EqualsIgnoreCase
// (std::tolower(static_cast<unsigned char>(c)) idiom) is replaced at every
// call site below by the shared EqualsIgnoreCaseAscii<char> template in
// unicode_utils.hpp. Equivalent under this project's default "C" CRT locale
// (no setlocale call exists in src/): tolower mapped only 'A'-'Z' there,
// exactly the template's +32 fold; high bytes (>= 0x80, e.g. the UTF-8
// name_native values in the table below) pass through both unchanged and
// compare byte-for-byte.
// Complete 108-language table (AUTO + 107 translation targets; 261203_0001
// U7a: 90 -> 108 by appending the 18 MT3-specific/script-variant rows).
// bcp47 (P4 Batch B-2, design §3 B-2 note): canonical BCP-47 tag fed to
// DWrite CreateTextFormat(localeName) for script-appropriate font fallback
// (REQ-038/REQ-037 font lever, §2-Q5 verdict A). Language subtags per
// ISO 639-1 (fil = Filipino, he = Hebrew, my = Burmese, no = Norwegian);
// zh carries the explicit script region (zh-CN/zh-TW, mirroring the config
// code); YUE carries the STATIC "zh-HK" tag — the 261116_0003 alias probe
// recorded the GetLocaleInfoEx(L"yue") placeholder trap (success code with a
// placeholder name), so no runtime locale probe may ever feed this column.
// AUTO = "en" pivot. All 47 pre-P3 values verified accepted by DWrite on
// SDK 10.0.26100 (B-2 probe: tools_tmp_b2_dwrite_probe.cpp, probe_b2_run.log);
// the 43 P3 tranche tags are standard lowercase ISO-639 subtags of the same
// shape, covered by the B-2 ASCII-hygiene pin (TestReq038B2RegistryBcp47).
// 261203_0001 U7a adds standard ISO/BCP-47 tags, including explicit
// kk-Arab/mn-Mong script subtags and the MT3 zh-TR -> existing ZH-TW remap.
// NOTE: the UI-chrome counterpart is B-3's i18n LocaleMapping.bcp47_full
// (UiLocale-keyed); do not merge the two tables (two owners, two purposes).
//
// 261203_0001 U7a: the legacy kLangHyMt2 bit represents the built-in local
// model's maximum official 102-target set. The published MT3 card maps
// zh-TR to existing ZH-TW, nb to existing NO (Norwegian Bokmal), kk-Cyrl to
// existing KK, and mn-Cyrl to existing MN. Existing KK/MN are the Cyrillic
// variants; the appended KK-ARAB/MN-MONG preserve the publisher's Arabic Kazakh
// and Traditional Mongolian forms as distinct prompt targets.
// 261205_0002: the retained Hy-MT2 uses kHyMt2OfficialCodes below, not this
// maximum. The 46 promoted rows are the D4 list; only BS/TI/DZ/MAI/GOM remain
// cloud-only. BO has no Google bit. Of the 18 appended rows, NN, WAR, KK-ARAB and
// MN-MONG have no exact code in Google's published NMT table, so they carry
// local|OpenAi|UserGguf only. Every other appended code is Google-published.
// AUTO carries all four bits by design: it is a source-only marker.
// ROW ORDER IS CYCLE-PIN LOAD-BEARING (Ctrl+F9 and the unit tests pin the
// sequence): the 9 P2 rows stay AFTER "MY", the 43 P3 rows AFTER "YUE", and
// the 18 U7a rows AFTER "GOM" — never reorder.
constexpr std::uint32_t kMaskLocalAndCloud =
    kLangHyMt2 | kLangGoogle | kLangOpenAi | kLangUserGguf;
constexpr std::uint32_t kMaskCloudOnly = kLangGoogle | kLangOpenAi | kLangUserGguf;
const std::vector<LanguageInfo> kAllLanguages = {
    {"AUTO",  "Auto Detect",          "자동 감지",         "AUTO",  "en",       kMaskLocalAndCloud},
    {"EN",    "English",              "English",           "EN",    "en",       kMaskLocalAndCloud},
    {"KO",    "Korean",               "한국어",            "KO",    "ko",       kMaskLocalAndCloud},
    {"VI",    "Vietnamese",           "Tiếng Việt",        "VI",    "vi",       kMaskLocalAndCloud},
    {"ZH-CN", "Chinese Simplified",   "简体中文",          "ZH-CN", "zh-CN",    kMaskLocalAndCloud},
    {"ZH-TW", "Chinese Traditional",  "繁體中文",          "ZH-TW", "zh-TW",    kMaskLocalAndCloud},
    {"JA",    "Japanese",             "日本語",            "JA",    "ja",       kMaskLocalAndCloud},
    {"ES",    "Spanish",              "Español",           "ES",    "es",       kMaskLocalAndCloud},
    {"FR",    "French",               "Français",          "FR",    "fr",       kMaskLocalAndCloud},
    {"DE",    "German",               "Deutsch",           "DE",    "de",       kMaskLocalAndCloud},
    {"RU",    "Russian",              "Русский",           "RU",    "ru",       kMaskLocalAndCloud},
    {"TH",    "Thai",                 "ไทย",               "TH",    "th",       kMaskLocalAndCloud},
    {"AR",    "Arabic",               "العربية",           "AR",    "ar",       kMaskLocalAndCloud},
    {"PT",    "Portuguese",           "Português",         "PT",    "pt",       kMaskLocalAndCloud},
    {"IT",    "Italian",              "Italiano",          "IT",    "it",       kMaskLocalAndCloud},
    {"ID",    "Indonesian",           "Bahasa Indonesia",  "ID",    "id",       kMaskLocalAndCloud},
    {"MS",    "Malay",                "Bahasa Melayu",     "MS",    "ms",       kMaskLocalAndCloud},
    {"FIL",   "Filipino",             "Filipino",          "FIL",   "fil",      kMaskLocalAndCloud},
    {"KM",    "Khmer",                "ភាសាខ្មែរ",          "KM",    "km",       kMaskLocalAndCloud},
    {"LO",    "Lao",                  "ພາສາລາວ",          "LO",    "lo",       kMaskLocalAndCloud},
    {"HI",    "Hindi",                "हिन्दी",             "HI",    "hi",       kMaskLocalAndCloud},
    {"BN",    "Bengali",              "বাংলা",              "BN",    "bn",       kMaskLocalAndCloud},
    {"TR",    "Turkish",              "Türkçe",            "TR",    "tr",       kMaskLocalAndCloud},
    {"PL",    "Polish",               "Polski",            "PL",    "pl",       kMaskLocalAndCloud},
    {"NL",    "Dutch",                "Nederlands",        "NL",    "nl",       kMaskLocalAndCloud},
    {"UK",    "Ukrainian",            "Українська",        "UK",    "uk",       kMaskLocalAndCloud},
    {"FA",    "Persian",              "فارسی",             "FA",    "fa",       kMaskLocalAndCloud},
    {"UR",    "Urdu",                 "اردو",              "UR",    "ur",       kMaskLocalAndCloud},
    {"HE",    "Hebrew",               "עברית",             "HE",    "he",       kMaskLocalAndCloud},
    {"CS",    "Czech",                "Čeština",           "CS",    "cs",       kMaskLocalAndCloud},
    {"HU",    "Hungarian",            "Magyar",            "HU",    "hu",       kMaskLocalAndCloud},
    {"SV",    "Swedish",              "Svenska",           "SV",    "sv",       kMaskLocalAndCloud},
    {"EL",    "Greek",                "Ελληνικά",          "EL",    "el",       kMaskLocalAndCloud},
    {"RO",    "Romanian",             "Română",            "RO",    "ro",       kMaskLocalAndCloud},
    {"DA",    "Danish",               "Dansk",             "DA",    "da",       kMaskLocalAndCloud},
    {"FI",    "Finnish",              "Suomi",             "FI",    "fi",       kMaskLocalAndCloud},
    {"NO",    "Norwegian",            "Norsk",             "NO",    "no",       kMaskLocalAndCloud},
    {"MY",    "Burmese",              "မြန်မာစာ",          "MY",    "my",       kMaskLocalAndCloud},
    // 261116_0003 P2: the 9 Hy-MT2-official rows the app was missing
    // (research-report §2: "Hy-MT2-only"). Appended after MY — the row order
    // above is cycle-pin load-bearing. KK is KAZAKH (ISO 639-1 kk; ky =
    // Kyrgyz lands in P3 tranche A per plan D2 — the research report, the
    // architect reports and the Hy-MT2 card all agree; see the P2 coder
    // report). name_native values are authored in each language's own
    // script (R1-1 native-name-script agreement pin, the missing_script /
    // native_script_mismatch drift-guard block in run_tests.cpp; anchored
    // by check name, not bare line numbers - those drifted twice and the
    // previous citation :18540-18558 landed on the HasSuffixRepetition
    // block. 261116_0003 P2 fix round 2b); BO's native is བོད་ཡིག (the same
    // sample the ws2 grid pins); UG's is Arabic-script (RTL —
    // bidi_utils kRtlLanguageCodes).
    {"GU",    "Gujarati",             "ગુજરાતી",           "GU",    "gu",       kMaskLocalAndCloud},
    {"TE",    "Telugu",               "తెలుగు",            "TE",    "te",       kMaskLocalAndCloud},
    {"MR",    "Marathi",              "मराठी",              "MR",    "mr",       kMaskLocalAndCloud},
    {"TA",    "Tamil",                "தமிழ்",              "TA",    "ta",       kMaskLocalAndCloud},
    {"BO",    "Tibetan",              "བོད་ཡིག",            "BO",    "bo",       kLangHyMt2 | kLangOpenAi | kLangUserGguf},
    {"KK",    "Kazakh",               "Қазақ тілі",        "KK",    "kk",       kMaskLocalAndCloud},
    {"MN",    "Mongolian",            "Монгол",            "MN",    "mn",       kMaskLocalAndCloud},
    {"UG",    "Uyghur",               "ئۇيغۇرچە",          "UG",    "ug",       kMaskLocalAndCloud},
    {"YUE",   "Cantonese",            "廣東話",            "YUE",   "zh-HK",    kMaskLocalAndCloud},
    // 261116_0003 P3: tranche A+B, appended AFTER YUE (row order is cycle-pin
    // load-bearing). 261203_0001 U7a promotes 38 of these rows to the MT3
    // local set; BS/TI/DZ/MAI/GOM remain cloud-only. Order:
    // tranche A (26 Latin/Cyrillic reuses, D2 order) then tranche B (17: the
    // 8-script-bit languages then the reuse rows; SA/MAI/GOM = Sanskrit/
    // Maithili/Goan Konkani are the three Devanagari reuse additions, the
    // identity the engine's kLanguageScriptTable already staged). name_native
    // values are authored in each language's own script (R1-1 native-name-
    // script agreement pin). SR and UZ are dual-script rows (Cyrillic|Latin,
    // the JA Han|Kana precedent) — Serbian and Uzbek are written in both.
    // PS (پښتو) and SD (سنڌي) are Arabic-script and join kRtlLanguageCodes
    // (bidi_utils.cpp) in this unit — the UG precedent.
    // Tranche A — Latin/Cyrillic script reuse (26):
    {"BS",    "Bosnian",              "Bosanski",          "BS",    "bs",       kMaskCloudOnly},
    {"SR",    "Serbian",              "Српски",            "SR",    "sr",       kMaskLocalAndCloud},
    {"HR",    "Croatian",             "Hrvatski",          "HR",    "hr",       kMaskLocalAndCloud},
    {"SL",    "Slovenian",            "Slovenščina",       "SL",    "sl",       kMaskLocalAndCloud},
    {"SK",    "Slovak",               "Slovenčina",        "SK",    "sk",       kMaskLocalAndCloud},
    {"BG",    "Bulgarian",            "Български",         "BG",    "bg",       kMaskLocalAndCloud},
    {"LT",    "Lithuanian",           "Lietuvių",          "LT",    "lt",       kMaskLocalAndCloud},
    {"LV",    "Latvian",              "Latviešu",          "LV",    "lv",       kMaskLocalAndCloud},
    {"ET",    "Estonian",             "Eesti",             "ET",    "et",       kMaskLocalAndCloud},
    {"AF",    "Afrikaans",            "Afrikaans",         "AF",    "af",       kMaskLocalAndCloud},
    {"CA",    "Catalan",              "Català",            "CA",    "ca",       kMaskLocalAndCloud},
    {"IS",    "Icelandic",            "Íslenska",          "IS",    "is",       kMaskLocalAndCloud},
    {"SQ",    "Albanian",             "Shqip",             "SQ",    "sq",       kMaskLocalAndCloud},
    {"MK",    "Macedonian",           "Македонски",        "MK",    "mk",       kMaskLocalAndCloud},
    {"CY",    "Welsh",                "Cymraeg",           "CY",    "cy",       kMaskLocalAndCloud},
    {"GA",    "Irish",                "Gaeilge",           "GA",    "ga",       kMaskLocalAndCloud},
    {"EU",    "Basque",               "Euskara",           "EU",    "eu",       kMaskLocalAndCloud},
    {"GL",    "Galician",             "Galego",            "GL",    "gl",       kMaskLocalAndCloud},
    {"SW",    "Swahili",              "Kiswahili",         "SW",    "sw",       kMaskLocalAndCloud},
    {"HT",    "Haitian Creole",       "Kreyòl Ayisyen",    "HT",    "ht",       kMaskLocalAndCloud},
    {"UZ",    "Uzbek",                "Oʻzbekcha",         "UZ",    "uz",       kMaskLocalAndCloud},
    {"AZ",    "Azerbaijani",          "Azərbaycanca",      "AZ",    "az",       kMaskLocalAndCloud},
    {"BE",    "Belarusian",           "Беларуская",        "BE",    "be",       kMaskLocalAndCloud},
    {"KY",    "Kyrgyz",               "Кыргызча",          "KY",    "ky",       kMaskLocalAndCloud},
    {"TG",    "Tajik",                "Тоҷикӣ",            "TG",    "tg",       kMaskLocalAndCloud},
    {"EO",    "Esperanto",            "Esperanto",         "EO",    "eo",       kMaskLocalAndCloud},
    // Tranche B — 8 new script bits + reuse rows (17):
    {"HY",    "Armenian",             "Հայերեն",           "HY",    "hy",       kMaskLocalAndCloud},
    {"KA",    "Georgian",             "ქართული",           "KA",    "ka",       kMaskLocalAndCloud},
    {"SI",    "Sinhala",              "සිංහල",             "SI",    "si",       kMaskLocalAndCloud},
    {"ML",    "Malayalam",            "മലയാളം",            "ML",    "ml",       kMaskLocalAndCloud},
    {"KN",    "Kannada",              "ಕನ್ನಡ",             "KN",    "kn",       kMaskLocalAndCloud},
    {"PA",    "Punjabi",              "ਪੰਜਾਬੀ",             "PA",    "pa",       kMaskLocalAndCloud},
    {"OR",    "Odia",                 "ଓଡ଼ିଆ",             "OR",    "or",       kMaskLocalAndCloud},
    {"AM",    "Amharic",              "አማርኛ",             "AM",    "am",       kMaskLocalAndCloud},
    {"TI",    "Tigrinya",             "ትግርኛ",             "TI",    "ti",       kMaskCloudOnly},
    {"PS",    "Pashto",               "پښتو",              "PS",    "ps",       kMaskLocalAndCloud},
    {"SD",    "Sindhi",               "سنڌي",              "SD",    "sd",       kMaskLocalAndCloud},
    {"NE",    "Nepali",               "नेपाली",             "NE",    "ne",       kMaskLocalAndCloud},
    {"AS",    "Assamese",             "অসমীয়া",            "AS",    "as",       kMaskLocalAndCloud},
    {"DZ",    "Dzongkha",             "རྫོང་ཁ",             "DZ",    "dz",       kMaskCloudOnly},
    {"SA",    "Sanskrit",             "संस्कृतम्",          "SA",    "sa",       kMaskLocalAndCloud},
    {"MAI",   "Maithili",             "मैथिली",             "MAI",   "mai",      kMaskCloudOnly},
    {"GOM",   "Goan Konkani",         "कोंकणी",             "GOM",   "gom",      kMaskCloudOnly},
    // 261203_0001 U7a: MT3 additional rows, appended after GOM. The publisher
    // legacy mn label is Traditional Mongolian; newly supported mn-Cyrl maps
    // to existing MN (Cyrillic). NN/KK-ARAB/MN-MONG have no exact Google NMT
    // code and therefore carry no Google bit.
    {"NN",    "Norwegian Nynorsk",    "Nynorsk",           "NN",    "nn",       kLangHyMt2 | kLangOpenAi | kLangUserGguf},
    {"GD",    "Scottish Gaelic",      "Gàidhlig",          "GD",    "gd",       kMaskLocalAndCloud},
    {"LB",    "Luxembourgish",        "Lëtzebuergesch",    "LB",    "lb",       kMaskLocalAndCloud},
    {"MT",    "Maltese",              "Malti",             "MT",    "mt",       kMaskLocalAndCloud},
    {"YI",    "Yiddish",               "ייִדיש",             "YI",    "yi",       kMaskLocalAndCloud},
    {"TK",    "Turkmen",              "Türkmen",           "TK",    "tk",       kMaskLocalAndCloud},
    {"TT",    "Tatar",                "Татар",             "TT",    "tt",       kMaskLocalAndCloud},
    {"BA",    "Bashkir",              "Башҡорт",           "BA",    "ba",       kMaskLocalAndCloud},
    {"JV",    "Javanese",             "Basa Jawa",         "JV",    "jv",       kMaskLocalAndCloud},
    {"SU",    "Sundanese",            "Basa Sunda",        "SU",    "su",       kMaskLocalAndCloud},
    {"CEB",   "Cebuano",              "Binisaya",          "CEB",   "ceb",      kMaskLocalAndCloud},
    {"WAR",   "Waray",                "Winaray",           "WAR",   "war",      kLangHyMt2 | kLangOpenAi | kLangUserGguf},
    {"SO",    "Somali",               "Soomaali",          "SO",    "so",       kMaskLocalAndCloud},
    {"MG",    "Malagasy",             "Malagasy",          "MG",    "mg",       kMaskLocalAndCloud},
    {"KU",    "Kurdish",              "Kurdî",             "KU",    "ku",       kMaskLocalAndCloud},
    {"CKB",   "Central Kurdish",      "کوردیی ناوەندی",    "CKB",   "ckb",      kMaskLocalAndCloud},
    {"KK-ARAB", "Kazakh (Arabic)",     "قازاقشا",           "KK-ARAB", "kk-Arab", kLangHyMt2 | kLangOpenAi | kLangUserGguf},
    {"MN-MONG", "Mongolian (Traditional)", "ᠮᠣᠩᠭᠣᠯ",       "MN-MONG", "mn-Mong", kLangHyMt2 | kLangOpenAi | kLangUserGguf}
};

// 261205_0002: Hy-MT2's official 38-target table, in the pre-U7a registry order
// (261116_0003 P2/P3). This is a model capability, not a second menu filter:
// both GetLanguagesForEngine and LocalPairReliable ask the same predicate.
constexpr std::string_view kHyMt2OfficialCodes[] = {
    "EN", "KO", "VI", "ZH-CN", "ZH-TW", "JA", "ES", "FR", "DE", "RU",
    "TH", "AR", "PT", "IT", "ID", "MS", "FIL", "KM", "HI", "BN", "TR",
    "PL", "NL", "UK", "FA", "UR", "HE", "CS", "MY", "GU", "TE", "MR",
    "TA", "BO", "KK", "MN", "UG", "YUE"
};
static_assert(std::size(kHyMt2OfficialCodes) == 38);

// Target languages only (skipping AUTO)
std::vector<LanguageInfo> InitTargetLanguages() {
    std::vector<LanguageInfo> targets;
    targets.reserve(kAllLanguages.size() - 1);
    for (size_t i = 1; i < kAllLanguages.size(); ++i) {
        targets.push_back(kAllLanguages[i]);
    }
    return targets;
}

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
class SimpleJsonReader {
public:
    explicit SimpleJsonReader(std::string_view src) : src_(src), pos_(0) {}

    bool ParseObject(std::vector<std::pair<std::string, std::string>>& out_pairs,
                     bool raw_values = false) {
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

private:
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
    bool CaptureRawValue(std::string& out) {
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

    void SkipWhitespace() {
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

    bool ParseString(std::string& out) {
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

    bool ParseBool(std::string& out) {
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
};

// REQ-043: parse the nested "engine_host" object captured verbatim by the
// reader above. Existing-field convention applies: absent keys keep the
// current (default-initialized) values; a malformed block keeps ALL defaults;
// idle_exit_ms is validated as an integer — 0/negative restore the default
// policy, values above the 24h ceiling clamp, unparseable resets to default
// (the top_k clamp/reset precedent).
// REQ-060: worker_idle_ms follows the same shape — 0/negative restore the
// 90000 default policy, values below the 5 s floor clamp up, values above
// the 24h ceiling clamp down, unparseable resets to default. warmup is
// strict true-only (any non-"true" literal -> false, the enabled/spawn
// discipline).
void ParseEngineHostBlock(const std::string& raw, EngineHostConfig& out) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return; // malformed block: keep defaults
    }
    for (const auto& [k, v] : pairs) {
        if (k == "enabled") {
            out.enabled = (v == "true");
        } else if (k == "spawn") {
            out.spawn = (v == "true");
        } else if (k == "idle_exit_ms") {
            try {
                const long long ms = std::stoll(v);
                if (ms <= 0) {
                    out.idle_exit_ms = 600000; // 0 means "use the default policy"
                } else if (ms > 86400000LL) {
                    out.idle_exit_ms = 86400000; // 24 h ceiling
                } else {
                    out.idle_exit_ms = static_cast<int>(ms);
                }
            } catch (...) {
                out.idle_exit_ms = 600000; // unparseable -> default
            }
        } else if (k == "worker_idle_ms") {
            // REQ-060: translation-worker idle eviction budget.
            try {
                const long long ms = std::stoll(v);
                if (ms <= 0) {
                    out.worker_idle_ms = 90000; // 0 means "use the default policy"
                } else if (ms < 5000) {
                    out.worker_idle_ms = 5000; // 5 s floor
                } else if (ms > 86400000LL) {
                    out.worker_idle_ms = 86400000; // 24 h ceiling
                } else {
                    out.worker_idle_ms = static_cast<int>(ms);
                }
            } catch (...) {
                out.worker_idle_ms = 90000; // unparseable -> default
            }
        } else if (k == "warmup") {
            // REQ-060: strict true-only, same discipline as enabled/spawn.
            out.warmup = (v == "true");
        }
    }
}

// ---- 261122_0001 fix-A1 (R1-03): the OpenAI block/profile FIELD CAPS --------
//
// ApplyOpenAiConfigPair below is the shared parse choke point for BOTH the
// active "openai" block and every "openai_profiles" entry (the B-U1 contract:
// an entry body IS the block shape plus "name"), so capping here bounds every
// load-time copy of these fields at once. The caps sit far above any honest
// value (a base URL, a model id, a base64 DPAPI blob — real-world values are
// tens to low-hundreds of bytes) yet keep a hostile hand-edited config from
// feeding multi-MB strings x kMaxOpenAiProfiles into load-time copies and
// per-chunk request bodies (the R1-03 finding). Truncation (not drop) at a
// UTF-8 code-point boundary, the kMaxUserLanguage* cap precedent; honest
// configs never reach the caps, so no behavior changes for them.
constexpr std::size_t kMaxOpenAiBaseUrlConfigBytes = 2048;
constexpr std::size_t kMaxOpenAiModelConfigBytes = 512;
constexpr std::size_t kMaxOpenAiApiKeyDpapiConfigBytes = 16384;
// V10F-R1 F-17: the http_consent_origin scope ("host:port") is bounded like
// the other openai strings, so a hand-edited config cannot smuggle a
// multi-MB value that rides verbatim into every consent check + rewrite.
// 256 is far above any real host:port (DNS <= 253 + ":65535") yet bounded.
constexpr std::size_t kMaxOpenAiHttpConsentOriginConfigBytes = 256;

// Byte cap that never splits a UTF-8 code point (CapUserLanguageField's rule
// restated beside this choke point so this anonymous namespace stays
// independent of the P9a one defined further below).
std::string CapOpenAiConfigField(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t pos = 0;
    std::size_t last_boundary = 0;
    while (pos < text.size()) {
        std::size_t consumed = 1;
        language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        if (pos > max_bytes) {
            break;
        }
        last_boundary = pos;
    }
    return std::string(text.substr(0, last_boundary));
}

// 261122_0001 fix-A1 (R1-03): the integrity digest's only trustworthy wire
// shape — exactly 64 lowercase hex chars. Anything else (wrong length,
// uppercase, non-hex, empty) fails CLOSED: the digest is dropped TOGETHER
// with the key material it vouches for (see ApplyOpenAiConfigPair).
bool IsOpenAiSha256DigestWellFormed(std::string_view digest) {
    if (digest.size() != 64) {
        return false;
    }
    for (const char c : digest) {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex) {
            return false;
        }
    }
    return true;
}

// REQ-045 P4-3 (design §3b): applies ONE parsed key/value pair of the OpenAI
// block to `out`. Shared by ParseOpenAiBlock (the active "openai" block) and
// the 261122_0001 B-U1 profile-entry parser: an openai_profiles entry body IS
// the openai block shape plus "name", so the two parsers must agree on the
// exact field semantics (lenient absent-key posture, the reasoning_effort
// clamp, the 261122_0001 fix-A1 field caps + digest shape check) and this
// function is that single source of truth. 261128_0001: the opt-in
// temperature pair ("send_temperature"/"temperature") is deliberately NOT
// routed through here — it cannot live on the frozen OpenAiConfig shape, so
// ParseOpenAiTemperatureControls (active block) and ParseOpenAiProfileEntry
// (entries) handle it directly with the shared ClampOpenAiTemperature choke.
void ApplyOpenAiConfigPair(const std::string& k, const std::string& v, OpenAiConfig& out) {
    if (k == "base_url") {
        // 261122_0001 fix-A1 (R1-03): cap at the shared choke point.
        out.base_url = CapOpenAiConfigField(v, kMaxOpenAiBaseUrlConfigBytes);
    } else if (k == "model") {
        out.model = CapOpenAiConfigField(v, kMaxOpenAiModelConfigBytes);
    } else if (k == "api_key_dpapi") {
        out.api_key_dpapi = CapOpenAiConfigField(v, kMaxOpenAiApiKeyDpapiConfigBytes);
    } else if (k == "api_key_sha256") {
        // 261122_0001 fix-A1 (R1-03, fail-closed): the digest must be exactly
        // 64 lowercase hex chars; ANYTHING else means the pair is untrustworthy
        // and both key fields clear together (a half-pair is the refuse-
        // forever shape, REQ-050 b6f98da / REQ-051 pair atomicity — never
        // leave a blob whose integrity claim failed, and never a digest
        // vouching for a blob that is not there). Honest saves always write a
        // well-formed pair, so this only bites hand-edited files. A dpapi
        // value listed AFTER a malformed digest lands without a digest, the
        // same state omitting the digest key entirely already produces
        // (WithUnprotectedKey skips the check for an empty sha256), so no new
        // runtime capability is introduced.
        if (IsOpenAiSha256DigestWellFormed(v)) {
            out.api_key_sha256 = v;
        } else {
            out.api_key_sha256.clear();
            out.api_key_dpapi.clear();
        }
    } else if (k == "http_consent_given") {
        out.http_consent_given = (v == "true");
    } else if (k == "reasoning_effort") {
        // 261121_0001 U-H (contract C2): the reasoning effort sent to the
        // OpenAI-compatible endpoint. "" (absent key, empty value) means
        // "send no reasoning_effort at all" - the mandatory default,
        // because a non-reasoning model answers HTTP 400 to that key. Any
        // other value is kept, bounded by the clamp below: which efforts a
        // gateway accepts is only known from its own /v1/models metadata,
        // so a whitelist here could reject a value the server itself
        // advertised. The value is JSON-escaped on the write side, so it
        // can never break the file.
        //
        // G-2 (261121_0001 fix round 2, SEC-F02): clamp the READ to
        // kMaxOpenAiReasoningEffortConfigChars. Legitimate tokens are
        // <= 8 chars (none|minimal|low|medium|high|xhigh); the settings
        // combo caps its items at 32. A hand-edited (hostile) config.json
        // could otherwise carry a multi-MB value that rides verbatim into
        // EVERY per-chunk request body and every config rewrite. 64 is
        // far above any real token yet bounded, and the truncation (not
        // drop) keeps a long-but-real token usable in diagnosis.
        constexpr std::size_t kMaxOpenAiReasoningEffortConfigChars = 64;
        out.reasoning_effort = (v.size() <= kMaxOpenAiReasoningEffortConfigChars)
                                   ? v
                                   : v.substr(0, kMaxOpenAiReasoningEffortConfigChars);
    } else if (k == "explain_reasoning_effort") {
        // 261229_0002 Wave 5: the Explain leg's own effort, the SAME free
        // string + 64-char clamp as reasoning_effort (an explain-only override;
        // "" = follow the translate block's effort). The profile-entry parser
        // rides this choke point too, so a library entry carrying the key
        // populates the same field — it is ignored there (the explain run
        // reads the ACTIVE block only), exactly like reasoning_effort.
        constexpr std::size_t kMaxOpenAiReasoningEffortConfigChars = 64;
        out.explain_reasoning_effort =
            (v.size() <= kMaxOpenAiReasoningEffortConfigChars)
                ? v
                : v.substr(0, kMaxOpenAiReasoningEffortConfigChars);
    }
}

// REQ-045 P4-3 (design §3b): parse the nested "openai" object captured
// verbatim by the reader (same convention as ParseEngineHostBlock above).
// Absent keys keep the default-initialized values; a malformed block keeps
// ALL defaults. The key is stored DPAPI-protected (never cleartext); the
// digest is expected to be exactly 64 lowercase hex chars when present.
void ParseOpenAiBlock(const std::string& raw, OpenAiConfig& out) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return; // malformed block: keep defaults
    }
    for (const auto& [k, v] : pairs) {
        ApplyOpenAiConfigPair(k, v, out);
    }
}

// V10F-R1 F-17: reads the "http_consent_origin" key out of the raw nested
// "openai" block text. Kept OUT of ApplyOpenAiConfigPair on purpose: that
// choke point feeds BOTH the active block and the openai_profiles entry
// parser, and the consent scope is a property of the ACTIVE block only (a
// profile-library entry is a passive record; its boolean http_consent_given
// stays the legacy shape). Absent key or malformed block -> "" (the
// compile-time default). The value is capped at the shared UTF-8-safe
// boundary like the other openai strings.
std::string ParseOpenAiHttpConsentOrigin(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return {};
    }
    for (const auto& [k, v] : pairs) {
        if (k == "http_consent_origin") {
            return CapOpenAiConfigField(v, kMaxOpenAiHttpConsentOriginConfigBytes);
        }
    }
    return {};
}

// ---- 261128_0001 (v0.10.11): the OpenAI opt-in temperature pair ------------
//
// The pair lives OUTSIDE ApplyOpenAiConfigPair on purpose: that choke point
// writes into OpenAiConfig, which src/openai_compatible_client.hpp owns (the
// http_consent_origin file-boundary rule). The ACTIVE block reads the pair
// from the raw block text below (ParseOpenAiHttpConsentOrigin's posture);
// each openai_profiles entry reads the same two key names in
// ParseOpenAiProfileEntry (the entry body is the block shape plus "name", so
// both surfaces carry identical keys and semantics).

// Clamp contract, mirrored by SetOpenAiTemperature — the SetSamplingParams
// "verb clamp == load clamp" rule, so a verb-written value survives save/load
// unchanged: a FINITE value clamps into [0,2] (negative -> 0.0, above 2 ->
// 2.0); a NON-FINITE value (std::stof accepts quoted "nan"/"inf") and an
// unparseable token fall back to the compile-time default 0.2f. 0 stays
// meaningful (the endpoint's own greedy floor).
float ClampOpenAiTemperature(float value) {
    if (!std::isfinite(value)) {
        return 0.2f;
    }
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 2.0f) {
        return 2.0f;
    }
    return value;
}

// Text -> clamped float at the JSON choke point (the SEC-B posture): stof
// throws on junk -> default; "nan"/"inf" parse but are non-finite -> default.
float ParseOpenAiTemperatureText(const std::string& v) {
    try {
        return ClampOpenAiTemperature(std::stof(v));
    } catch (...) {
        return 0.2f;
    }
}

// Reads the pair out of the raw nested "openai" block text. Absent keys or a
// malformed block -> the compile-time defaults (false / 0.2f): a
// pre-261128_0001 config.json loads with the opt-in OFF, so no request bytes
// change until the user enables it (unknown block keys are ignored by
// construction — only the two names are matched).
// 261229_0002 Wave 5: the struct ALSO carries the Explain leg's own pair
// (explain_send_temperature / explain_temperature, same names + semantics as
// the translate pair; the effort sibling rides ApplyOpenAiConfigPair). Both
// pairs default OFF so a pre-Wave-5 file loads with the Explain body
// byte-identical to the translate block's defaults (the old leak of the
// translate pair into the explain leg ends only when the user opts in here).
struct OpenAiTemperatureControls {
    bool send_temperature = false;
    float temperature = 0.2f;
    bool explain_send_temperature = false;
    float explain_temperature = 0.2f;
};

OpenAiTemperatureControls ParseOpenAiTemperatureControls(const std::string& raw) {
    OpenAiTemperatureControls out;
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return out; // malformed block: keep defaults
    }
    for (const auto& [k, v] : pairs) {
        if (k == "send_temperature") {
            // Same tolerant-bool posture as http_consent_given: only the
            // exact string "true" reads as true.
            out.send_temperature = (v == "true");
        } else if (k == "temperature") {
            out.temperature = ParseOpenAiTemperatureText(v);
        } else if (k == "explain_send_temperature") {
            out.explain_send_temperature = (v == "true");
        } else if (k == "explain_temperature") {
            out.explain_temperature = ParseOpenAiTemperatureText(v);
        }
    }
    return out;
}

// ---- 261203_0001 SP-1 / SP1-05/06: the system-prompt scope parse choke ----
//
// Absent keys inherit. A lone payload keeps the legacy Custom/Empty reading.
// A PRESENT override must be "custom" or "builtin" (ASCII case-insensitive);
// empty, unknown, mistyped and over-cap inputs are Invalid. Invalid stops the
// inheritance chain and SaveToFile refuses, so a malformed revocation cannot
// become Custom and an oversized prompt cannot be silently shortened on disk.
SystemPromptScopeState MakeSystemPromptScopeState(std::string_view override_token,
                                                  std::string_view text,
                                                  bool override_key_present,
                                                  bool text_key_present) {
    SystemPromptScopeState state;
    state.touched = override_key_present || text_key_present;
    if (override_key_present) {
        if (EqualsIgnoreCaseAscii<char>(override_token, "custom")) {
            state.mode = text.empty() ? SystemPromptMode::Empty : SystemPromptMode::Custom;
            state.text = std::string(text);
        } else if (EqualsIgnoreCaseAscii<char>(override_token, "builtin")) {
            state.mode = SystemPromptMode::Builtin;
        } else {
            state.mode = SystemPromptMode::Invalid;
        }
    } else if (text_key_present) {
        state.mode = text.empty() ? SystemPromptMode::Inherit : SystemPromptMode::Custom;
        if (state.mode == SystemPromptMode::Custom) state.text = std::string(text);
    }
    if (((text_key_present || override_key_present) &&
         text.size() > kMaxSystemPromptConfigBytes) ||
        (override_key_present && override_token.size() > kMaxSystemPromptConfigBytes)) {
        state.mode = SystemPromptMode::Invalid;
        state.text.clear();
    }
    return state;
}

// ---- 261116_0003 P9c-1a: the OpenAI declared-language VIEW FILTER ----------
//
// One piece of process state, published by exactly two callers in this TU (the
// load path and AppConfig::SetOpenAiDeclaredLanguages) through
// PublishOpenAiDeclaredLanguages, and read by ONE authority:
// GetLanguagesForEngine. Every menu surface reaches the filter through that
// function (the tray's four language menus and the tooltip's two dropdowns
// through BuildLanguageMenuView, the search picker's pool directly, and the
// Ctrl+F9 cycle set through CycleTargetLanguage), so no surface can re-filter
// and the six surfaces plus the picker cannot drift.
//
// Threading: `mutex` guards the whole state. The FILTERED VIEWS are cached
// append-only in a deque and keyed by (generation, include_auto); a deque never
// invalidates references to its elements on push_back, so a caller that already
// holds a view reference (a menu built before a declaration change) keeps a
// valid row list for the process lifetime. Old generations are never freed on
// purpose: the alternative (replacing the cached vectors in place) would free a
// list some other thread may still be reading.
struct OpenAiDeclaredLanguageState {
    struct CachedView {
        std::uint64_t generation = 0;
        bool include_auto = false;
        std::vector<const LanguageInfo*> rows;
    };
    std::mutex mutex;
    std::uint64_t generation = 0;
    std::vector<std::string> codes; // canonical, registry order (publish sanitizes)
    std::deque<CachedView> views;   // append-only; see the threading note above
};

OpenAiDeclaredLanguageState& OpenAiDeclaredLanguageSnapshot() {
    static OpenAiDeclaredLanguageState state;
    return state;
}

bool IsOpenAiLanguageDeclaredLocked(const OpenAiDeclaredLanguageState& state,
                                    std::string_view code) {
    for (const std::string& declared : state.codes) {
        if (EqualsIgnoreCaseAscii<char>(declared, code)) {
            return true;
        }
    }
    return false;
}

// The single filter point. An EMPTY declaration returns `base` itself, so the
// pre-P9c behavior is not merely equivalent but pointer-identical. AUTO is
// always kept: it is a source-only marker, not a language the endpoint can be
// asked to serve, so a declaration never takes auto-detect out of a source menu.
const std::vector<const LanguageInfo*>& FilterOpenAiViewForDeclaration(
    const std::vector<const LanguageInfo*>& base, bool include_auto) {
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.codes.empty()) {
        return base; // NOT DECLARED: the full generous set, unchanged
    }
    for (auto it = state.views.rbegin(); it != state.views.rend(); ++it) {
        if (it->generation == state.generation && it->include_auto == include_auto) {
            return it->rows;
        }
    }
    OpenAiDeclaredLanguageState::CachedView view;
    view.generation = state.generation;
    view.include_auto = include_auto;
    view.rows.reserve(base.size());
    for (const LanguageInfo* row : base) {
        if (row == nullptr) {
            continue;
        }
        if (row->code == "AUTO" || IsOpenAiLanguageDeclaredLocked(state, row->code)) {
            view.rows.push_back(row);
        }
    }
    state.views.push_back(std::move(view));
    return state.views.back().rows;
}

// ---- 261205_0002: served built-in model language snapshot ------------------
//
// engine.cpp publishes the language capability derived from the shared
// ChooseServedBuiltinModel result and the typed built-in identity whenever it
// refreshes the active engine. Readers here never inspect model files, so
// menus/pickers stay cheap after publication. Unknown or Legacy selects the
// narrow 38-target view; every other combination selects the full 102-target
// view, so FamilyOnly follows its independently resolved choice and genuine
// Absent is not the only 102-target case.
struct BuiltinLanguageState {
    std::mutex mutex;
    BuiltinLanguageModel model = BuiltinLanguageModel::Mt3;
};

BuiltinLanguageState& BuiltinLanguageSnapshot() {
    static BuiltinLanguageState state;
    return state;
}

bool IsHyMt2OfficialCode(std::string_view code) {
    for (const std::string_view official : kHyMt2OfficialCodes) {
        if (EqualsIgnoreCaseAscii<char>(official, code)) return true;
    }
    return false;
}

} // namespace

void PublishBuiltinLanguageModel(BuiltinLanguageModel model) {
    BuiltinLanguageState& state = BuiltinLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.model = model;
}

BuiltinLanguageModel BuiltinLanguageModelSnapshot() {
    BuiltinLanguageState& state = BuiltinLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.model;
}

namespace {

// Skips JSON trivia (whitespace plus the // and /* */ comments this reader
// supports everywhere else), starting at `pos`.
std::size_t SkipDeclaredLanguagesTrivia(std::string_view text, std::size_t pos) {
    while (pos < text.size()) {
        const char c = text[pos];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++pos;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            pos += 2;
            while (pos < text.size() && text[pos] != '\n') {
                ++pos;
            }
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            pos += 2;
            while (pos + 1 < text.size() && !(text[pos] == '*' && text[pos + 1] == '/')) {
                ++pos;
            }
            pos = (pos + 1 < text.size()) ? pos + 2 : text.size();
        } else {
            break;
        }
    }
    return pos;
}

// Parses the raw captured value of "openai_declared_languages" - a JSON array
// of strings - into the RAW tokens the sanitizer then canonicalizes. Nothing is
// trusted: a non-array value, a non-string element, a truncated escape or an
// unterminated group stops the walk and the tokens collected so far are kept.
// A malformed declaration therefore reads as "not declared" (or as its valid
// prefix) instead of failing the whole load, the same lenient posture
// ParseOpenAiBlock takes with a malformed nested block. Never logs content.
std::vector<std::string> ParseOpenAiDeclaredLanguagesArray(std::string_view raw) {
    std::vector<std::string> tokens;
    std::size_t pos = SkipDeclaredLanguagesTrivia(raw, 0);
    if (pos >= raw.size() || raw[pos] != '[') {
        return tokens; // not an array: nothing declared
    }
    ++pos;
    bool needs_comma = false;
    while (true) {
        pos = SkipDeclaredLanguagesTrivia(raw, pos);
        if (pos >= raw.size()) {
            return tokens; // unterminated array
        }
        if (raw[pos] == ']') {
            return tokens;
        }
        if (needs_comma) {
            if (raw[pos] != ',') {
                return tokens; // missing separator: stop, keep the prefix
            }
            ++pos;
            pos = SkipDeclaredLanguagesTrivia(raw, pos);
            if (pos < raw.size() && raw[pos] == ']') {
                return tokens; // trailing comma
            }
        }
        if (pos >= raw.size() || raw[pos] != '\"') {
            return tokens; // non-string element
        }
        ++pos;
        std::string token;
        bool closed = false;
        while (pos < raw.size()) {
            const char c = raw[pos++];
            if (c == '\"') {
                closed = true;
                break;
            }
            if (c != '\\') {
                token += c;
                continue;
            }
            if (pos >= raw.size()) {
                return tokens; // truncated escape
            }
            const char esc = raw[pos++];
            switch (esc) {
                case '\"': token += '\"'; break;
                case '\\': token += '\\'; break;
                case '/': token += '/'; break;
                case 'b': token += '\b'; break;
                case 'f': token += '\f'; break;
                case 'n': token += '\n'; break;
                case 'r': token += '\r'; break;
                case 't': token += '\t'; break;
                case 'u': {
                    // Same escape decoder the object reader uses (lone
                    // surrogates -> U+FFFD, truncated/non-hex fails).
                    if (!AppendJsonUnicodeEscape(token, raw, pos)) {
                        return tokens;
                    }
                    break;
                }
                default: token += esc; break;
            }
        }
        if (!closed) {
            return tokens; // unterminated string
        }
        tokens.push_back(std::move(token));
        needs_comma = true;
    }
}

} // namespace

namespace {

// 261230 (vision trust): reads the "vision_trusted_models" key out of the raw
// nested "openai" block text (the ParseOpenAiHttpConsentOrigin posture: the
// ACTIVE block only, so a profile-library entry carrying the key is ignored).
// Absent key or malformed block -> empty list (no trust entries). The value is
// a JSON array of strings collected by the shared array walker; the normalizer
// applies the cap / trim / origin|model binding rules.
std::vector<std::string> ParseOpenAiVisionTrustedModels(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return {};
    }
    for (const auto& [k, v] : pairs) {
        if (k == "vision_trusted_models") {
            return NormalizeOpenAiVisionTrustedModels(
                ParseOpenAiDeclaredLanguagesArray(v));
        }
    }
    return {};
}

// 261231 FIX 2: reads the "explain_image_consent_once" bool out of the raw
// nested "openai" block text (the ParseOpenAiVisionTrustedModels posture: the
// ACTIVE block only). Absent/malformed -> false, so every pre-261231 config
// keeps asking for the first image consent.
bool ParseOpenAiExplainImageConsentOnce(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return false;
    }
    for (const auto& [k, v] : pairs) {
        if (k == "explain_image_consent_once") {
            // 261231 FIX 7: exact boolean literal only (the sibling
            // custom_prompt_to_engine_enabled discipline) - a hand-edited
            // "TRUE"/"True" string never grants the once status.
            return v == "true";
        }
    }
    return false;
}

// 261231 FIX 5: reads the "explain_image_consent_origin" string out of the
// raw nested "openai" block text (the ParseOpenAiVisionTrustedModels
// posture: the ACTIVE block only). Absent/malformed -> empty, so an origin
// that cannot be proven re-shows the card.
std::string ParseOpenAiExplainImageConsentOrigin(const std::string& raw) {
    SimpleJsonReader reader(raw);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        return {};
    }
    for (const auto& [k, v] : pairs) {
        if (k == "explain_image_consent_origin") {
            return v;
        }
    }
    return {};
}

} // namespace

// ---- 261203_0001 SP-1 (exported pure helpers + the shared pair parser) -----

SystemPromptMode SystemPromptModeFromToken(std::string_view token) {
    if (EqualsIgnoreCaseAscii<char>(token, "custom")) {
        return SystemPromptMode::Custom;
    }
    if (EqualsIgnoreCaseAscii<char>(token, "builtin")) {
        return SystemPromptMode::Builtin;
    }
    return SystemPromptMode::Inherit;
}

std::string SystemPromptModeToken(SystemPromptMode mode) {
    switch (mode) {
        case SystemPromptMode::Custom:
        case SystemPromptMode::Empty:
            // Empty is custom + "" on the wire: the override token alone
            // cannot express it, the payload does.
            return "custom";
        case SystemPromptMode::Builtin:
            return "builtin";
        case SystemPromptMode::Inherit:
        case SystemPromptMode::Invalid:
            break; // the key is omitted entirely; Invalid refuses saves
    }
    return {};
}

SystemPromptScopeState ParseSystemPromptPair(std::string_view raw_block) {
    if (raw_block.find_first_not_of(" \t\r\n") == std::string_view::npos) return {};
    SimpleJsonReader reader(raw_block);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        SystemPromptScopeState invalid;
        invalid.mode = SystemPromptMode::Invalid;
        invalid.touched = true;
        return invalid;
    }
    std::string text;
    std::string override_token;
    bool text_key_present = false;
    bool override_key_present = false;
    for (const auto& [k, v] : pairs) {
        if (k == "system_prompt") {
            text = v;
            text_key_present = true;
        } else if (k == "system_prompt_override") {
            override_token = v;
            override_key_present = true;
        }
    }
    return MakeSystemPromptScopeState(override_token, text,
                                      override_key_present, text_key_present);
}

SystemPromptScopeState ResolveOpenAiSystemPrompt(const SystemPromptScopeState& profile,
                                                 const SystemPromptScopeState& global,
                                                 const SystemPromptScopeState& common) {
    // Active-profile pair -> openai global pair -> common pair -> Inherit
    // (the caller then uses the engine's built-in prompt). The first non-
    // inherit scope wins verbatim; resolution is TOTAL — an all-inherit
    // chain returns Inherit, never a guess, so a malformed load cannot
    // fabricate a prompt.
    // Invalid is a real scope state, not absence: preserve it so callers refuse
    // the request instead of falling through to another scope's prompt.
    if (profile.mode != SystemPromptMode::Inherit) {
        return profile;
    }
    if (global.mode != SystemPromptMode::Inherit) {
        return global;
    }
    if (common.mode != SystemPromptMode::Inherit) {
        return common;
    }
    return {};
}

SystemPromptScopeState ResolveLocalSystemPrompt(const SystemPromptScopeState& scope,
                                                const SystemPromptScopeState& common) {
    // Local (built-in Hy-MT) and user-GGUF routes share one chain shape:
    // the route's own pair -> the common pair -> Inherit (no system message).
    if (scope.mode != SystemPromptMode::Inherit) {
        return scope;
    }
    if (common.mode != SystemPromptMode::Inherit) {
        return common;
    }
    return {};
}

const std::vector<LanguageInfo>& GetSupportedLanguages() {
    return kAllLanguages;
}

const std::vector<LanguageInfo>& GetTargetLanguages() {
    static const std::vector<LanguageInfo> kTargetLanguages = InitTargetLanguages();
    return kTargetLanguages;
}

// 261116_0003 P2 (plan §4): engine-filtered registry views. The eight base
// views (4 engines x with/without AUTO) are built ONCE from the immutable global
// registry and hold POINTERS at its rows (stable for the process lifetime —
// kAllLanguages is const after init, so no view can dangle). LanguageEngine::
// Auto resolves to the HyMt2 view: auto prefers local (plan §4 "Routing").
// 261205_0002: Legacy adds one append-only cached 38-target local view.
const std::vector<const LanguageInfo*>& GetLanguagesForEngine(LanguageEngine engine,
                                                              bool include_auto) {
    auto build = [](std::uint32_t bit, bool with_auto) {
        std::vector<const LanguageInfo*> out;
        out.reserve(kAllLanguages.size());
        for (const LanguageInfo& lang : kAllLanguages) {
            if ((lang.engine_mask & bit) == 0) {
                continue;
            }
            if (!with_auto && lang.code == "AUTO") {
                continue;
            }
            out.push_back(&lang);
        }
        return out;
    };
    static const std::vector<const LanguageInfo*> kHyMt2Auto = build(kLangHyMt2, true);
    static const std::vector<const LanguageInfo*> kHyMt2Targets = build(kLangHyMt2, false);
    static const std::vector<const LanguageInfo*> kHyMt2LegacyTargets = [] {
        std::vector<const LanguageInfo*> out;
        out.reserve(std::size(kHyMt2OfficialCodes));
        for (const LanguageInfo& lang : kAllLanguages) {
            if (IsHyMt2OfficialCode(lang.code)) out.push_back(&lang);
        }
        return out;
    }();
    static const std::vector<const LanguageInfo*> kGoogleAuto = build(kLangGoogle, true);
    static const std::vector<const LanguageInfo*> kGoogleTargets = build(kLangGoogle, false);
    static const std::vector<const LanguageInfo*> kOpenAiAuto = build(kLangOpenAi, true);
    static const std::vector<const LanguageInfo*> kOpenAiTargets = build(kLangOpenAi, false);
    static const std::vector<const LanguageInfo*> kUserGgufAuto = build(kLangUserGguf, true);
    static const std::vector<const LanguageInfo*> kUserGgufTargets = build(kLangUserGguf, false);
    switch (engine) {
        case LanguageEngine::HyMt2:
        case LanguageEngine::Auto: {
            if (emebalachat::BuiltinLanguageModelSnapshot() == BuiltinLanguageModel::Mt2) {
                if (!include_auto) return kHyMt2LegacyTargets;
                static const std::vector<const LanguageInfo*> kHyMt2LegacyAuto = [] {
                    std::vector<const LanguageInfo*> out;
                    out.reserve(kHyMt2LegacyTargets.size() + 1);
                    out.push_back(&kAllLanguages.front());
                    out.insert(out.end(), kHyMt2LegacyTargets.begin(), kHyMt2LegacyTargets.end());
                    return out;
                }();
                return kHyMt2LegacyAuto;
            }
            return include_auto ? kHyMt2Auto : kHyMt2Targets;
        }
        case LanguageEngine::Google:
            return include_auto ? kGoogleAuto : kGoogleTargets;
        case LanguageEngine::OpenAi:
            // 261116_0003 P9c-1a: the ONE place the declared-language set
            // filters a registry view. Every menu surface, the search picker's
            // pool and the Ctrl+F9 cycle set reach this function, so the
            // declaration is honoured once and cannot drift per surface. An
            // empty (absent) declaration returns the static base view itself,
            // i.e. the pre-P9c byte-for-byte behavior.
            return FilterOpenAiViewForDeclaration(include_auto ? kOpenAiAuto : kOpenAiTargets,
                                                  include_auto);
        case LanguageEngine::UserGguf:
            return include_auto ? kUserGgufAuto : kUserGgufTargets;
    }
    std::abort(); // unreachable: the enum is closed
}

const LanguageInfo* FindLanguageByCode(std::string_view code) {
    // 261203_0001 U7a: publisher/BCP-47 spellings resolve to the canonical
    // chat rows without conflating the explicit script-variant targets.
    if (EqualsIgnoreCaseAscii<char>(code, "zh-TR")) code = "ZH-TW";
    else if (EqualsIgnoreCaseAscii<char>(code, "nb")) code = "NO";
    else if (EqualsIgnoreCaseAscii<char>(code, "kk-Cyrl")) code = "KK";
    else if (EqualsIgnoreCaseAscii<char>(code, "mn-Cyrl")) code = "MN";
    else if (EqualsIgnoreCaseAscii<char>(code, "kk-Arab")) code = "KK-ARAB";
    else if (EqualsIgnoreCaseAscii<char>(code, "mn-Mong")) code = "MN-MONG";
    for (const auto& lang : kAllLanguages) {
        if (EqualsIgnoreCaseAscii<char>(lang.code, code)) {
            return &lang;
        }
    }
    return nullptr;
}

const LanguageInfo* FindLanguageByName(std::string_view name) {
    for (const auto& lang : kAllLanguages) {
        if (EqualsIgnoreCaseAscii<char>(lang.name_en, name) ||
            EqualsIgnoreCaseAscii<char>(lang.name_native, name)) {
            return &lang;
        }
    }
    return nullptr;
}

std::string NormalizeLanguageCode(std::string_view code_or_name) {
    if (const auto* by_code = FindLanguageByCode(code_or_name)) {
        return by_code->code;
    }
    if (const auto* by_name = FindLanguageByName(code_or_name)) {
        return by_name->code;
    }
    return "AUTO";
}

std::optional<std::string> ResolveEffectiveTarget(std::string_view detected_src,
                                                   std::string_view current_tgt,
                                                   bool user_explicit_target) {
    const std::string src_code = NormalizeLanguageCode(detected_src);
    const std::string tgt_code = NormalizeLanguageCode(current_tgt);
    if (tgt_code != src_code) {
        return std::nullopt;
    }
    // F2 (session 260908_0003, verify 220310 option (b)): a USER-EXPLICIT
    // target bypasses the pivot entirely. The ADR-A1-7 rank ladder exists to
    // stop stale AUTO defaults from producing a meaningless same-language
    // request (V6 KO->KO corruption); it must never overwrite a value the
    // user deliberately chose. Returning nullopt here means "keep the
    // original target" - the caller then runs the engine with src==tgt
    // (Google passthrough / local empty result), the exact semantics the
    // ADR-A1-7 rank-3 skip already established for EN-OS hosts.
    if (user_explicit_target) {
        return std::nullopt;
    }
    // ADR-A1-7 (session 260908_0002): language-neutral pivot. The former
    // `src_code == "EN" ? "Korean" : "English"` hardcoding privileged the
    // KO<->EN pair for every collision (a Vietnamese user dragging Vietnamese
    // text was always pivoted to English regardless of their OS language).
    // The neutral rule: (1) OS UI language when supported AND != src,
    // (2) English when src != EN, (3) no pivot (nullopt -> caller keeps the
    // original target). KO<->EN hosts keep their historical outcomes (KO OS +
    // KO src: step 1 skipped by sys==src, step 2 -> English == old behavior;
    // KO OS + EN src: step 1 -> Korean == old behavior). See ADR-A1-7
    // compatibility table; the only intended change is R7 (EN OS + EN src==tgt
    // now skips instead of pivoting to Korean).
    const std::string sys_code =
        NormalizeLanguageCode(I18n::GetSystemLanguageCode());
    if (!sys_code.empty() && sys_code != "AUTO" && sys_code != src_code) {
        if (const LanguageInfo* info = FindLanguageByCode(sys_code)) {
            return std::string(info->name_en); // 1st: OS language (!= src)
        }
    }
    if (src_code != "EN") {
        return std::string("English"); // 2nd: EN fallback (reliable pair side)
    }
    return std::nullopt; // 3rd: no meaningful alternative -> keep original tgt
}

// F3 (session 260908_0002, ADR-A1-2): single source-decision rule for the
// drag-family entry points. See config.hpp for the contract.
// NormalizeLanguageCode maps "Auto Detect"/"AUTO"/any unresolvable token to
// "AUTO", so a blank or garbage persisted value safely degrades to the
// caller's fallback instead of feeding the engine a meaningless source string.
std::string ResolveEffectiveSource(std::string_view persisted_src,
                                   std::string_view detected_or_fallback) {
    if (NormalizeLanguageCode(persisted_src) != "AUTO") {
        return std::string(persisted_src); // user-pinned: detection is ignored
    }
    return std::string(detected_or_fallback); // AUTO: explicit detected source
}

// 261108_0002 (WS3, v0.10.6): back-translation source ladder. See config.hpp
// for the contract; the four tiers are the same precedence the rest of the
// language surface uses (pinned source -> detection -> OS language -> the
// ADR-A1-7 neutral pivot), each one skipping the forward target so the card
// never asks for a src==tgt round trip.
std::string ResolveBackTranslationTarget(std::string_view type_source_language,
                                         std::string_view detected_source_language,
                                         std::string_view forward_target_language,
                                         std::string_view system_language_code) {
    const std::string fwd_tgt = NormalizeLanguageCode(forward_target_language);

    // Returns the name_en of `candidate` when it is a CONCRETE language that
    // differs from the forward target, else an empty string (tier skipped).
    // NormalizeLanguageCode maps "", "Auto Detect", "AUTO" and every
    // unresolvable token to "AUTO", so one test covers both the concrete-ness
    // and the case-insensitivity requirements.
    const auto concrete_other = [&fwd_tgt](std::string_view candidate) -> std::string {
        const std::string code = NormalizeLanguageCode(candidate);
        if (code == "AUTO" || code == fwd_tgt) {
            return {};
        }
        const LanguageInfo* info = FindLanguageByCode(code);
        return info ? info->name_en : std::string();
    };

    // 1. The user's PINNED typing source is ground truth (F3/ADR-A1-2).
    if (std::string tier = concrete_other(type_source_language); !tier.empty()) {
        return tier;
    }
    // 2. Per-request detection, while the pinned source is AUTO.
    if (std::string tier = concrete_other(detected_source_language); !tier.empty()) {
        return tier;
    }
    // 3. OS UI language (the ADR-A1-7 rank-1 pivot input).
    if (std::string tier = concrete_other(system_language_code); !tier.empty()) {
        return tier;
    }
    // 4. Everything AUTO: the ADR-A1-7 neutral pivot, the fallback the spec
    //    names. ResolveEffectiveTarget("Auto Detect", fwd, false) canonicalizes
    //    the source to AUTO, so tier 3 already consumed its rank-1 outcome
    //    (the OS language, when concrete and != fwd). What remains is its
    //    rank-2/3 tail, replayed here so the ladder has a defined last rung:
    //      * rank 2 - English, when the forward target is not English
    //        (the ADR-A1-7 neutral pivot VALUE is unchanged; the routing
    //        behind it is mask-driven since 261116_0003 P2: EN carries
    //        kLangHyMt2, so an official source still pivots to a locally
    //        servable language, while a cloud-only source is routed by
    //        LocalPairReliable's D7 engine_mask);
    //      * rank 3 - nullopt (forward target IS English and the OS language
    //        is English/unknown). The user already reads that language, so the
    //        forward target itself is the honest answer: the card then shows
    //        the same text, an explicit "nothing to verify" signal instead of
    //        a wrong-language card. Returning nullopt's meaning here is why
    //        this branch answers with the forward target rather than "".
    if (fwd_tgt != "EN") {
        return std::string("English");
    }
    if (const LanguageInfo* info = FindLanguageByCode(fwd_tgt)) {
        return info->name_en;
    }
    return std::string("English"); // unreachable for a registered target
}

// Phase 3 (REQ-007, plan §1.4/§2.6): drag-context default target. Queries the
// OS system language, canonicalizes it, and maps:
//   * unsupported/unknown OS language (NormalizeLanguageCode -> "AUTO") =>
//     "English" (plan §2.6: reasonable default when "system language" is
//     impossible);
//   * any supported OS language => its canonical name_en, 1:1 with NO
//     EN->KO pivot (the 2026-09-08 decisions.md APPROVED OVERRIDE superseded
//     the REQ-007 §2.6 pivot; translation-time src==tgt handling is the
//     ADR-A1-7 / ResolveEffectiveTarget layer, NOT this default).
// Pure: no config mutation, no Win32 message traffic, safe from any thread.
// 261123_0001 (Bug B): the OS language comes from I18n::DetectSystemLocale()
// + I18n::LocaleToString(), which query Win32 directly and do NOT depend on
// I18n::Initialize state. The former source I18n::GetSystemLanguageCode() ==
// GetLocaleCode() reads the APP UI LOCALE, whose static default is English
// (i18n.cpp s_current_locale); and wWinMain calls config.LoadFromFile()
// BEFORE I18n::Initialize, so every fresh-create seeding read the English
// placeholder and persisted "English" on every OS. DetectSystemLocale never
// returns UiLocale::Auto (its own explicit fallback is English), so
// LocaleToString's output domain equals GetLocaleCode's and the downstream
// mapping is byte-identical.
std::string ResolveDragDefaultTarget() {
    const std::string sys_code =
        NormalizeLanguageCode(I18n::LocaleToString(I18n::DetectSystemLocale()));
    const LanguageInfo* info = FindLanguageByCode(sys_code);
    if (!info || info->code == "AUTO") {
        return "English"; // unsupported/unknown OS language
    }
    return info->name_en;
}

// Phase 4 (REQ-020, plan §1.4): the four system-default language values, as a
// pure function of the OS locale. Reuses ResolveDragDefaultTarget (Phase 3
// §2.1: the drag default lives in exactly one place) plus the fixed defaults
// of REQ-006/015/016. The About-window reset coordinator (main.cpp, Batch 3)
// rewrites the config fields with this result; the reset NEVER deletes keys
// (Phase 3 §2.3 contract: ToJsonStringLocked always writes the four keys, so
// a reset must be a re-record, not an erase).
SystemDefaultLanguages ComputeSystemDefaultLanguages() {
    SystemDefaultLanguages defs;
    defs.drag_source = "Auto Detect";            // REQ-006
    defs.drag_target = ResolveDragDefaultTarget(); // REQ-007 (OS lang)
    defs.type_source = "Auto Detect";            // REQ-015
    defs.type_target = "English";                // REQ-016
    return defs;
}

namespace {
// 261116_0003 P2: the shared Ctrl+F9 cycle step over an arbitrary registry
// view (pointer-stable rows). Matching precedence and the not-found restart
// are exactly the historical single-argument semantics.
std::string CycleTargetInView(std::string_view current_code_or_name,
                              const std::vector<const LanguageInfo*>& view) {
    if (view.empty()) {
        return {}; // unreachable for every live view (>= 38 targets)
    }
    size_t current_idx = 0;
    bool found = false;

    for (size_t i = 0; i < view.size(); ++i) {
        if (EqualsIgnoreCaseAscii<char>(view[i]->code, current_code_or_name) ||
            EqualsIgnoreCaseAscii<char>(view[i]->name_en, current_code_or_name) ||
            EqualsIgnoreCaseAscii<char>(view[i]->name_native, current_code_or_name)) {
            current_idx = i;
            found = true;
            break;
        }
    }

    size_t next_idx = found ? ((current_idx + 1) % view.size()) : 0;
    // Prefer returning English name for configuration and display consistency
    return view[next_idx]->name_en;
}

// 261116_0003 P2: the full-registry target view (kAllLanguages minus AUTO),
// in table order — the single-argument cycle form keeps cycling THIS list.
const std::vector<const LanguageInfo*>& AllTargetView() {
    static const std::vector<const LanguageInfo*> kAllTargets = [] {
        std::vector<const LanguageInfo*> out;
        out.reserve(kAllLanguages.size() - 1);
        for (size_t i = 1; i < kAllLanguages.size(); ++i) {
            out.push_back(&kAllLanguages[i]);
        }
        return out;
    }();
    return kAllTargets;
}
} // namespace

std::string CycleTargetLanguage(std::string_view current_code_or_name) {
    return CycleTargetInView(current_code_or_name, AllTargetView());
}

// 261116_0003 P2 (plan §4 "Routing"): engine-filtered cycle — the cycle set
// is the given engine's registry view (same matching/wrapping semantics as
// the single-argument form).
// 261116_0003 P2 fix round 2 (PR2-02 item 12, k3d1agent P3-1): DEFERRED to P6.
// 261116_0003 P8b: the deferral is CLOSED. Both Ctrl+F9 call sites now use
// this 2-arg overload: src/main.cpp's ApplyLanguageChange cycle_target branch
// and src/hook.cpp's KeyboardHook::CycleTargetLanguage unwired fallback, each
// deriving the active engine with the tray-menu idiom
// TrayLanguageEngineFor(TrayPreferredEngineIndex(snap.engine_type)) recorded
// on the config.hpp declaration. The hotkey therefore cycles exactly the view
// the language menus render. Pinned headlessly by TestP8bCtrlF9CycleWiring.
std::string CycleTargetLanguage(std::string_view current_code_or_name,
                                LanguageEngine engine) {
    return CycleTargetInView(current_code_or_name,
                             GetLanguagesForEngine(engine, false));
}

// ---- R6 Phase 1 (B3): pure language-sync planner (architect plan §2.4/§2.5) ----
namespace {
// Resolve a language token exactly the way the config layer already does for
// CycleTargetLanguage: canonical code first (case-insensitive), then English
// or native name. nullptr when the token matches nothing.
const LanguageInfo* ResolveLanguageInfo(std::string_view token) {
    if (const auto* by_code = FindLanguageByCode(token)) {
        return by_code;
    }
    return FindLanguageByName(token);
}
} // namespace

// Phase 3 (plan §2.4/§3-Batch1): the context overload resolves a PAIR and is
// deliberately context-AGNOSTIC - the planner output drives whichever pair the
// coordinator persists, and surface_updates filtering per context happens in
// src/main.cpp ApplyLanguageSync coordinator (Batch 2). The pre-Phase-3
// 4-argument form is an inline wrapper in config.hpp delegating to Type, so
// existing callers (main.cpp, TestB3LanguageSync) keep identical behavior.
//
// 261116_0003 P9a: the planner body moved into the anonymous-namespace Impl so
// the registry-only overloads (nullptr) and the user-language-aware overload
// share ONE rule set. nullptr means "no user languages", which is exactly the
// pre-P9a behavior - the allowance cannot leak into an existing caller.
namespace {

// One planner token -> its canonical stored form, or an empty string when the
// token resolves to nothing this config may persist. Registry first (so AUTO
// and every registry spelling keep their meaning), then the registered user
// languages (P9a allowance, scoped to the passed vector).
std::string CanonicalPlannerToken(std::string_view token,
                                  const std::vector<UserLanguage>* user_languages) {
    if (const LanguageInfo* info = ResolveLanguageInfo(token)) {
        return info->name_en;
    }
    if (user_languages != nullptr) {
        if (const UserLanguage* user = FindUserLanguage(*user_languages, token)) {
            return UserLanguageStoredName(*user);
        }
    }
    return {};
}

LanguageSyncPlan PlanLanguageSyncImpl(LanguageContext /*ctx*/,
                                      std::string_view cur_source,
                                      std::string_view cur_target,
                                      std::string_view new_source,
                                      std::string_view new_target,
                                      const std::vector<UserLanguage>* user_languages) {
    LanguageSyncPlan plan; // valid=false, changed=false, no surfaces

    // Canonicalize the CURRENT pair. An unresolvable persisted value (e.g. a
    // hand-edited garbage config) is carried through RAW instead of poisoning
    // the whole mutation - the surfaces normalize for display via
    // NormalizeLanguageCode() anyway, and a later valid write self-heals it.
    // P9a: a persisted USER-language pin canonicalizes through the same lookup,
    // so a no-op mutation on it reports changed=false and never churns disk.
    const std::string canonical_src = CanonicalPlannerToken(cur_source, user_languages);
    const std::string canonical_tgt = CanonicalPlannerToken(cur_target, user_languages);
    std::string canon_src = canonical_src.empty() ? std::string(cur_source) : canonical_src;
    std::string canon_tgt = canonical_tgt.empty() ? std::string(cur_target) : canonical_tgt;

    // Empty request = keep the (canonicalized) current value. A non-empty
    // request MUST resolve: all-or-nothing, so a half-applied swap or a typo'd
    // menu name can never leave config and views disagreeing (INV-1 guard).
    // On refusal the CURRENT pair is echoed back untouched (valid=false tells
    // the coordinator to persist nothing and refresh nothing).
    if (!new_source.empty()) {
        const std::string requested = CanonicalPlannerToken(new_source, user_languages);
        if (requested.empty()) {
            plan.source_language = std::string(cur_source);
            plan.target_language = std::string(cur_target);
            return plan; // invalid: persist nothing, refresh nothing
        }
        canon_src = requested; // source accepts AUTO ("Auto Detect")
    }
    if (!new_target.empty()) {
        const std::string requested = CanonicalPlannerToken(new_target, user_languages);
        if (requested.empty() || requested == "Auto Detect") {
            // AUTO is never a translation TARGET (the tooltip/tray menus only
            // offer GetTargetLanguages()); refuse instead of storing a no-op.
            // The registry lookup runs FIRST, so a user entry spelled like the
            // AUTO row cannot smuggle a target through.
            plan.source_language = std::string(cur_source);
            plan.target_language = std::string(cur_target);
            return plan;
        }
        canon_tgt = requested;
    }

    plan.source_language = std::move(canon_src);
    plan.target_language = std::move(canon_tgt);
    plan.valid = true;
    // changed compares the canonical result against the RAW persisted strings,
    // so a persisted "EN"/"korean"-style value is rewritten into the canonical
    // name_en form the rest of the app stores (CycleTargetLanguage precedent).
    plan.changed = (plan.source_language != std::string(cur_source) ||
                    plan.target_language != std::string(cur_target));
    // Every valid mutation refreshes all three views (plan §2.4): the tooltip
    // seam itself no-ops when hidden, so listing it unconditionally is safe
    // and keeps the sync path single (no caller-side branching to drift).
    plan.surface_updates = { LanguageSurface::Badge, LanguageSurface::Tray,
                             LanguageSurface::Tooltip };
    return plan;
}

} // namespace

LanguageSyncPlan PlanLanguageSync(LanguageContext ctx,
                                  std::string_view cur_source,
                                  std::string_view cur_target,
                                  std::string_view new_source,
                                  std::string_view new_target) {
    return PlanLanguageSyncImpl(ctx, cur_source, cur_target, new_source, new_target, nullptr);
}

LanguageSyncPlan PlanLanguageSync(LanguageContext ctx,
                                  std::string_view cur_source,
                                  std::string_view cur_target,
                                  std::string_view new_source,
                                  std::string_view new_target,
                                  const std::vector<UserLanguage>& user_languages) {
    return PlanLanguageSyncImpl(ctx, cur_source, cur_target, new_source, new_target,
                                &user_languages);
}

// 261209_0001 U5: F2 pinning follows actual planned target changes, not the
// mere presence of a target request. Startup/reset paths use SetDragLanguages
// and SetDragTargetPinned directly, so they do not pass through this predicate.
bool ShouldPinDragTarget(bool is_drag, bool plan_valid, bool target_requested,
                         std::string_view current_target,
                         std::string_view planned_target) {
    return is_drag && plan_valid && target_requested && planned_target != current_target;
}

namespace {
bool IsChineseLanguage(std::string_view lang) {
    if (EqualsIgnoreCaseAscii<char>(lang, "ZH") ||
        EqualsIgnoreCaseAscii<char>(lang, "ZH-CN") ||
        EqualsIgnoreCaseAscii<char>(lang, "ZH-TW")) {
        return true;
    }
    std::string lower;
    lower.reserve(lang.size());
    for (char c : lang) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower.find("chinese") != std::string::npos || lower.rfind("zh", 0) == 0) {
        return true;
    }
    if (lang.find("中文") != std::string_view::npos) {
        return true;
    }
    return false;
}

// R6 Phase 4 (B2, architect plan §4.1 item 1) + Task 1 (session 260910_0004):
// resolve a language token (ISO code / English name / native name) to its
// registry entry. BuildPrompt picks the name FORM per instruction template:
// the Chinese branch keeps name_native (B2-H1: an English name inside the
// localized 将以下… instruction is out-of-distribution and degraded non-EN
// targets), while the English branch injects name_en (native names there were
// code-switching: "into 한국어" / "into Deutsch", which degraded the small
// local model's translation quality). Returns nullptr for unresolvable tokens
// with an empty out_code so historical prompts (e.g. the bare word "Chinese")
// stay byte-identical via raw injection.
const LanguageInfo* ResolvePromptLanguage(std::string_view token, std::string& out_code) {
    if (const auto* info = FindLanguageByCode(token)) {
        out_code = info->code;
        return info;
    }
    if (const auto* info = FindLanguageByName(token)) {
        out_code = info->code;
        return info;
    }
    out_code.clear();
    return nullptr;
}
} // namespace

// 261231_P2 FIX-038 (test seam): the single-pass placeholder scan with the
// two replacement VALUES injected directly, so the suite can pin the
// adversarial case (a replacement value whose text contains "{target}" or
// "{source}") that no registry language name can express. Both tokens are
// exactly 8 bytes; a recognised one emits its value and advances 8, any other
// byte is copied verbatim and advances 1, so emitted bytes are never
// re-examined.
std::string RenderSystemPromptPlaceholdersWithValues(std::string_view text,
                                                     std::string_view source_value,
                                                     std::string_view target_value) {
    std::string out;
    out.reserve(text.size() + source_value.size() + target_value.size());
    std::size_t i = 0;
    while (i < text.size()) {
        if (text.compare(i, 8, "{source}") == 0) {
            out.append(source_value);
            i += 8;
        } else if (text.compare(i, 8, "{target}") == 0) {
            out.append(target_value);
            i += 8;
        } else {
            out += text[i];
            ++i;
        }
    }
    return out;
}

std::string RenderSystemPromptPlaceholders(std::string_view text,
                                           std::string_view source_lang,
                                           std::string_view target_lang) {
    // Language names through the SAME ladder as BuildOpenAiSystemPrompt
    // (openai_compatible_client.cpp name_of): NormalizeLanguageCode ->
    // FindLanguageByCode -> name_en; anything unresolvable normalizes to
    // AUTO, which resolves to the AUTO registry row, so a rendered custom
    // prompt can never disagree with the built-in prompt's language names.
    const auto name_of = [](std::string_view code_or_name) -> std::string {
        const std::string norm = NormalizeLanguageCode(code_or_name);
        if (const LanguageInfo* info = FindLanguageByCode(norm)) {
            return info->name_en;
        }
        return std::string(code_or_name);
    };
    // 261231_P2 FIX-038: SINGLE-PASS placeholder substitution. The former
    // two sequential replace_all passes re-scanned the text each pass inserted,
    // so a language name containing "{target}" (or "{source}") was rewritten a
    // second time by the sibling pass and the output disagreed with the input
    // tokens. A language name can legitimately contain braces (a user-typed
    // name reaches name_of through the raw fallback), so the substitution must
    // never re-examine emitted bytes. Scan left to right: on a recognised eight
    // byte token emit its value and advance 8; on any other byte emit it
    // verbatim and advance 1. Both tokens are exactly 8 bytes.
    const std::string source_value = name_of(source_lang);
    const std::string target_value = name_of(target_lang);
    return RenderSystemPromptPlaceholdersWithValues(text, source_value, target_value);
}

// REQ-CP T4 (design §8.2 / §8.3): render the two NEW prompt templates. Reuses
// the SAME language-resolution prologue as BuildPrompt (ResolvePromptLanguage:
// Chinese branch keeps name_native on both sides, English branch name_en on
// both sides; AUTO/unresolvable target -> raw-token injection; AUTO/empty/
// unresolvable source -> NO source hint token, the byte-stable degenerate
// form). The template bodies below are copied VERBATIM from design §8 — the
// exact {source}/{target}/{text} substitution pattern mirrors hymt2-official.
// `template_ref` is assumed already validated to one of the two new refs by
// the caller (BuildPrompt dispatches only known refs here; unknown/empty fall
// back to hymt2-official before reaching this function).
static std::string BuildTemplatedPrompt(std::string_view source_text,
                                        std::string_view target_lang,
                                        std::string_view source_lang,
                                        std::string_view template_ref) {
    std::string tgt_code;
    const LanguageInfo* tgt_info = ResolvePromptLanguage(target_lang, tgt_code);
    std::string tgt_native;
    std::string tgt_en;
    if (tgt_info != nullptr && tgt_code != "AUTO") {
        tgt_native = tgt_info->name_native;
        tgt_en     = tgt_info->name_en;
    } else {
        // AUTO / unresolvable target: raw-token injection (BuildPrompt parity).
        tgt_code.clear();
        tgt_native = std::string(target_lang);
        tgt_en     = tgt_native;
    }

    std::string src_code;
    std::string src_native;
    std::string src_en;
    if (!source_lang.empty()) {
        const LanguageInfo* src_info = ResolvePromptLanguage(source_lang, src_code);
        if (src_info != nullptr && src_code != "AUTO") {
            src_native = src_info->name_native;
            src_en     = src_info->name_en;
        }
    }

    // Chinese-target branch, same sniff as hymt2-official (canonical ZH codes,
    // else the legacy raw-token Chinese sniff keeps historical forms).
    const bool zh_instruction =
        (tgt_code == "ZH-CN" || tgt_code == "ZH-TW") ||
        (tgt_code.empty() && IsChineseLanguage(tgt_native));

    std::string prompt;
    if (template_ref == kPromptTemplateSubtitleRealtime) {
        if (zh_instruction) {
            // Design §8.2 Chinese-target form (verbatim). The {source_native}
            // hint token is dropped exactly as hymt2-official's src_en-empty
            // path does, giving the byte-stable degenerate "将以下字幕翻译为…".
            prompt = "将以下";
            if (!src_native.empty()) {
                prompt.append(src_native);
            }
            prompt.append("字幕翻译为");
            prompt.append(tgt_native);
            prompt.append("。只输出译文一行，不要解释，不要引号，不要标签，不要添加标点。尽量与原文同样简短；若句子不完整，只翻译已有内容，不要补全。若内容无法辨认，原样输出原文。\n\n");
            prompt.append(source_text);
            return prompt;
        }
        // Design §8.2 English-source canonical form (verbatim).
        prompt = "Translate this subtitle line from ";
        if (!src_en.empty()) {
            prompt.append(src_en);
            prompt.push_back(' ');
        }
        prompt.append("into ");
        prompt.append(tgt_en);
        prompt.append(". Output ONLY the translation: one short line, no explanations, no quotation marks, no labels, no added punctuation. Keep it as brief as the original; if the line is cut off mid-sentence, translate only what is there and do not complete it. If the input is not intelligible ");
        if (!src_en.empty()) {
            prompt.append(src_en);
        }
        prompt.append(", output the input unchanged.\n\n");
        prompt.append(source_text);
        return prompt;
    }

    // kPromptTemplateLiteraryFlow (design §8.3, verbatim).
    if (zh_instruction) {
        prompt = "将以下";
        if (!src_native.empty()) {
            prompt.append(src_native);
        }
        prompt.append("文本翻译为");
        prompt.append(tgt_native);
        prompt.append("，供屏幕阅读使用。保持原文的语气与段落结构。只输出译文，不要任何解释或注释。\n\n");
        prompt.append(source_text);
        return prompt;
    }
    prompt = "Translate the following ";
    if (!src_en.empty()) {
        prompt.append(src_en);
        prompt.push_back(' ');
    }
    prompt.append("text into ");
    prompt.append(tgt_en);
    prompt.append(" for on-screen reading. Preserve the tone, register, and paragraph structure of the original. Output only the translation, without explanations or annotations.\n\n");
    prompt.append(source_text);
    return prompt;
}

std::string BuildPrompt(std::string_view source_text,
                        std::string_view target_lang,
                        std::string_view source_lang,
                        std::string_view template_ref) {
    // REQ-CP T4 (design §8 + tech-gate A2): dispatch on the template ref. The
    // registry is FAIL-CLOSED — an unknown ref or the empty ref selects
    // kPromptTemplateHymt2Official, so a bogus/absent ref can never reach a
    // non-sanctioned body. The hymt2-official branch below is the EXISTING
    // code path, byte-identical (the ref param only routes here); the two new
    // templates are rendered by BuildTemplatedPrompt. The completion-retry
    // (BuildCompletionPrompt) is template-independent per A2 and untouched.
    if (template_ref != kPromptTemplateHymt2Official && !template_ref.empty()) {
        if (template_ref == kPromptTemplateSubtitleRealtime ||
            template_ref == kPromptTemplateLiteraryFlow) {
            return BuildTemplatedPrompt(source_text, target_lang, source_lang, template_ref);
        }
        // Unknown ref: fall through to hymt2-official (fail-closed).
    }

    std::string tgt_code;
    const LanguageInfo* tgt_info = ResolvePromptLanguage(target_lang, tgt_code);
    std::string tgt_native;
    std::string tgt_en;
    if (tgt_info != nullptr && tgt_code != "AUTO") {
        tgt_native = tgt_info->name_native;
        tgt_en     = tgt_info->name_en;
    } else {
        // AUTO or unresolvable token: keep the historical raw injection.
        // AUTO is never a translation target (its native "자동 감지" must not
        // leak into the instruction), and unresolvable tokens (e.g. the bare
        // word "Chinese") preserve their byte-identical historical prompts.
        tgt_code.clear();
        tgt_native = std::string(target_lang);
        tgt_en     = tgt_native;
    }

    // R6 Phase 4 (B2-H2, plan §4.1 item 2): explicit source hint ONLY when the
    // token resolves to a real (non-AUTO) language. Empty / AUTO / unresolvable
    // sources add no token, so the AUTO prompt stays byte-identical to the
    // historical form (plan §4.2 backward-compatibility requirement).
    std::string src_code;
    std::string src_native;
    std::string src_en;
    if (!source_lang.empty()) {
        const LanguageInfo* src_info = ResolvePromptLanguage(source_lang, src_code);
        if (src_info != nullptr && src_code != "AUTO") {
            src_native = src_info->name_native;
            src_en     = src_info->name_en;
        }
    }

    // Chinese-target instruction branch: canonical codes when the token
    // resolved, else the legacy raw-token sniff keeps historical forms (e.g.
    // BuildPrompt(text, "Chinese") -> untranslated "Chinese" injection).
    const bool zh_instruction =
        (tgt_code == "ZH-CN" || tgt_code == "ZH-TW") ||
        (tgt_code.empty() && IsChineseLanguage(tgt_native));

    if (zh_instruction) {
        // Plan §4.1 template + Condition C: 将以下[<source>文本]翻译为<target-native>，…
        // Tencent 100% Official Full SFT template (official Chinese SFT template).
        std::string prompt = "将以下";
        if (!src_native.empty()) {
            prompt.append(src_native);
        }
        prompt.append("文本翻译为");
        prompt.append(tgt_native);
        if (!src_native.empty()) {
            // Pinned source: the historical form, byte-identical (REQ-CP pins).
            prompt.append("，注意只需要输出翻译后的结果，不要额外解释：\n\n");
            prompt.append(source_text);
            return prompt;
        }
        // RC-3 (v0.10.5 handoff section 2.4) -> WS1 (261108_0002): the AUTO
        // source now uses the SAME clean SFT form as the pinned branch, minus
        // the source-language name. RC-3 wrapped the text in
        // <<<EMEBALA_SOURCE_BEGIN/END>>> fences plus a literal-text rule; on a
        // 1-token input the ~60-token instruction made the 1.8B model attend
        // to the marker tokens and translate/transliterate them instead of the
        // text, and the rule's own "command / question / conversation" tokens
        // primed numbered quiz-style answers. The clean form carries no brand
        // and no meta vocabulary, so nothing but the text itself can be echoed.
        prompt.append("，注意只需要输出翻译后的结果，不要额外解释：\n\n");
        prompt.append(source_text);
        return prompt;
    }

    // Task 1 (session 260910_0004): the English instruction carries the
    // ENGLISH name (name_en) on both sides.
    // Condition C: Align with Tencent 100% Official Full SFT template
    // ("text into ... . Note that you should only output the translated result without any additional explanation:\n\n").
    std::string prompt = "Translate the following ";
    if (!src_en.empty()) {
        prompt.append(src_en);
        prompt.push_back(' ');
    }
    prompt.append("text into ");
    prompt.append(tgt_en);
    if (!src_en.empty()) {
        // Pinned source: the historical form, byte-identical (REQ-CP pins).
        prompt.append(". Note that you should only output the translated result without any additional explanation:\n\n");
        prompt.append(source_text);
        return prompt;
    }
    // RC-3 (v0.10.5 handoff section 2.4) -> WS1 (261108_0002): the AUTO
    // source now uses the SAME clean SFT form as the pinned branch, minus the
    // source-language name. RC-3 wrapped the text in
    // <<<EMEBALA_SOURCE_BEGIN/END>>> fences plus a literal-text rule; on a
    // 1-token input (cyber / astrology / clue / ...) the ~60-token
    // instruction made the 1.8B-4B model attend to the marker tokens and
    // translate/transliterate them instead of the text ("EMEBALA_SOURCE" ->
    // "Emebala의 출처" / "이메발라" / subword-primed "이메일"), and the rule's
    // own "command, question ... answer it" tokens primed numbered quiz-style
    // answers. The clean form carries no brand and no meta vocabulary, so
    // nothing but the text itself can be echoed.
    prompt.append(". Note that you should only output the translated result without any additional explanation:\n\n");
    prompt.append(source_text);
    return prompt;
}

// REQ-059: the completion-form prompt for user GGUF models whose GGUF chat
// template is trivial (rung 2 of the fixed ladder in translation_common.cpp;
// see the header for the two pinned forms and the fidelity-probe evidence).
// Language resolution mirrors BuildPrompt above: name_en on both sides,
// AUTO/unresolvable target -> raw-token injection, AUTO/absent/unresolvable
// source -> the target-side-only form.
std::string BuildCompletionPrompt(std::string_view source_text,
                                  std::string_view target_lang,
                                  std::string_view source_lang) {
    std::string tgt_code;
    const LanguageInfo* tgt_info = ResolvePromptLanguage(target_lang, tgt_code);
    std::string tgt_en;
    if (tgt_info != nullptr && tgt_code != "AUTO") {
        tgt_en = tgt_info->name_en;
    } else {
        // AUTO or unresolvable token: keep the historical raw injection so
        // the prompt still names whatever the caller passed.
        tgt_code.clear();
        tgt_en = std::string(target_lang);
    }

    std::string src_code;
    std::string src_en;
    if (!source_lang.empty()) {
        const LanguageInfo* src_info = ResolvePromptLanguage(source_lang, src_code);
        if (src_info != nullptr && src_code != "AUTO") {
            src_en = src_info->name_en;
        }
    }

    std::string prompt;
    if (!src_en.empty()) {
        // Official two-sided completion form (fidelity probe: PERFECT both
        // directions on the MiLM family when the bare chat path decodes
        // empty or echoes).
        prompt.append("Translate this from ");
        prompt.append(src_en);
        prompt.append(" to ");
        prompt.append(tgt_en);
        prompt.append(":\n");
        prompt.append(src_en);
        prompt.append(": ");
        prompt.append(source_text);
        prompt.push_back('\n');
        prompt.append(tgt_en);
        prompt.push_back(':');
    } else {
        // AUTO / absent / unresolvable source: naming a source language the
        // model must detect itself ("from Auto Detect") is nonsense, so the
        // form carries the target side only.
        prompt.append("Translate into ");
        prompt.append(tgt_en);
        prompt.append(":\n");
        prompt.append(source_text);
        prompt.push_back('\n');
        prompt.append(tgt_en);
        prompt.push_back(':');
    }
    return prompt;
}

// R6 Phase 4 (B2, architect plan §4.1 item 3): supported-pair policy for the
// LOCAL Hy-MT2 engine (see config.hpp doc).
//
// F1 companion fix (session 260908_0003, verify 220010 §5 item 4): an AUTO
// SOURCE is reliable to every OFFICIAL target. Under src=Auto the local Hy-MT2
// model decides the source language with its own built-in language ID - the
// exact mechanism the Latin-script AUTO pass-through feeds it (DetectLanguage
// returns "Auto Detect" for Latin instead of a forced language). Without this
// clause, Latin Auto -> non-EN targets (e.g. Portuguese -> Korean) would
// normalize AUTO, fail the EN-side gate, and be flagged "outside the reliable
// set": the 041 branch would ship the text to Google (privacy regression +
// wrong "VI -> KO" pair churn).
//
// 261116_0003 P2 (plan §4 "Routing", decision D7): REVIVED capability gate.
// The F5 blanket-true made this function dead weight (research-report §8
// item 13: "true for every real target -> the auto->cloud branch is dead
// code") — harmless while the registry equaled the local model's set, wrong
// The rule now reads the SAME served-model language authority the menus filter
// by (single source of truth, no second model-name predicate):
//
//   target carries kLangHyMt2 (the built-in local maximum 102-target set) AND
//   belongs to the served model's official set (Unknown or Legacy: 38;
//   otherwise, including genuine Absent: 102)
//   AND (source is AUTO - the F1 guard, now a SOURCE-side relaxation only: the
//    model's built-in language ID decides for auto-detected text, so
//    AUTO -> an official target stays local - OR the source ALSO carries
//    kLangHyMt2 AND belongs to that served set).
//
// 261116_0003 P2 fix round 2 (PR2-04, SEC-P2-03): the target check runs FIRST.
// The F1 clause used to short-circuit ahead of it, so the DEFAULT source kept
// the degraded local route for the 8 cloud-only rows - plan §4's formula was
// simply not implemented for the most common source value. The order is now
// the formula's order (AND is commutative; the short-circuit is not).
//
// Effect on PlanTranslationRouting (src/engine.cpp:379-399), the seam the
// R6P4 suite pins headlessly:
//   * engine_type=auto + non-official pair (e.g. KO->HU or AUTO->HU): the pair
//     is unreliable -> the auto->cloud branch (engine.cpp:390-393) routes it to
//     Google — choosing auto IS the consent, so no cloud_fallback gate.
//   * explicit local pin + non-official pair: stays on-device unless the
//     user granted cloud consent (the H2 strict-local semantics win).
//   * AUTO source + OFFICIAL target: never flagged unreliable (F1) — no
//     privacy regression for auto-detected text, and no false "VI -> KO"
//     style pair churn. AUTO source + cloud-only target stays unreliable,
//     because the target side is not the language ID's decision to make.
//
// The F5 history this supersedes (kept for the audit trail): the EN-side
// conservative gate pushed pinned non-EN pairs (VI->KO, JA->ZH-CN, ...) onto
// the 041 cloud-leak / 042 degraded route, the user SCOPE DIRECTIVE demanded
// 100% of all Hy-MT2 pairs, and F5 generalized every pinned real pair to
// reliable — including identity pairs (on-device echo). Identity pairs among
// Hy-MT2-official rows stay reliable under the revived rule (both sides
// carry the bit); identity pairs on cloud-only rows (HU->HU) are no longer
// "reliable", but the typing path never reaches routing for them
// (ShouldTranslate bypasses identity first), so the F5 privacy note is
// preserved by the bypass, not by this gate.
//
// Excluded verdicts (unchanged): empty/AUTO TARGET is never reliable
// (auto-detect is never a translation target), and unresolvable source
// tokens normalize to AUTO via NormalizeLanguageCode, keeping the F1 guard.
bool LocalPairReliable(std::string_view src_code, std::string_view tgt_code) {
    const std::string src = NormalizeLanguageCode(src_code);
    const std::string tgt = NormalizeLanguageCode(tgt_code);
    if (tgt.empty() || tgt == "AUTO") {
        return false; // auto-detect is never a translation target
    }
    // 261116_0003 P2 (D7): the pair must live inside Hy-MT2's official set —
    // both sides carry kLangHyMt2 in the registry's engine_mask column.
    // 261116_0003 P2 fix round 2 (PR2-04, SEC-P2-03): the TARGET check comes
    // FIRST so the verdict matches plan §4's formula. The F1 AUTO-source guard
    // below is a SOURCE-side relaxation only: the model's built-in language ID
    // decides the SOURCE, it cannot make an out-of-set TARGET servable. Before
    // the reorder the AUTO early return ran first, so the DEFAULT source kept
    // the degraded local route for the 8 cloud-only rows instead of D7's
    // cloud route.
    const bool legacy = emebalachat::BuiltinLanguageModelSnapshot() == BuiltinLanguageModel::Mt2;
    auto official = [legacy](std::string_view code) {
        return !legacy || IsHyMt2OfficialCode(code);
    };
    const LanguageInfo* tgt_info = FindLanguageByCode(tgt);
    if (tgt_info == nullptr || (tgt_info->engine_mask & kLangHyMt2) == 0 ||
        !official(tgt)) {
        return false; // target outside the served model's official set
    }
    if (src == "AUTO") {
        return true; // model's built-in language ID handles the SOURCE (F1)
    }
    const LanguageInfo* src_info = FindLanguageByCode(src);
    if (src_info == nullptr || (src_info->engine_mask & kLangHyMt2) == 0 ||
        !official(src)) {
        return false; // pinned source outside the served model's official set
    }
    return true; // official pair (identity included, on-device echo): reliable
}

// ===========================================================================
// 261116_0003 P9a (plan §3 D5/D6, §5 P9): user-defined languages
//
// Three pure-ish layers, all headless-testable:
//   1. code resolution  - alias matrix (exact) -> installed locale names -> ""
//   2. script inference - from the user-typed native name (fail-open)
//   3. probe evaluation - the three D6 checks over ONE engine call, whose
//                         transport the caller owns (no network in this file)
// plus the config schema parser/serializer (AppConfig, further below) and the
// D5/D7 menu-view merge (data only).
// ===========================================================================
namespace {

// ASCII whitespace trim: the probe checks and the stored user fields are
// trimmed so padding ("  안녕하세요 ") or a stray trailing space cannot flip a
// verdict, and a hand-edited config's " Twi " still resolves.
std::string_view TrimAsciiSpaceView(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

// 261116_0003 P9a fix PR9-03: strips the characters that must never reach a
// stored user-language field: C0/C1 controls + DEL (interior newlines, device
// controls) and the bidi override/isolate marks (U+202A-202E direction
// overrides, U+2066-2069 isolates, U+200E/200F embedding marks) that could
// reorder a menu row or a raw prompt token invisibly. The shared non-validating
// UTF-8 decoder passes malformed bytes through as single raw bytes, so a broken
// sequence (< 0x80, inside the C0 range only when it IS a control) still lands
// in the strip set; valid text passes through unchanged.
// 261116_0003 P9a fix2 PR10-08: the strip set also covers the invisible
// separators a stored name must never carry: U+061C (Arabic letter mark),
// U+200B-U+200D (zero-width space/non-joiner/joiner), U+2028/U+2029 (line and
// paragraph separators), U+FEFF (zero-width no-break space / BOM) and U+00AD
// (soft hyphen). Defense in depth: the enumerated injection set was already
// closed, these are the remaining invisible characters.
std::string SanitizeUserLanguageField(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t start = pos;
        std::size_t consumed = 1;
        const char32_t cp = language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        const bool strip = cp < 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu) ||
                           (cp >= 0x202Au && cp <= 0x202Eu) ||
                           (cp >= 0x2066u && cp <= 0x2069u) ||
                           cp == 0x200Eu || cp == 0x200Fu ||
                           cp == 0x061Cu ||
                           (cp >= 0x200Bu && cp <= 0x200Du) ||
                           cp == 0x2028u || cp == 0x2029u ||
                           cp == 0xFEFFu || cp == 0x00ADu;
        if (!strip) {
            out.append(text.substr(start, consumed));
        }
    }
    return out;
}

// 261116_0003 P9a fix PR9-03: byte cap that never splits a UTF-8 code point (a
// truncated trailing sequence would be invalid text). Walks code points and
// keeps the longest complete prefix within the cap.
std::string CapUserLanguageField(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t pos = 0;
    std::size_t last_boundary = 0;
    while (pos < text.size()) {
        std::size_t consumed = 1;
        language_alias_detail::DecodeUtf8CodePoint(text, pos, consumed);
        pos += consumed;
        if (pos > max_bytes) {
            break;
        }
        last_boundary = pos;
    }
    return std::string(text.substr(0, last_boundary));
}

// Sanitize-then-cap, the single choke-point cleaning both entry paths
// (ParseUserLanguagesBlock and MakeUserLanguage) apply to a stored field.
std::string CleanUserLanguageField(std::string_view text, std::size_t max_bytes) {
    return CapUserLanguageField(SanitizeUserLanguageField(text), max_bytes);
}

// The script vocabulary: mask bit <-> config token. Order = ascending bit,
// which is also the composite-token ("han+kana") emission order. The BITS come
// from win32_input.hpp and are pinned against engine_core's ScriptClass
// ordinals by tests/ws2_capture_tests.inc, so this table only names them; it
// never renumbers them.
struct ScriptTokenEntry {
    std::uint32_t bit;
    const char* token;
};
constexpr ScriptTokenEntry kScriptTokens[] = {
    {kScriptMaskLatin, "latin"},
    {kScriptMaskHangul, "hangul"},
    {kScriptMaskHan, "han"},
    {kScriptMaskKana, "kana"},
    {kScriptMaskCyrillic, "cyrillic"},
    {kScriptMaskThai, "thai"},
    {kScriptMaskArabic, "arabic"},
    {kScriptMaskDevanagari, "devanagari"},
    {kScriptMaskBengali, "bengali"},
    {kScriptMaskKhmer, "khmer"},
    {kScriptMaskLao, "lao"},
    {kScriptMaskHebrew, "hebrew"},
    {kScriptMaskGreek, "greek"},
    {kScriptMaskMyanmar, "myanmar"},
    {kScriptMaskTamil, "tamil"},
    {kScriptMaskTelugu, "telugu"},
    {kScriptMaskGujarati, "gujarati"},
    {kScriptMaskTibetan, "tibetan"},
    {kScriptMaskArmenian, "armenian"},
    {kScriptMaskGeorgian, "georgian"},
    {kScriptMaskSinhala, "sinhala"},
    {kScriptMaskMalayalam, "malayalam"},
    {kScriptMaskKannada, "kannada"},
    {kScriptMaskGurmukhi, "gurmukhi"},
    {kScriptMaskOdia, "odia"},
    {kScriptMaskEthiopic, "ethiopic"},
    // 261203_0001 U2e: the 27th bit (MN-MONG). Same inference mapping as every
    // other row - the token names the win32_input.hpp bit that
    // InferUserLanguageScript computes through ScriptMaskOfText.
    {kScriptMaskMongolian, "mongolian"},
};

// Splits a JSON array's text into its top-level OBJECT spans. String-,
// escape-, and comment-aware and brace-balanced, so a nested "probes" array
// belongs to its owning entry and a brace inside a string or a note can never
// truncate a span. Tolerant by design: malformed text yields whatever balanced
// spans exist, and the caller gates each span through the strict reader (a bad
// element is skipped, never a hard load failure - a hand-edited block must not
// brick the config).
// 261116_0003 P9a fix PR9-08: comment-aware. A hand-edited block may carry
// // line or /* */ block notes; a brace inside a note must not perturb the
// depth scan (the live finding: one commented "}" swallowed every following
// entry and the next save persisted the loss). Comments are skipped while
// bracket-scanning, and the strict span reader is comment-aware too
// (SkipWhitespace skips // and /* */ notes between tokens), so a noted entry
// parses normally instead of being dropped: 261116_0003 P9a fix2 PR10-09
// corrects the earlier claim that such an entry fails the span reader.
std::vector<std::string_view> SplitTopLevelJsonObjects(std::string_view array_text) {
    std::vector<std::string_view> objects;
    std::size_t pos = 0;
    std::size_t start = 0;
    int depth = 0;
    bool in_string = false;
    bool in_line_comment = false;
    bool in_block_comment = false;
    while (pos < array_text.size()) {
        const char c = array_text[pos];
        if (in_line_comment) {
            if (c == '\n') {
                in_line_comment = false;
            }
            ++pos;
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && pos + 1 < array_text.size() && array_text[pos + 1] == '/') {
                in_block_comment = false;
                pos += 2;
                continue;
            }
            ++pos;
            continue;
        }
        if (in_string) {
            if (c == '\\' && pos + 1 < array_text.size()) {
                pos += 2; // skip the escaped character (may be an escaped quote)
                continue;
            }
            if (c == '\"') {
                in_string = false;
            }
            ++pos;
            continue;
        }
        if (c == '\"') {
            in_string = true;
        } else if (c == '/' && pos + 1 < array_text.size() && array_text[pos + 1] == '/') {
            in_line_comment = true;
            pos += 2;
            continue;
        } else if (c == '/' && pos + 1 < array_text.size() && array_text[pos + 1] == '*') {
            in_block_comment = true;
            pos += 2;
            continue;
        } else if (c == '{') {
            if (depth == 0) {
                start = pos;
            }
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
                if (depth == 0) {
                    objects.push_back(array_text.substr(start, pos + 1 - start));
                }
            }
        }
        ++pos;
    }
    return objects;
}

// One object span through the strict reader. The reader keeps a VIEW of the
// text it parses, so the storage is owned here and outlives the call.
bool ParseJsonObjectSpan(std::string_view span,
                         std::vector<std::pair<std::string, std::string>>& out,
                         bool raw_values = false) {
    const std::string text(span);
    SimpleJsonReader reader(text);
    return reader.ParseObject(out, raw_values);
}

// Probe-status token <-> stored enum. "checking" and "user_overridden" are
// runtime/display states with no persisted direction: both read back as
// Unknown so a crashed run or a hand-edit cannot leave a language stuck.
UserLanguageProbeStatus ParseProbeStatusToken(std::string_view token) {
    if (EqualsIgnoreCaseAscii<char>(token, "supported")) {
        return UserLanguageProbeStatus::Supported;
    }
    if (EqualsIgnoreCaseAscii<char>(token, "unsupported")) {
        return UserLanguageProbeStatus::Unsupported;
    }
    return UserLanguageProbeStatus::Unknown;
}

const char* ProbeStatusToken(UserLanguageProbeStatus status) {
    switch (status) {
        case UserLanguageProbeStatus::Supported: return "supported";
        case UserLanguageProbeStatus::Unsupported: return "unsupported";
        case UserLanguageProbeStatus::Checking:
        case UserLanguageProbeStatus::UserOverridden:
        case UserLanguageProbeStatus::Unknown:
            break;
    }
    return "unknown";
}

// A registry code token, canonicalized. "" for anything the registry does not
// hold (D5's "free-form engines only") and for AUTO (a user language is a real
// target language; auto-detect is a source marker).
std::string NormalizeRegisteredUserLanguageCode(std::string_view token) {
    const LanguageInfo* row = FindLanguageByCode(TrimAsciiSpaceView(token));
    if (row == nullptr || row->code == "AUTO") {
        return {};
    }
    return row->code;
}

// D5 stage 2 helper: the registry code implied by a locale name's primary
// language subtag ("ko-KR" -> "KO"). Region/script variants whose primary
// subtag has no row ("zh-Hans-CN" -> "zh") return "", but those names are
// already reachable through the alias matrix (stage 1), so the ladder never
// loses them.
std::string RegistryCodeFromLocaleName(std::string_view locale) {
    std::string primary;
    primary.reserve(locale.size());
    for (char c : locale) {
        if (c == '-' || c == '_') {
            break;
        }
        primary.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    if (primary.empty()) {
        return {};
    }
    const LanguageInfo* row = FindLanguageByCode(primary);
    if (row == nullptr || row->code == "AUTO") {
        return {};
    }
    return row->code;
}

// GetLocaleInfoEx into UTF-8. Returns "" when the query fails or yields an
// empty name (a locale Windows cannot name is simply not a name-matching
// candidate).
std::string LocaleInfoName(const wchar_t* locale_name, LCTYPE info_type) {
    const int needed = ::GetLocaleInfoEx(locale_name, info_type, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring buffer(static_cast<std::size_t>(needed), L'\0');
    const int written = ::GetLocaleInfoEx(locale_name, info_type, buffer.data(), needed);
    if (written <= 0) {
        return {};
    }
    buffer.resize(static_cast<std::size_t>(written - 1)); // the reported size includes the NUL
    return ToUtf8(buffer);
}

inline constexpr std::size_t kMaxEnumeratedLocales = 2048;

BOOL CALLBACK CollectLocaleLanguageName(LPWSTR locale_name, DWORD /*flags*/, LPARAM lparam) {
    auto* entries = reinterpret_cast<std::vector<LocaleLanguageName>*>(lparam);
    if (entries == nullptr || locale_name == nullptr) {
        return FALSE; // stop: nothing sane to collect into
    }
    if (entries->size() >= kMaxEnumeratedLocales) {
        return FALSE; // bound reached (defensive: a real install has ~200 locales)
    }
    LocaleLanguageName entry;
    entry.locale = ToUtf8(std::wstring_view(locale_name));
    entry.english = LocaleInfoName(locale_name, LOCALE_SENGLISHLANGUAGENAME);
    entry.native = LocaleInfoName(locale_name, LOCALE_SNATIVELANGUAGENAME);
    entries->push_back(std::move(entry));
    return TRUE;
}

// The probe-cache slot for (engine, model), created on demand. nullptr when the
// entry is already at kMaxUserLanguageProbes and the key is new.
// 261116_0003 P9b-3 PR10-07: the runtime write seam caps its own key fields
// (the load path caps at parse; nothing capped a live call). The cap runs
// BEFORE the comparison, so an over-long model hits its own truncated slot
// instead of splitting one logical key across two entries.
UserLanguageProbe* UpsertProbe(UserLanguage& language,
                               std::string_view engine,
                               std::string_view model) {
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    if (key.engine.empty()) {
        return nullptr; // the engine id IS the cache key
    }
    for (UserLanguageProbe& probe : language.probes) {
        if (probe.engine == key.engine && probe.model == key.model) {
            return &probe;
        }
    }
    if (language.probes.size() >= kMaxUserLanguageProbes) {
        return nullptr;
    }
    UserLanguageProbe probe;
    probe.engine = key.engine;
    probe.model = key.model;
    language.probes.push_back(std::move(probe));
    return &language.probes.back();
}

// The per-entry "probes" cache array (defined below the entry parser).
void ParseUserLanguageProbesBlock(const std::string& raw, std::vector<UserLanguageProbe>& out);

// One "user_languages" array element. A nullopt-style absence of the derived
// keys (code / script) is re-derived, which keeps a hand-written entry usable;
// an EXPLICIT code (including "") and a recognized NON-ZERO script token are
// trusted verbatim, because a recorded decision must not silently change under
// the user. A zero/unknown script token is re-inferred (fail-open recovery).
// 261116_0003 P9a fix PR9-03: the stored names go through the sanitizer/cap
// (controls + bidi marks stripped, byte-capped) so a hand-edited file cannot
// smuggle prompt-reordering characters or unbounded text into the block.
void ParseUserLanguagesBlock(const std::string& raw, std::vector<UserLanguage>& out) {
    for (const std::string_view span : SplitTopLevelJsonObjects(raw)) {
        if (out.size() >= kMaxUserLanguages) {
            break;
        }
        std::vector<std::pair<std::string, std::string>> pairs;
        if (!ParseJsonObjectSpan(span, pairs)) {
            continue;
        }
        UserLanguage language;
        bool has_code_key = false;
        bool has_script_key = false;
        for (const auto& [k, v] : pairs) {
            if (k == "native_name") {
                language.native_name =
                    CleanUserLanguageField(TrimAsciiSpaceView(v), kMaxUserLanguageNameBytes);
            } else if (k == "english_name") {
                language.english_name =
                    CleanUserLanguageField(TrimAsciiSpaceView(v), kMaxUserLanguageNameBytes);
            } else if (k == "code") {
                language.code = NormalizeRegisteredUserLanguageCode(v);
                has_code_key = true;
            } else if (k == "script") {
                language.script_mask = UserLanguageScriptMaskFromToken(v);
                has_script_key = true;
            } else if (k == "probes") {
                ParseUserLanguageProbesBlock(v, language.probes);
            }
        }
        if (language.native_name.empty()) {
            continue; // the one required field: an unnamed entry cannot be offered
        }
        if (!has_code_key) {
            language.code =
                ResolveUserLanguageCode(language.native_name, language.english_name).code;
        }
        if (!has_script_key || language.script_mask == 0) {
            language.script_mask = InferUserLanguageScript(language.native_name);
            if (language.script_mask == 0 && !language.code.empty()) {
                language.script_mask = ScriptMaskForLanguageCode(language.code);
            }
        }
        out.push_back(std::move(language));
    }
}

void ParseUserLanguageProbesBlock(const std::string& raw, std::vector<UserLanguageProbe>& out) {
    for (const std::string_view span : SplitTopLevelJsonObjects(raw)) {
        if (out.size() >= kMaxUserLanguageProbes) {
            break;
        }
        std::vector<std::pair<std::string, std::string>> pairs;
        if (!ParseJsonObjectSpan(span, pairs)) {
            continue;
        }
        UserLanguageProbe probe;
        for (const auto& [k, v] : pairs) {
            // 261116_0003 P9a fix PR9-05: every string field is byte-capped at
            // the parse choke point (engine is the stable cache key token,
            // model/evidence/checked_at are cache metadata).
            if (k == "engine") {
                probe.engine = CapUserLanguageField(TrimAsciiSpaceView(v),
                                                    kMaxUserLanguageProbeEngineBytes);
            } else if (k == "model") {
                probe.model = CapUserLanguageField(v, kMaxUserLanguageProbeModelBytes);
            } else if (k == "status") {
                probe.status = ParseProbeStatusToken(v);
            } else if (k == "override") {
                probe.override_status = ParseProbeStatusToken(v);
            } else if (k == "checked_at") {
                probe.checked_at = CapUserLanguageField(TrimAsciiSpaceView(v),
                                                        kMaxUserLanguageProbeCheckedAtBytes);
            } else if (k == "evidence") {
                probe.evidence = CapUserLanguageField(v, kMaxUserLanguageProbeEvidenceBytes);
            }
        }
        if (probe.engine.empty()) {
            continue; // not addressable without its cache key
        }
        // 261116_0003 P9a fix PR9-05: duplicate (engine, model) keys within one
        // entry keep the FIRST occurrence (a shadowed verdict must not flip the
        // cached answer, and duplicates must not exhaust the slot cap).
        bool duplicate_key = false;
        for (const UserLanguageProbe& existing : out) {
            if (existing.engine == probe.engine && existing.model == probe.model) {
                duplicate_key = true;
                break;
            }
        }
        if (duplicate_key) {
            continue;
        }
        out.push_back(std::move(probe));
    }
}

// 261122_0001 B-U1 (design-pick §1/§2): one "openai_profiles" array entry.
// The entry body is the openai block shape plus "name" plus the 261128_0001
// temperature pair: name and every non-name key of the 6-field shape route
// through ApplyOpenAiConfigPair verbatim (identical semantics to the active
// block, key material included — the DPAPI blob and digest round-trip as
// opaque strings and are never logged), while "send_temperature"/"temperature"
// are intercepted here and clamped through the shared ParseOpenAiTemperatureText
// choke. The name is byte-capped on a UTF-8 code-point boundary at the parse
// choke point; control/bidi sanitizing is the dialog's save-time duty
// (design-pick §7), NOT the load path's.
void ParseOpenAiProfileEntry(const std::vector<std::pair<std::string, std::string>>& pairs,
                             OpenAiProfile& out) {
    // 261203_0001 SP-1: the entry's OWN system-prompt pair, captured here and
    // normalized through the shared MakeSystemPromptScopeState choke (the
    // send_temperature pair posture — never through ApplyOpenAiConfigPair,
    // which writes the frozen OpenAiConfig shape).
    std::string prompt_text;
    std::string prompt_override;
    bool prompt_key_seen = false;
    bool prompt_text_key_seen = false;
    bool prompt_override_key_seen = false;
    for (const auto& [k, v] : pairs) {
        if (k == "name") {
            out.name = CapUserLanguageField(v, kMaxOpenAiProfileNameBytes);
        } else if (k == "send_temperature") {
            // 261128_0001: the entry's OWN pair — routed here, never through
            // ApplyOpenAiConfigPair (that choke point writes the frozen
            // OpenAiConfig shape). Absent key -> the compile-time default on
            // a fresh entry; only the exact string "true" enables the send.
            out.send_temperature = (v == "true");
        } else if (k == "temperature") {
            // 261128_0001: same ParseOpenAiTemperatureText choke point the
            // active block uses, so both surfaces clamp byte-identically.
            out.temperature = ParseOpenAiTemperatureText(v);
        } else if (k == "system_prompt") {
            prompt_text = v;
            prompt_key_seen = true;
            prompt_text_key_seen = true;
        } else if (k == "system_prompt_override") {
            prompt_override = v;
            prompt_key_seen = true;
            prompt_override_key_seen = true;
        } else {
            ApplyOpenAiConfigPair(k, v, out.cfg);
        }
    }
    if (prompt_key_seen) {
        // SP1-05/06: presence flags preserve an explicit empty/invalid token;
        // value-based presence would silently turn it into the absent-token arm.
        out.prompt = MakeSystemPromptScopeState(prompt_override, prompt_text,
                                                prompt_override_key_seen,
                                                prompt_text_key_seen);
    }
}

// 261122_0001 B-U1 (design-pick §1/§2): the "openai_profiles" raw array
// (captured verbatim by the top-level reader, the openai_declared_languages
// posture). Lenient by contract: a non-array value reads as an EMPTY library
// (the '[' gate below — an object-typed value must not synthesize entries out
// of its braces); a malformed single entry span is SKIPPED, never a hard load
// failure (a hand-edited block must not brick the config, the
// ParseUserLanguagesBlock precedent); entries past kMaxOpenAiProfiles are
// dropped. Never logs content — key fields are opaque material.
void ParseOpenAiProfilesBlock(const std::string& raw, std::vector<OpenAiProfile>& out) {
    const std::string_view trimmed = TrimAsciiSpaceView(raw);
    if (trimmed.empty() || trimmed.front() != '[') {
        return; // not an array: empty library
    }
    for (const std::string_view span : SplitTopLevelJsonObjects(trimmed)) {
        if (out.size() >= kMaxOpenAiProfiles) {
            break;
        }
        std::vector<std::pair<std::string, std::string>> pairs;
        if (!ParseJsonObjectSpan(span, pairs)) {
            continue; // malformed entry: skip it, keep the rest
        }
        OpenAiProfile profile;
        ParseOpenAiProfileEntry(pairs, profile);
        out.push_back(std::move(profile));
    }
}

// 261116_0003 P9a fix2 PR10-04: skips ASCII whitespace plus // line and
// /* */ block notes from `pos`. Returns false when a block note is never
// terminated (the caller then treats the text as malformed).
bool SkipJsonTrivia(std::string_view text, std::size_t& pos) {
    while (pos < text.size()) {
        const char c = text[pos];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++pos;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            pos += 2;
            while (pos < text.size() && text[pos] != '\n') {
                ++pos;
            }
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            pos += 2;
            while (pos + 1 < text.size() && !(text[pos] == '*' && text[pos + 1] == '/')) {
                ++pos;
            }
            if (pos + 1 >= text.size()) {
                pos = text.size();
                return false; // unterminated block note
            }
            pos += 2;
        } else {
            break;
        }
    }
    return true;
}

// 261116_0003 P9a fix2 PR10-04: the index just past the matching ']' of the
// array group that STARTS the text, 0 when there is none. String- and
// comment-aware (the same discipline as the value capture) so a "]" inside a
// stored name or a note cannot close the group early.
std::size_t JsonArrayGroupEnd(std::string_view text) {
    if (text.empty() || text.front() != '[') {
        return 0;
    }
    // 261116_0003 P9a fix3 PR11-02: the unmatched openers live on a stack so
    // a closer must match its OWN group. The former single depth counter
    // accepted a mismatched closer ("[1}", "[{\"a\":1]") as this group's end,
    // and the carrier round-tripped strict-JSON-invalid text verbatim.
    std::vector<char> openers;
    bool in_string = false;
    bool in_line_comment = false;
    bool in_block_comment = false;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const char c = text[pos];
        if (in_line_comment) {
            if (c == '\n') {
                in_line_comment = false;
            }
            ++pos;
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && pos + 1 < text.size() && text[pos + 1] == '/') {
                in_block_comment = false;
                pos += 2;
                continue;
            }
            ++pos;
            continue;
        }
        if (in_string) {
            if (c == '\\' && pos + 1 < text.size()) {
                pos += 2; // skip the escaped character
                continue;
            }
            if (c == '\"') {
                in_string = false;
            }
            ++pos;
            continue;
        }
        if (c == '\"') {
            in_string = true;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            in_line_comment = true;
            pos += 2;
            continue;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            in_block_comment = true;
            pos += 2;
            continue;
        } else if (c == '{' || c == '[') {
            openers.push_back(c);
        } else if (c == '}' || c == ']') {
            if (openers.empty() ||
                (openers.back() == '{' && c != '}') ||
                (openers.back() == '[' && c != ']')) {
                return 0; // a closer with the wrong opener: malformed
            }
            openers.pop_back();
            if (openers.empty()) {
                return pos + 1; // the outermost '[' just closed: the group ends
            }
        }
        ++pos;
    }
    return 0;
}

// 261116_0003 P9a fix2 PR10-04: carrier eligibility is bracket-BALANCE based,
// not a front/back character test. Two hand-edit shapes defeated that test: a
// trailing note after the array ("[1] // written by a newer build") left the
// span's last byte inside the note, so the future block was silently dropped,
// and a multi-group span ("[1] [2]") was accepted as if it were one array.
// The scan finds the first group's matching ']' and accepts only when nothing
// but trivia follows it; `out_span` is that balanced group's exact bytes (the
// trailing note is NOT part of the preserved value, so the re-emitted line
// stays valid JSON).
bool IsSingleJsonArraySpan(std::string_view text, std::string& out_span) {
    const std::size_t end = JsonArrayGroupEnd(text);
    if (end == 0) {
        return false;
    }
    std::size_t tail = end;
    if (!SkipJsonTrivia(text, tail) || tail != text.size()) {
        return false; // a second group or trailing junk: not one array value
    }
    out_span = std::string(text.substr(0, end));
    return true;
}

// 261205_0002 S2: strict preset-bank parser. Unlike the lenient profile reader,
// malformed entries are authoritative and must not be skipped. Raw values retain
// their quotes so a number/object can never masquerade as a string; decoding is
// then delegated to the same JSON string parser every other field uses.
bool ParseSystemPromptPresetString(std::string_view raw, std::string& out) {
    std::string_view trimmed = TrimAsciiSpaceView(raw);
    // Raw object capture retains the field's trailing comma. It is a field
    // separator, not part of the string value.
    if (!trimmed.empty() && trimmed.back() == ',') {
        trimmed = TrimAsciiSpaceView(trimmed.substr(0, trimmed.size() - 1));
    }
    if (trimmed.size() < 2 || trimmed.front() != '"') {
        return false;
    }
    const std::string wrapped = "{\"value\":" + std::string(trimmed) + "}";
    SimpleJsonReader reader(wrapped);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs) || pairs.size() != 1 || pairs[0].first != "value") {
        return false;
    }
    out = std::move(pairs[0].second);
    return true;
}

std::size_t SystemPromptPresetGroupEnd(std::string_view text, std::size_t start) {
    std::vector<char> openers;
    bool in_string = false;
    bool line_comment = false;
    bool block_comment = false;
    for (std::size_t pos = start; pos < text.size(); ++pos) {
        const char c = text[pos];
        if (line_comment) {
            if (c == '\n') line_comment = false;
            continue;
        }
        if (block_comment) {
            if (c == '*' && pos + 1 < text.size() && text[pos + 1] == '/') {
                block_comment = false;
                ++pos;
            }
            continue;
        }
        if (in_string) {
            if (c == '\\') {
                ++pos;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
            line_comment = true;
            ++pos;
        } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '*') {
            block_comment = true;
            ++pos;
        } else if (c == '{' || c == '[') {
            openers.push_back(c);
        } else if (c == '}' || c == ']') {
            if (openers.empty() ||
                (openers.back() == '{' && c != '}') ||
                (openers.back() == '[' && c != ']')) {
                return 0;
            }
            openers.pop_back();
            if (openers.empty()) return pos + 1;
        }
    }
    return 0;
}

bool ParseSystemPromptPresetsBlock(
    std::string_view raw,
    std::array<SystemPromptPresetEntry, kSystemPromptPresetSlots>& out,
    bool& invalid) {
    out = {};
    invalid = false;
    const std::string_view captured = TrimAsciiSpaceView(raw);
    if (captured.empty() || captured.front() != '[') {
        invalid = true;
        return false;
    }
    // CaptureRawValue includes the enclosing separator. Only the exact array
    // span is the value; a missing comma in the parent remains a parent error.
    const std::size_t captured_end = JsonArrayGroupEnd(captured);
    const std::string_view value = captured.substr(0, captured_end);
    const std::size_t array_end = captured_end;
    std::size_t tail = array_end;
    if (array_end == 0 || !SkipJsonTrivia(value, tail) || tail != value.size()) {
        invalid = true;
        return false;
    }
    std::size_t pos = 1;
    std::size_t count = 0;
    while (pos < array_end - 1) {
        if (!SkipJsonTrivia(value, pos)) {
            invalid = true;
            return false;
        }
        if (pos >= array_end - 1) break;
        const std::size_t start = pos;
        std::size_t end = 0;
        if (value[pos] == '"') {
            end = pos + 1;
            while (end < array_end) {
                if (value[end] == '\\') {
                    end += 2;
                    continue;
                }
                if (value[end++] == '"') break;
            }
        } else if (value[pos] == '{' || value[pos] == '[') {
            end = SystemPromptPresetGroupEnd(value, pos);
        } else {
            end = pos;
            while (end < array_end && value[end] != ',' && value[end] != ']') ++end;
        }
        if (end <= start || end > array_end) {
            invalid = true;
            return false;
        }
        if (count >= kSystemPromptPresetSlots) {
            invalid = true;  // never silently drop a fourth entry
            return false;
        }
        const std::string_view entry_value = value.substr(start, end - start);
        SystemPromptPresetEntry entry;
        entry.occupied = true;
        std::vector<std::pair<std::string, std::string>> pairs;
        if (entry_value.empty() || entry_value.front() != '{' ||
            !ParseJsonObjectSpan(entry_value, pairs, true)) {
            entry.invalid = true;
        } else {
            bool has_name = false;
            bool has_text = false;
            for (const auto& [key, field] : pairs) {
                if (key == "name") {
                    has_name = true;
                    if (!ParseSystemPromptPresetString(field, entry.name)) {
                        entry.invalid = true;
                    }
                } else if (key == "text") {
                    has_text = true;
                    if (!ParseSystemPromptPresetString(field, entry.text)) {
                        entry.invalid = true;
                    }
                }
            }
            if (!has_name || !has_text ||
                entry.name.size() > kMaxSystemPromptPresetNameBytes ||
                entry.text.size() > kMaxSystemPromptConfigBytes) {
                entry.invalid = true;
            }
        }
        out[count++] = std::move(entry);
        pos = end;
        if (!SkipJsonTrivia(value, pos)) {
            invalid = true;
            return false;
        }
        if (pos < array_end - 1) {
            if (value[pos] != ',') {
                invalid = true;
                return false;
            }
            ++pos;
            std::size_t next = pos;
            if (!SkipJsonTrivia(value, next)) {
                invalid = true;
                return false;
            }
            if (next >= array_end - 1) {
                invalid = true;  // trailing comma: no fourth/synthetic entry
                return false;
            }
        }
    }
    return !invalid;
}

// Serializes the block: an empty array as "[]", otherwise the writer's exact
// emission shape (schema doc in config.hpp). A newer-schema block is returned
// verbatim (forward-compat preservation).
std::string SerializeUserLanguages(const std::vector<UserLanguage>& languages,
                                   const std::string& forward_compat_json) {
    if (!forward_compat_json.empty()) {
        return forward_compat_json;
    }
    if (languages.empty()) {
        return "[]";
    }
    std::ostringstream ss;
    ss << "[\n";
    for (std::size_t i = 0; i < languages.size(); ++i) {
        const UserLanguage& language = languages[i];
        ss << "    {\n";
        ss << "      \"native_name\": \"" << EscapeJsonString(language.native_name) << "\",\n";
        ss << "      \"english_name\": \"" << EscapeJsonString(language.english_name) << "\",\n";
        ss << "      \"code\": \"" << EscapeJsonString(language.code) << "\",\n";
        ss << "      \"script\": \"" << EscapeJsonString(UserLanguageScriptToken(language.script_mask))
           << "\",\n";
        ss << "      \"probes\": ";
        if (language.probes.empty()) {
            ss << "[]";
        } else {
            ss << "[\n";
            for (std::size_t p = 0; p < language.probes.size(); ++p) {
                const UserLanguageProbe& probe = language.probes[p];
                ss << "        {\"engine\": \"" << EscapeJsonString(probe.engine)
                   << "\", \"model\": \"" << EscapeJsonString(probe.model)
                   << "\", \"status\": \"" << ProbeStatusToken(probe.status)
                   << "\", \"override\": \"" << ProbeStatusToken(probe.override_status)
                   << "\", \"checked_at\": \"" << EscapeJsonString(probe.checked_at)
                   << "\", \"evidence\": \"" << EscapeJsonString(probe.evidence) << "\"}"
                   << (p + 1 < language.probes.size() ? "," : "") << "\n";
            }
            ss << "      ]";
        }
        ss << "\n    }" << (i + 1 < languages.size() ? "," : "") << "\n";
    }
    ss << "  ]";
    return ss.str();
}

// 261122_0001 B-U1 (design-pick §1): the "openai_profiles" writer for a
// NON-EMPTY library; the caller gates on that (an empty-but-touched library is
// emitted by the caller as an explicit [], 261122_0001 fix-A1 R1-12, never
// through this function). The entry shape is name + the 6-field openai block
// in the block's own field order + the 261128_0001 temperature pair, so an
// entry differs from the active block only by the extra name line. Key
// material is emitted as the same opaque dpapi/sha256 pair as the active
// block, never cleartext and never any other field.
std::string SerializeOpenAiProfiles(const std::vector<OpenAiProfile>& profiles) {
    std::ostringstream ss;
    ss << "[\n";
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        const OpenAiProfile& profile = profiles[i];
        ss << "    {\n";
        ss << "      \"name\": \"" << EscapeJsonString(profile.name) << "\",\n";
        ss << "      \"base_url\": \"" << EscapeJsonString(profile.cfg.base_url) << "\",\n";
        ss << "      \"model\": \"" << EscapeJsonString(profile.cfg.model) << "\",\n";
        ss << "      \"reasoning_effort\": \"" << EscapeJsonString(profile.cfg.reasoning_effort)
           << "\",\n";
        ss << "      \"api_key_dpapi\": \"" << EscapeJsonString(profile.cfg.api_key_dpapi)
           << "\",\n";
        ss << "      \"api_key_sha256\": \"" << EscapeJsonString(profile.cfg.api_key_sha256)
           << "\",\n";
        ss << "      \"http_consent_given\": "
           << (profile.cfg.http_consent_given ? "true" : "false") << ",\n";
        // 261128_0001: the entry's own temperature pair, ALWAYS emitted (the
        // sticky-key policy of this entry shape), so a stored profile carries
        // its values across save/load; a pre-261128_0001 reader ignores both
        // keys (ApplyOpenAiConfigPair has no branch for them) and a
        // pre-261128_0001 entry reads as the compile-time defaults.
        ss << "      \"send_temperature\": "
           << (profile.send_temperature ? "true" : "false") << ",\n";
        ss << "      \"temperature\": " << profile.temperature;
        // 261203_0001 SP-1: the entry's own system-prompt pair, emitted ONLY
        // while the scope is non-inherit (the fold-gated discipline), so a
        // pre-SP-1 entry keeps its historical shape and round-trips
        // byte-identically. Empty is custom+"" on the wire; Builtin carries
        // the override token alone.
        if (profile.prompt.mode == SystemPromptMode::Custom ||
            profile.prompt.mode == SystemPromptMode::Empty) {
            ss << ",\n      \"system_prompt\": \"" << EscapeJsonString(profile.prompt.text)
               << "\",\n      \"system_prompt_override\": \"custom\"";
        } else if (profile.prompt.mode == SystemPromptMode::Builtin) {
            ss << ",\n      \"system_prompt_override\": \"builtin\"";
        }
        ss << "\n";
        ss << "    }" << (i + 1 < profiles.size() ? "," : "") << "\n";
    }
    ss << "  ]";
    return ss.str();
}

} // namespace

std::string UserLanguageStoredName(const UserLanguage& language) {
    return language.english_name.empty() ? language.native_name : language.english_name;
}

const UserLanguage* FindUserLanguage(const std::vector<UserLanguage>& languages,
                                     std::string_view token) {
    const std::string_view trimmed = TrimAsciiSpaceView(token);
    if (trimmed.empty()) {
        return nullptr;
    }
    for (const UserLanguage& language : languages) {
        if (language.native_name.empty()) {
            continue;
        }
        if (EqualsIgnoreCaseAscii<char>(UserLanguageStoredName(language), trimmed) ||
            EqualsIgnoreCaseAscii<char>(language.native_name, trimmed) ||
            EqualsIgnoreCaseAscii<char>(language.english_name, trimmed) ||
            (!language.code.empty() && EqualsIgnoreCaseAscii<char>(language.code, trimmed))) {
            return &language;
        }
    }
    return nullptr;
}

std::string UserLanguageEngineId(LanguageEngine engine) {
    switch (engine) {
        case LanguageEngine::Google: return "google";
        case LanguageEngine::OpenAi: return "openai";
        case LanguageEngine::UserGguf: return "user_gguf";
        case LanguageEngine::HyMt2:
        case LanguageEngine::Auto:
            return {}; // D7: the local built-in engine has no custom row and no probe
    }
    return {};
}

std::string UserLanguageScriptToken(std::uint32_t script_mask) {
    std::string token;
    for (const ScriptTokenEntry& entry : kScriptTokens) {
        if ((script_mask & entry.bit) == 0) {
            continue;
        }
        if (!token.empty()) {
            token.push_back('+');
        }
        token += entry.token;
    }
    return token;
}

std::uint32_t UserLanguageScriptMaskFromToken(std::string_view token) {
    std::uint32_t mask = 0;
    std::string_view rest = TrimAsciiSpaceView(token);
    while (!rest.empty()) {
        const std::size_t plus = rest.find('+');
        const std::string_view part = TrimAsciiSpaceView(rest.substr(0, plus));
        for (const ScriptTokenEntry& entry : kScriptTokens) {
            if (EqualsIgnoreCaseAscii<char>(part, entry.token)) {
                mask |= entry.bit;
                break;
            }
        }
        if (plus == std::string_view::npos) {
            break;
        }
        rest = TrimAsciiSpaceView(rest.substr(plus + 1));
    }
    return mask;
}

std::uint32_t InferUserLanguageScript(std::string_view native_name) {
    const std::string_view trimmed = TrimAsciiSpaceView(native_name);
    if (trimmed.empty()) {
        return 0; // fail-open: nothing to classify
    }
    // Reuses the app's single script classifier (smart_bypass predicates via
    // win32_input.hpp's mask), so a name is classified exactly like captured
    // text. Mixed names OR their classes instead of guessing one; a name with
    // no script character at all (digits/punctuation) yields 0.
    return ScriptMaskOfText(ToUtf16(trimmed));
}

std::vector<LocaleLanguageName> EnumerateSystemLocaleLanguages() {
    std::vector<LocaleLanguageName> entries;
    entries.reserve(256);
    ::EnumSystemLocalesEx(&CollectLocaleLanguageName, LOCALE_ALL,
                          reinterpret_cast<LPARAM>(&entries), nullptr);
    return entries;
}

std::string ResolveCodeFromLocaleLanguages(std::string_view native_name,
                                           std::string_view english_name,
                                           const std::vector<LocaleLanguageName>& entries) {
    const std::string_view native_trimmed = TrimAsciiSpaceView(native_name);
    const std::string_view english_trimmed = TrimAsciiSpaceView(english_name);
    if (native_trimmed.empty() && english_trimmed.empty()) {
        return {}; // blank never matches a blank/unnamed locale entry
    }
    for (const LocaleLanguageName& entry : entries) {
        const std::string_view entry_english = TrimAsciiSpaceView(entry.english);
        const std::string_view entry_native = TrimAsciiSpaceView(entry.native);
        const bool matches =
            (!native_trimmed.empty() &&
             (EqualsIgnoreCaseAscii<char>(entry_native, native_trimmed) ||
              EqualsIgnoreCaseAscii<char>(entry_english, native_trimmed))) ||
            (!english_trimmed.empty() &&
             (EqualsIgnoreCaseAscii<char>(entry_native, english_trimmed) ||
              EqualsIgnoreCaseAscii<char>(entry_english, english_trimmed)));
        if (!matches) {
            continue;
        }
        const std::string code = RegistryCodeFromLocaleName(entry.locale);
        if (!code.empty()) {
            return code; // a name-matched locale whose primary subtag is a registry row
        }
    }
    return {};
}

UserLanguageResolution ResolveUserLanguageCode(std::string_view native_name,
                                              std::string_view english_name,
                                              LocaleLanguageSource locale_source) {
    UserLanguageResolution resolution;
    // Stage 1 (D5): the alias matrix, EXACT matches only. Prefix/substring are
    // the picker's search affordance; resolving a typo to a language the user
    // did not name would be worse than leaving the entry free-form.
    const std::string_view candidates[] = {TrimAsciiSpaceView(native_name),
                                           TrimAsciiSpaceView(english_name)};
    const std::vector<const LanguageInfo*>& pool = AllTargetView();
    for (const std::string_view candidate : candidates) {
        if (candidate.empty()) {
            continue;
        }
        const std::vector<LanguageSearchHit> hits = SearchLanguages(candidate, pool);
        for (const LanguageSearchHit& hit : hits) {
            // 261116_0003 P9a fix PR9-02: AliasTier::None is the empty-query
            // "unfiltered pool" row, not a match. A candidate that FOLDS to
            // empty (ZWSP-only U+200B, NBSP-only U+00A0) lands in that branch
            // and would otherwise resolve to the first pool row; the picker's
            // no-filter affordance stays untouched (SearchLanguages itself is
            // not changed).
            if (hit.match != AliasMatchKind::Exact || hit.tier == AliasTier::None ||
                hit.language == nullptr) {
                continue;
            }
            resolution.code = hit.language->code;
            resolution.english_name = hit.language->name_en;
            resolution.from_alias = true;
            return resolution;
        }
    }
    // Stage 2 (D5): the installed system locale names.
    if (locale_source != nullptr) {
        const std::string code = ResolveCodeFromLocaleLanguages(native_name, english_name,
                                                                locale_source());
        if (!code.empty()) {
            const LanguageInfo* row = FindLanguageByCode(code);
            resolution.code = code;
            resolution.english_name = row != nullptr ? row->name_en : std::string();
            resolution.from_locale = true;
            return resolution;
        }
    }
    // Stage 3: no code. Legal D5 outcome: the free-form engines can still serve
    // the language, Google cannot (BuildLanguageMenuView enforces that).
    return resolution;
}

UserLanguageResolution ResolveUserLanguageCode(std::string_view native_name,
                                              std::string_view english_name) {
    return ResolveUserLanguageCode(native_name, english_name, &EnumerateSystemLocaleLanguages);
}

// 261116_0003 P9a fix2 PR10-05: the D5 ladder's locale stage is injectable (the
// same seam ResolveUserLanguageCode already exposes), so the PR9-07 English
// back-fill pin resolves a stage-2-only name deterministically instead of
// depending on which locales this machine happens to have installed.
UserLanguage MakeUserLanguage(std::string_view native_name, std::string_view english_name) {
    return MakeUserLanguage(native_name, english_name, &EnumerateSystemLocaleLanguages);
}

UserLanguage MakeUserLanguage(std::string_view native_name,
                              std::string_view english_name,
                              LocaleLanguageSource locale_source) {
    UserLanguage language;
    // 261116_0003 P9a fix PR9-03: the typed fields are sanitized + capped at
    // the build choke point, exactly like the parse path (both paths feed the
    // stored form the prompt injects).
    language.native_name =
        CleanUserLanguageField(TrimAsciiSpaceView(native_name), kMaxUserLanguageNameBytes);
    language.english_name =
        CleanUserLanguageField(TrimAsciiSpaceView(english_name), kMaxUserLanguageNameBytes);
    if (language.native_name.empty()) {
        return language; // callers reject it (no required field)
    }
    const UserLanguageResolution resolution =
        ResolveUserLanguageCode(language.native_name, language.english_name, locale_source);
    language.code = resolution.code;
    if (!language.code.empty() && language.english_name.empty() &&
        !resolution.english_name.empty()) {
        // The stored form is what the prompt injects; the English template must
        // receive an English name (Task 1: native-script names caused
        // code-switching in the small local model). Filling the resolved
        // registry name keeps that guarantee without asking the user for it.
        // 261116_0003 P9a fix PR9-07: the back-fill covers the locale-fallback
        // stage too, not only the alias matrix (a native-script name that
        // resolves via a system locale kept its native stored name before).
        language.english_name = resolution.english_name;
    }
    language.script_mask = InferUserLanguageScript(language.native_name);
    if (language.script_mask == 0 && !language.code.empty()) {
        language.script_mask = ScriptMaskForLanguageCode(language.code);
    }
    return language;
}

namespace {

// 261116_0003 P9b-3 PR9-11: the spellings the app itself uses for its AUTO row
// are reserved. Creation refuses them because such an entry is offered by the
// free-form menus but refused by the planner (offers=1 / valid=0 - a dead menu
// row). The table is the AUTO registry row's two names plus its code word, so a
// rename of that row must be mirrored here; the P9b-3 suite pins the equality
// against kAllLanguages.
constexpr const char* kReservedUserLanguageNames[] = {
    "Auto Detect",  // LanguageInfo::name_en of the AUTO row
    "AUTO",         // LanguageInfo::code of the AUTO row
    "자동 감지",     // LanguageInfo::name_native of the AUTO row
};

bool IsReservedUserLanguageName(std::string_view candidate) {
    const std::string_view trimmed = TrimAsciiSpaceView(candidate);
    if (trimmed.empty()) {
        return false;
    }
    for (const char* reserved : kReservedUserLanguageNames) {
        if (EqualsIgnoreCaseAscii<char>(trimmed, reserved)) {
            return true;
        }
    }
    return false;
}

// 261116_0003 P9b-3: the write seam's own cleaning, identical to what
// MakeUserLanguage applies to the two typed fields (sanitize + trim + byte
// cap). Applied by every locked mutator, so a hand-built UserLanguage cannot
// bypass the storage-side strip/cap the dialog path already inherits.
void CleanUserLanguageNamesAtWrite(UserLanguage& language) {
    language.native_name =
        CleanUserLanguageField(TrimAsciiSpaceView(language.native_name),
                               kMaxUserLanguageNameBytes);
    language.english_name =
        CleanUserLanguageField(TrimAsciiSpaceView(language.english_name),
                               kMaxUserLanguageNameBytes);
}

} // namespace

// 261116_0003 P9b-3 PR9-11 (creation-time refusal; contract in config.hpp):
// reserved AUTO spellings first, then registry/user duplicates. The order is
// load-bearing - "AUTO" is also the AUTO registry row's code, so a duplicate
// check first would report the reserved spelling as an ordinary duplicate and
// the dialog would render the wrong reason.
UserLanguageNameVerdict ValidateUserLanguageName(std::string_view native_name,
                                                 std::string_view english_name,
                                                 const std::vector<UserLanguage>& existing,
                                                 std::size_t ignore_index) {
    // The same folding the sanitizer/storage path applies, so a name that only
    // becomes a reserved spelling after the invisible/control strip (or after
    // trimming) is refused too.
    UserLanguage candidate;
    candidate.native_name = CleanUserLanguageField(TrimAsciiSpaceView(native_name),
                                                  kMaxUserLanguageNameBytes);
    candidate.english_name = CleanUserLanguageField(TrimAsciiSpaceView(english_name),
                                                    kMaxUserLanguageNameBytes);
    const std::string_view spellings[] = {candidate.native_name, candidate.english_name};

    for (const std::string_view spelling : spellings) {
        if (IsReservedUserLanguageName(spelling)) {
            return UserLanguageNameVerdict::Reserved;
        }
    }
    for (const std::string_view spelling : spellings) {
        if (spelling.empty()) {
            continue;
        }
        // User side: the same four-spelling lookup the menus dispatch with. A
        // hit that IS the entry being updated is that entry's own current name
        // (a no-op rename), not a duplicate; the FIRST hit wins otherwise,
        // exactly like every other user-language lookup in the app.
        const UserLanguage* hit = FindUserLanguage(existing, spelling);
        if (hit != nullptr &&
            (ignore_index >= existing.size() || hit != &existing[ignore_index])) {
            return UserLanguageNameVerdict::Duplicate;
        }
        // Registry side: the stored (English) name, the native name and the
        // code row - the three spellings BuildLanguageMenuView resolves a user
        // entry against. An unmatched name is NOT an AUTO fallback here
        // (NormalizeLanguageCode would map it to AUTO and refuse everything),
        // hence the two specific lookups.
        if (FindLanguageByName(spelling) != nullptr ||
            FindLanguageByCode(spelling) != nullptr) {
            return UserLanguageNameVerdict::Duplicate;
        }
    }
    return UserLanguageNameVerdict::Accepted;
}

ProbeEvaluation EvaluateProbeResult(std::string_view input_sentence,
                                   std::string_view output_text,
                                   std::uint32_t expected_script_mask) {
    ProbeEvaluation evaluation;
    const std::string_view input_trimmed = TrimAsciiSpaceView(input_sentence);
    const std::string_view output_trimmed = TrimAsciiSpaceView(output_text);

    evaluation.non_empty = !output_trimmed.empty();
    evaluation.differs = !input_trimmed.empty() && output_trimmed != input_trimmed;
    if (evaluation.non_empty) {
        evaluation.detected_mask = ScriptMaskOfText(ToUtf16(output_trimmed));
    }
    // Check 3 fails OPEN when the expected script is unknown (inference is
    // best-effort by D5): the two content checks still decide, and the evidence
    // records "script=na" so the UI can say the check was unavailable.
    evaluation.script_ok =
        (expected_script_mask == 0) || ((evaluation.detected_mask & expected_script_mask) != 0);

    // Shape-only evidence: check bits plus script NAMES, never the probe text or
    // the model output (no user content, no PII, no prompt echo in the log line
    // P9b may surface).
    std::string evidence = "nonempty=";
    evidence += evaluation.non_empty ? "1" : "0";
    evidence += " differs=";
    evidence += evaluation.differs ? "1" : "0";
    evidence += " script=";
    if (expected_script_mask == 0) {
        evidence += "na";
    } else {
        evidence += evaluation.script_ok ? "1" : "0";
    }
    const std::string expected_token = UserLanguageScriptToken(expected_script_mask);
    const std::string detected_token = UserLanguageScriptToken(evaluation.detected_mask);
    evidence += " expected=";
    evidence += expected_token.empty() ? "-" : expected_token;
    evidence += " detected=";
    evidence += detected_token.empty() ? "-" : detected_token;

    if (input_trimmed.empty()) {
        // Internal-invariant breach (the probe sentence is a constant): report
        // it instead of pretending the output differed from "nothing".
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=noinput";
    } else if (!evaluation.non_empty) {
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=empty";
    } else if (!evaluation.differs) {
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=echo";
    } else if (!evaluation.script_ok) {
        evaluation.status = UserLanguageProbeStatus::Unsupported;
        evidence += " reason=script";
    } else {
        evaluation.status = UserLanguageProbeStatus::Supported;
    }
    evaluation.evidence = std::move(evidence);
    return evaluation;
}

// 261116_0003 P9b-3 PR10-07: the single canonicalisation point for a probe
// cache key. Both fields are cleaned exactly like the load path
// (CapUserLanguageField; the engine id is also trimmed, as on load), so the
// free record verbs, the AppConfig write verbs and the parser all agree on the
// same slot for the same logical key.
UserLanguageProbeKey MakeUserLanguageProbeKey(std::string_view engine,
                                              std::string_view model) {
    UserLanguageProbeKey key;
    key.engine =
        CapUserLanguageField(TrimAsciiSpaceView(engine), kMaxUserLanguageProbeEngineBytes);
    key.model = CapUserLanguageField(model, kMaxUserLanguageProbeModelBytes);
    return key;
}

// 261116_0003 P9b-3 F-1 (R15-10): the READ seam canonicalises too. PR10-07 made
// every WRITE address the capped slot, but this reader still compared the RAW
// arguments, and the model half reaches every caller uncapped (openai.model at
// config.cpp:665 and the user-.gguf registry id at :3437 parse without a cap).
// An over-cap model therefore recorded its verdict in a slot no lookup could
// find: the first-use probe re-fired on every pick (one engine call per pick
// against the user's quota) and no badge/manager row could show the verdict.
// Reading through the SAME key builder as the writers closes that split. This is
// the single accessor behind all three read surfaces (tray badge, manager
// dialog, runner trigger) and behind the write verbs' own capacity checks, so no
// caller needs to know the cap.
const UserLanguageProbe* FindUserLanguageProbe(const UserLanguage& language,
                                               std::string_view engine,
                                               std::string_view model) {
    // Idempotent by construction: CapUserLanguageField returns an in-cap string
    // unchanged and TrimAsciiSpaceView trims to a fixed point, so the write
    // verbs' already-canonical calls (config.cpp:3236/3268 -> :3241/:3273) still
    // address the very slot they just canonicalised.
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    for (const UserLanguageProbe& probe : language.probes) {
        if (probe.engine == key.engine && probe.model == key.model) {
            return &probe;
        }
    }
    return nullptr;
}

UserLanguageProbeStatus EffectiveUserLanguageProbeStatus(const UserLanguageProbe& probe) {
    if (probe.override_status == UserLanguageProbeStatus::Supported ||
        probe.override_status == UserLanguageProbeStatus::Unsupported) {
        return probe.override_status; // D6: the user is the final authority
    }
    return probe.status;
}

UserLanguageProbeStatus DisplayUserLanguageProbeStatus(const UserLanguageProbe& probe) {
    if (probe.override_status == UserLanguageProbeStatus::Supported ||
        probe.override_status == UserLanguageProbeStatus::Unsupported) {
        return UserLanguageProbeStatus::UserOverridden;
    }
    if (probe.status == UserLanguageProbeStatus::Checking) {
        return UserLanguageProbeStatus::Checking;
    }
    return probe.status;
}

void RecordUserLanguageProbeResult(UserLanguage& language,
                                   std::string_view engine,
                                   std::string_view model,
                                   const ProbeEvaluation& evaluation,
                                   std::string_view checked_at) {
    UserLanguageProbe* probe = UpsertProbe(language, engine, model);
    if (probe == nullptr) {
        return;
    }
    probe->status = (evaluation.status == UserLanguageProbeStatus::Supported)
                        ? UserLanguageProbeStatus::Supported
                        : UserLanguageProbeStatus::Unsupported;
    // 261116_0003 P9b-3 PR10-07: the runtime record seam caps what it stores.
    // The load path already caps at parse (PR9-05); nothing capped a live call,
    // so a caller-supplied evidence string or stamp could grow the block past
    // the field budget the schema documents.
    probe->evidence =
        CapUserLanguageField(evaluation.evidence, kMaxUserLanguageProbeEvidenceBytes);
    probe->checked_at = CapUserLanguageField(TrimAsciiSpaceView(checked_at),
                                             kMaxUserLanguageProbeCheckedAtBytes);
    // 261116_0003 P9a fix PR9-06: a probe run never retires the user's answer.
    // The override is the final authority (D6); the automatic first-use pass
    // fires only when no verdict AND no override exists, so reaching this
    // point with an override set is an explicit re-test whose verdict the
    // user may still overrule. Only a stale non-override entry takes the
    // fresh verdict's implicit retirement (already Unknown -> no-op here).
    if (probe->override_status != UserLanguageProbeStatus::Supported &&
        probe->override_status != UserLanguageProbeStatus::Unsupported) {
        probe->override_status = UserLanguageProbeStatus::Unknown;
    }
}

void RecordUserLanguageProbeOverride(UserLanguage& language,
                                     std::string_view engine,
                                     std::string_view model,
                                     UserLanguageProbeStatus status,
                                     std::string_view checked_at) {
    if (status != UserLanguageProbeStatus::Supported &&
        status != UserLanguageProbeStatus::Unsupported) {
        return; // an override is an ANSWER, not a state
    }
    UserLanguageProbe* probe = UpsertProbe(language, engine, model);
    if (probe == nullptr) {
        return;
    }
    probe->override_status = status;
    // 261116_0003 P9b-3 PR10-07: same write-seam cap as the result verb.
    probe->checked_at = CapUserLanguageField(TrimAsciiSpaceView(checked_at),
                                             kMaxUserLanguageProbeCheckedAtBytes);
}

void ClearUserLanguageProbeOverride(UserLanguage& language,
                                    std::string_view engine,
                                    std::string_view model) {
    for (UserLanguageProbe& probe : language.probes) {
        if (probe.engine == engine && probe.model == model) {
            probe.override_status = UserLanguageProbeStatus::Unknown;
            return;
        }
    }
}

// 261116_0003 P9b-3: ISO-8601 UTC in the documented wire form
// ("YYYY-MM-DDTHH:MM:SSZ"). GetSystemTime is already UTC, so no timezone or
// DST conversion is involved; the buffer is fixed and the result is 20 bytes,
// inside kMaxUserLanguageProbeCheckedAtBytes by construction.
std::string UserLanguageProbeTimestampNowUtc() {
    SYSTEMTIME st = {};
    ::GetSystemTime(&st);
    char buffer[24] = {};
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
    return std::string(buffer);
}

// ---- 261116_0003 P9c-1a: declared-language canonical form + the publish seam ----
// (contract at the declaration block above GetLanguagesForEngine in config.hpp)

std::string CanonicalOpenAiDeclaredLanguage(std::string_view token) {
    // The INPUT token is a human spelling (a code, an English name such as
    // "Chinese Traditional" or a native name), so it is bounded generously -
    // just enough that a hand-edited multi-megabyte string never reaches the
    // name matcher. The PERSISTED form is a registry code and is separately
    // held to kMaxOpenAiDeclaredLanguageCodeBytes below.
    constexpr std::size_t kMaxDeclarationTokenBytes = 64;
    const std::string_view trimmed = TrimAsciiSpaceView(token);
    if (trimmed.empty() || trimmed.size() > kMaxDeclarationTokenBytes) {
        return std::string();
    }
    const LanguageInfo* row = FindLanguageByCode(trimmed);
    if (row == nullptr) {
        row = FindLanguageByName(trimmed);
    }
    if (row == nullptr || row->code == "AUTO") {
        return std::string(); // unknown, or the source-only marker: not declarable
    }
    if (row->code.size() > kMaxOpenAiDeclaredLanguageCodeBytes) {
        return std::string(); // defensive: no registry code is that long
    }
    return row->code;
}

std::vector<std::string> SanitizeOpenAiDeclaredLanguages(
    const std::vector<std::string>& declared) {
    std::vector<std::string> wanted; // canonical, declaration order, first-wins
    wanted.reserve(declared.size());
    for (const std::string& token : declared) {
        std::string code = CanonicalOpenAiDeclaredLanguage(token);
        if (code.empty()) {
            continue; // unknown / AUTO / over-long: dropped, never an error
        }
        if (std::find(wanted.begin(), wanted.end(), code) == wanted.end()) {
            wanted.push_back(std::move(code));
        }
    }
    // REGISTRY order, not declaration order: the persisted bytes and the menus
    // are a function of the SET alone, so a hand-reordered config.json or a
    // re-saved untouched declaration produces identical output. AUTO is skipped
    // by the loop below (the view filter keeps it separately).
    std::vector<std::string> canonical;
    canonical.reserve(wanted.size());
    for (const LanguageInfo& row : kAllLanguages) {
        if (row.code == "AUTO") {
            continue;
        }
        if (std::find(wanted.begin(), wanted.end(), row.code) != wanted.end()) {
            if (canonical.size() >= kMaxOpenAiDeclaredLanguages) {
                break; // defensive cap; the registry itself is the real bound
            }
            canonical.push_back(row.code);
        }
    }
    return canonical;
}

std::vector<std::string> PublishOpenAiDeclaredLanguages(
    const std::vector<std::string>& declared) {
    std::vector<std::string> canonical = SanitizeOpenAiDeclaredLanguages(declared);
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (canonical == state.codes) {
        return canonical; // same set: the cached views are already correct
    }
    state.codes = canonical;
    ++state.generation;
    return canonical;
}

bool OpenAiLanguagesDeclared() {
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    return !state.codes.empty();
}

bool OpenAiLanguageDeclared(std::string_view code) {
    OpenAiDeclaredLanguageState& state = OpenAiDeclaredLanguageSnapshot();
    std::lock_guard<std::mutex> lock(state.mutex);
    return IsOpenAiLanguageDeclaredLocked(state, code);
}

// ---- 261122_0001 B-U1: the pure profile helpers (design-pick §7) -----------
// i18n-independent by contract: the dialog unit derives the name template from
// StringId::OpenAiProfileNameTemplate at SAVE time, while the LOAD path's
// migration synthesis uses the fixed kOpenAiMigrationNameTemplate below. These
// helpers take base_url / model as DATA: control/bidi stripping is the
// dialog's sanitize-before-save duty, not done here.

namespace {

// ASCII fold for the DNS-label abbreviation (hostnames are case-insensitive).
// IP literals and punycode carry no uppercase by construction and pass
// through; a non-ASCII byte passes through untouched (UTF-8 continuation
// bytes are >= 0x80, outside the 'A'-'Z' range).
std::string AsciiLowerOpenAiLabel(std::string_view label) {
    std::string out(label);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool IsAllAsciiDigits(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

// IPv4 heuristic: only digits and dots with at least one of each. The exact
// quad validator is unnecessary — a number-and-dots hostname is displayed
// whole either way, which is the IP branch's whole purpose (the second-to-
// last label of "192.168.0.10" would be the meaningless "0").
bool LooksLikeIPv4OpenAiHost(std::string_view host) {
    bool has_digit = false;
    for (const char c : host) {
        if (c >= '0' && c <= '9') {
            has_digit = true;
        } else if (c != '.') {
            return false;
        }
    }
    return has_digit && host.find('.') != std::string_view::npos;
}

// The FIXED migration template (the en form of the OpenAiProfileNameTemplate
// i18n string). The load-path synthesis must be DETERMINISTIC — the same
// input file always yields the same library — so it cannot follow the UI
// locale the way the dialog's save-time derivation does (design-pick §7).
constexpr std::string_view kOpenAiMigrationNameTemplate = "{h} / {m}";

} // namespace

std::string OpenAiHostAbbrev(std::string_view base_url) {
    // 1. Authority extraction: scheme://[userinfo@]host[:port][/path][?query].
    std::string_view rest = base_url;
    const std::size_t scheme = rest.find("://");
    if (scheme != std::string_view::npos) {
        rest.remove_prefix(scheme + 3);
    }
    // A relative reference ("/v1/...", "?x=1", empty) carries no host at all.
    if (rest.empty() || rest.front() == '/' || rest.front() == '?') {
        return {};
    }
    const std::size_t delim = rest.find_first_of("/?");
    std::string_view authority = rest.substr(0, delim);
    const std::size_t at = authority.rfind('@');
    if (at != std::string_view::npos) {
        authority.remove_prefix(at + 1);
    }
    if (authority.empty()) {
        return {};
    }
    // 2. Host extraction: an [v6] literal keeps its brackets (the design-pick
    // table pins "[::1]"); a single colon followed by all digits is a port;
    // multiple colons are an unbracketed v6 tail that cannot be split
    // reliably, so the whole thing is kept.
    std::string host;
    if (authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) {
            return {}; // malformed literal: no host
        }
        host = std::string(authority.substr(0, close + 1));
    } else {
        std::string_view candidate = authority;
        const std::size_t colon = candidate.rfind(':');
        if (colon != std::string_view::npos && candidate.find(':') == colon &&
            IsAllAsciiDigits(candidate.substr(colon + 1))) {
            candidate = candidate.substr(0, colon);
        }
        host = std::string(candidate);
    }
    if (host.empty()) {
        return {};
    }
    if (host.size() > 1 && host.back() == '.') {
        host.pop_back(); // one trailing root dot is trivia, not a label
    }
    // 3. Abbreviation: a multi-label DNS hostname yields its SECOND-TO-LAST
    // label (the design-pick host token: api.openai.com -> "openai"); a
    // single label or an IP literal yields the whole host.
    std::string abbrev;
    const std::size_t last_dot = host.rfind('.');
    if (last_dot != std::string::npos && last_dot > 0 &&
        !LooksLikeIPv4OpenAiHost(host)) {
        const std::size_t prev_dot = host.rfind('.', last_dot - 1);
        const std::size_t label_start = (prev_dot == std::string::npos) ? 0 : prev_dot + 1;
        abbrev = AsciiLowerOpenAiLabel(host.substr(label_start, last_dot - label_start));
    } else {
        abbrev = AsciiLowerOpenAiLabel(host);
    }
    // 4. Cap: 24 UTF-8 bytes on a code-point boundary; the "…" suffix counts
    // toward the cap, so a truncated form is at most 24 bytes total.
    constexpr std::size_t kMaxOpenAiHostAbbrevBytes = 24;
    if (abbrev.size() <= kMaxOpenAiHostAbbrevBytes) {
        return abbrev;
    }
    constexpr std::string_view kEllipsis = "\xE2\x80\xA6"; // U+2026
    return CapUserLanguageField(abbrev, kMaxOpenAiHostAbbrevBytes - kEllipsis.size()) +
           std::string(kEllipsis);
}

std::string MakeOpenAiProfileName(std::string_view host_abbrev,
                                  std::string_view model,
                                  std::string_view name_template) {
    // The empty-side rules collapse the template entirely (design-pick §7):
    // no connector fragment (" / ") may survive a missing side.
    if (host_abbrev.empty() && model.empty()) {
        return {};
    }
    std::string out;
    if (host_abbrev.empty()) {
        out.assign(model);
    } else if (model.empty()) {
        out.assign(host_abbrev);
    } else {
        out.reserve(name_template.size() + host_abbrev.size() + model.size());
        for (std::size_t i = 0; i < name_template.size();) {
            if (name_template.compare(i, 3, "{h}") == 0) {
                out.append(host_abbrev);
                i += 3;
            } else if (name_template.compare(i, 3, "{m}") == 0) {
                out.append(model);
                i += 3;
            } else {
                out.push_back(name_template[i]);
                ++i;
            }
        }
    }
    return CapUserLanguageField(out, kMaxOpenAiProfileNameBytes);
}

std::string MakeUniqueOpenAiProfileName(const std::vector<OpenAiProfile>& existing,
                                        std::string_view base_name) {
    const auto name_taken = [&existing](std::string_view name) {
        for (const OpenAiProfile& profile : existing) {
            if (profile.name == name) {
                return true;
            }
        }
        return false;
    };
    // The capped base itself is the first candidate (a base within the cap
    // returns unchanged when free).
    std::string candidate = CapUserLanguageField(base_name, kMaxOpenAiProfileNameBytes);
    if (!name_taken(candidate)) {
        return candidate;
    }
    // " (2)", " (3)" … : the suffix is always kept whole — the base is
    // truncated to cap-minus-suffix on a code-point boundary first, so the
    // result can never exceed kMaxOpenAiProfileNameBytes.
    for (int n = 2;; ++n) {
        const std::string suffix = " (" + std::to_string(n) + ")";
        candidate = CapUserLanguageField(base_name, kMaxOpenAiProfileNameBytes - suffix.size());
        candidate.append(suffix);
        if (!name_taken(candidate)) {
            return candidate;
        }
    }
}

std::size_t PlanOpenAiProfileUpsert(const std::vector<OpenAiProfile>& existing,
                                    const OpenAiConfig& candidate_identity) {
    // Storage identity (design-pick item 3): base_url ASCII case-INSENSITIVE
    // (hosts are case-insensitive; the scheme/host case of a hand-typed URL
    // must not fork one logical endpoint into two profiles), model case-
    // SENSITIVE (model ids are opaque tokens — "GPT" and "gpt" are different
    // models to a server).
    for (std::size_t i = 0; i < existing.size(); ++i) {
        if (EqualsIgnoreCaseAscii<char>(existing[i].cfg.base_url,
                                        candidate_identity.base_url) &&
            existing[i].cfg.model == candidate_identity.model) {
            return i;
        }
    }
    return existing.size(); // no match: the caller appends
}

LanguageMenuView BuildLanguageMenuView(LanguageEngine engine,
                                      bool include_auto,
                                      const std::vector<UserLanguage>& user_languages) {
    LanguageMenuView view;
    // D5 "내 언어 group atop CLOUD menus": under engine_type=auto the menus
    // render the Google list (P8b tray idiom: TrayLanguageEngineFor maps the
    // auto row to Google), so the MENU view resolves auto to Google.
    // Deliberately different from GetLanguagesForEngine(Auto) == HyMt2, which
    // is the ROUTING view: menus and routing are two views with two purposes.
    const LanguageEngine menu_engine =
        (engine == LanguageEngine::Auto) ? LanguageEngine::Google : engine;
    const std::vector<const LanguageInfo*>& base = GetLanguagesForEngine(menu_engine, include_auto);
    view.registry.assign(base.begin(), base.end());
    if (menu_engine == LanguageEngine::HyMt2) {
        return view; // D7: official set only - no custom row, no probe
    }
    std::uint32_t required_bit = kLangUserGguf;
    if (menu_engine == LanguageEngine::Google) {
        required_bit = kLangGoogle;
    } else if (menu_engine == LanguageEngine::OpenAi) {
        required_bit = kLangOpenAi;
    }
    for (const UserLanguage& language : user_languages) {
        if (view.user_group.size() >= kMaxUserLanguages) {
            break;
        }
        const std::string stored_name = UserLanguageStoredName(language);
        const std::string_view stored_trimmed = TrimAsciiSpaceView(stored_name);
        if (stored_trimmed.empty()) {
            continue; // unnamed entry: nothing to render
        }
        // 261116_0003 P9a fix PR9-01: the user group dedupes by resolved CODE
        // (the asserted contract: "first occurrence of a code wins"); a
        // code-less (free-form) entry falls back to name-level dedupe. The old
        // stored-name comparison let two same-code entries with different
        // names both render.
        const bool has_code = !language.code.empty();
        bool duplicate = false;
        for (const LanguageMenuRow& existing : view.user_group) {
            if (existing.user == nullptr) {
                continue;
            }
            if (has_code) {
                if (!existing.user->code.empty() &&
                    EqualsIgnoreCaseAscii<char>(existing.user->code, language.code)) {
                    duplicate = true;
                    break;
                }
            } else if (existing.user->code.empty() &&
                       EqualsIgnoreCaseAscii<char>(
                           TrimAsciiSpaceView(UserLanguageStoredName(*existing.user)),
                           stored_trimmed)) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue; // first occurrence of a language wins (config order)
        }
        const LanguageInfo* row =
            language.code.empty() ? nullptr : FindLanguageByCode(language.code);
        if (row != nullptr && row->code == "AUTO") {
            row = nullptr; // auto-detect is never a target language
        }
        if (menu_engine == LanguageEngine::Google &&
            (row == nullptr || (row->engine_mask & required_bit) == 0)) {
            // D5/D6: Google serves only publisher-declared languages. A
            // free-form entry (no code) or a row without the Google bit cannot
            // be offered there - it stays in the free-form engines' menus.
            continue;
        }
        LanguageMenuRow menu_row;
        menu_row.registry = row;
        menu_row.user = &language;
        menu_row.group = LanguageMenuGroup::UserLanguage;
        if (row != nullptr) {
            // A language appears once per menu: the claimed registry row leaves
            // the registry section and moves into "내 언어".
            for (auto it = view.registry.begin(); it != view.registry.end(); ++it) {
                if (*it == row) {
                    view.registry.erase(it);
                    break;
                }
            }
        }
        view.user_group.push_back(menu_row);
    }
    return view;
}

// REQ-208/SEC-1 (session 260911_0002 T3, design 144800 §2.6 option (i)): the
// first-run privacy gate is exactly the negation of the persisted ack record.
// main.cpp fires the blocking MessageBoxW when this returns true and only then
// constructs the TranslationManager / starts worker+hook threads, so translation
// serving is gated on the notice by construction (light-gate 165600 Q4:
// "disclosure BEFORE any translation"). The predicate lives here, decoupled
// from the MessageBox, so TestReq208PrivacyNoticeGate pins it headlessly.
bool PrivacyNoticeOutstanding(bool privacy_notice_shown) {
    return !privacy_notice_shown;
}

namespace {

// True when `joined` (already lexically normalised) stays inside `base`
// (already normalised). Same containment rule IsValidModelPath applies at
// validation time, so absolutizing a relative path here cannot silently widen
// the path-traversal guard that commit 46ff978 (M3 security) introduced.
//
// A6/W3 (session 260910_0007): the former file-local LowerPathAscii mirror of
// engine.cpp's LowerAscii is removed; the containment expression (itself a
// byte-identical twin of IsValidModelPath's) now lives once in
// IsPathContainedIgnoreCaseAscii (unicode_utils.hpp). Fold-equivalence:
// LowerPathAscii ran std::tolower under this project's default "C" CRT locale
// (no setlocale call exists anywhere in src/), where tolower maps only
// 'A'-'Z' with +32 and passes high bytes (>= 0x80, e.g. UTF-8 lead/continuation
// bytes) through unchanged — exactly the shared template's fold set, so the
// comparison result is unchanged for every input (REF-3.1 precedent).
bool PathInsideBase(const std::filesystem::path& joined,
                    const std::filesystem::path& base) {
    const std::string j = joined.generic_string();
    const std::string b = base.generic_string();
    return IsPathContainedIgnoreCaseAscii<char>(j, b);
}

} // namespace

// REQ-R11 (audit §4 M3): directory of the running executable. Shared seam for
// GetDefaultConfigPath() and ResolveModelPath(): anything launched with a CWD
// that is NOT the install directory (Run-registry autostart uses
// C:\Windows\System32) must anchor relative paths here, never at the CWD.
std::filesystem::path GetExecutableDir() {
    wchar_t exe_path[MAX_PATH] = {0};
    const DWORD n = ::GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::filesystem::path dir = std::filesystem::path(exe_path).parent_path();
        if (!dir.empty()) {
            return dir;
        }
    }
    // Fallback only when the module-path query itself fails (or truncates):
    // the previous CWD-based behavior. current_path() can also fail; return an
    // empty path rather than throwing so callers can detect "no anchor".
    std::error_code ec;
    std::filesystem::path cwd = std::filesystem::current_path(ec);
    return ec ? std::filesystem::path{} : cwd;
}

// REQ-R11 (audit §4 M3): pure path arithmetic, no disk access (see header doc).
// UTF-8 in, UTF-8 out: the raw strings are widened via the repo's CP_UTF8
// ToUtf16 seam, joined in the wide domain (where the exe directory is already
// lossless from GetModuleFileNameW), and folded back with ToUtf8. This matches
// how TranslationManager/llama.cpp consume the path (UTF-8 std::string) and
// never reintroduces a lossy ANSI-code-page conversion.
std::string ResolveModelPath(std::string_view raw_path,
                             std::string_view base_dir) {
    if (raw_path.empty()) {
        return {};
    }

    const std::filesystem::path raw{ToUtf16(raw_path)};
    if (raw.is_absolute()) {
        // Absolute paths define their own location; only collapse '.'/'..'.
        return ToUtf8(raw.lexically_normal().native());
    }

    std::filesystem::path base;
    if (!base_dir.empty()) {
        base = std::filesystem::path{ToUtf16(base_dir)}.lexically_normal();
    } else {
        base = GetExecutableDir().lexically_normal();
    }
    if (base.empty()) {
        // No anchor available (module path AND CWD both unresolvable): keep the
        // legacy CWD-relative meaning instead of inventing a wrong directory.
        return ToUtf8(raw.lexically_normal().native());
    }

    const std::filesystem::path joined = (base / raw).lexically_normal();
    if (!PathInsideBase(joined, base)) {
        // '..' escape: DO NOT hand back an absolute path outside the install
        // directory (that would launder a traversal past IsValidModelPath's
        // containment rule). Return the collapsed relative path so validation
        // still sees a relative path and rejects it fail-closed.
        return ToUtf8(raw.lexically_normal().native());
    }
    return ToUtf8(joined.native());
}

// REQ-029-B: config 단일 진실 경로. 설치본(Program Files, BUILTIN\Users:RX)에서는
// exe-dir 쓰기가 불가하므로 %LOCALAPPDATA%\Emebalachat\config.json으로 통일한다.
// 실패 시 empty 반환 → 호출자(GetDefaultConfigPath)가 exe-dir 폐백.
std::filesystem::path AppConfig::GetLocalAppDataConfigPath() {
    PWSTR known = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known))) {
        result = std::filesystem::path(known) / "Emebalachat" / "config.json";
        ::CoTaskMemFree(known);
    }
    return result;  // 실패 시 empty → 호출자가 exe-dir 폐백
}

namespace {

// R1-13 (code review mimoflash F-04): preserve a config.json the parser
// REJECTED, before anything can overwrite it. FromJsonString leaves every field
// at its default when it fails, and wWinMain's unconditional exit save then
// atomically replaces the user's document with those defaults, so a hand-edited
// setting would be unrecoverable. Copy the ORIGINAL bytes once, as a sibling:
//   config.json -> config.json.bak
// Rules: an existing .bak is never overwritten (an older rescue copy is never
// clobbered by a newer malformation), and a healthy load never reaches this
// function, so a normal config.json never grows a sibling. The diag line is
// shape-only: byte count + copy outcome, never the document content.
void PreserveMalformedConfigBackup(const std::filesystem::path& target_path,
                                   std::size_t original_bytes) {
    std::filesystem::path backup_path = target_path;
    backup_path += ".bak";
    std::error_code ec;
    if (std::filesystem::exists(backup_path, ec)) {
        DIAG_F("CONFIG/001: config.json failed to parse (len=%zu); an existing .bak was kept "
               "unchanged\n", original_bytes);
        return;
    }
    const bool copied = std::filesystem::copy_file(
        target_path, backup_path, std::filesystem::copy_options::skip_existing, ec);
    DIAG_F("CONFIG/002: config.json failed to parse (len=%zu); original copied to .bak "
           "(copied=%d ec=%d)\n", original_bytes, copied ? 1 : 0, ec.value());
}

// 261231_P2 FIX-054: reparse-safe config READ. The writer already creates its
// temp file with CREATE_NEW + FILE_FLAG_OPEN_REPARSE_POINT and rejects a
// reparse point via GetFileInformationByHandle (R2-18/R5-01); the read side
// used a plain std::ifstream, which FOLLOWS a symlink/junction planted at
// config.json (or at any ancestor) and would load an attacker-chosen document
// (CWE-59, same-user tier hygiene asymmetry). This helper opens the file with
// the SAME OPEN_REPARSE_POINT discipline, rejects any reparse attribute
// (fail closed: the caller treats it as an unreadable config, never as a
// missing one, so the caller does not overwrite through the link), and reads
// the bytes from the handle. Shape-only DIAG: Win32 error / attribute bitmask,
// never the path or the document bytes.
bool ReadConfigFileReparseSafe(const std::filesystem::path& path,
                               std::string& out_bytes) {
    out_bytes.clear();
    const HANDLE h = ::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DIAG_F("CFG/Read/001: config open refused (err=%d)\n",
               static_cast<int>(::GetLastError()));
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const BOOL info_ok = ::GetFileInformationByHandle(h, &info);
    if (!info_ok ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        const DWORD err = info_ok ? DWORD{0} : ::GetLastError();
        DIAG_F("CFG/Read/002: config reparse rejected (attrs=%lx err=%d)\n",
               static_cast<unsigned long>(info.dwFileAttributes),
               static_cast<int>(err));
        ::CloseHandle(h);
        return false;
    }
    std::string bytes;
    char chunk[4096];
    for (;;) {
        DWORD got = 0;
        if (!::ReadFile(h, chunk, sizeof(chunk), &got, nullptr)) {
            DIAG_F("CFG/Read/003: config read failed (err=%d)\n",
                   static_cast<int>(::GetLastError()));
            ::CloseHandle(h);
            return false;
        }
        if (got == 0) {
            break;
        }
        bytes.append(chunk, got);
    }
    ::CloseHandle(h);
    out_bytes = std::move(bytes);
    return true;
}

// 261231_P2 FIX-050: the unknown-key forward-compat carrier. The writer emits
// a fixed KNOWN-key list, so a key this build does not recognise (a newer
// build's key after a downgrade, or a hand-added annotation) was silently
// dropped on the next save - the round trip was lossy everywhere except the
// user_languages block, which has its own carrier. This carrier captures every
// UNKNOWN top-level key and every unknown key inside the two opaque nested
// blocks ("openai", "engine_host") RAW (the reader's CaptureRawValue span,
// never decoded and never re-escaped), and the writer re-emits each span
// verbatim at the END of its own block (key order normalises; the VALUE bytes
// are preserved byte-for-byte). config.hpp is outside this unit's write set,
// so no new member could be declared; the carrier instead rides the existing
// private string user_languages_forward_compat_version_raw_ (see the encode
// notes below), which is inert while the newer-schema user_languages carrier
// is not armed. Every successful FromJsonString rebuilds it for THIS object.
struct UnknownKeyCarrier {
    // Raw "key", raw JSON value span pairs, in source order.
    std::vector<std::pair<std::string, std::string>> top_level;
    std::vector<std::pair<std::string, std::string>> openai;
    std::vector<std::pair<std::string, std::string>> engine_host;
    bool empty() const {
        return top_level.empty() && openai.empty() && engine_host.empty();
    }
};

// 261231_P2 FIX-050: the carrier is stored INSIDE the AppConfig object, in the
// private string member user_languages_forward_compat_version_raw_ - the one
// private string that is INERT while the newer-schema user_languages carrier
// (user_languages_forward_compat_json_) is empty, which is the normal case.
// config.hpp is outside this unit's write set, so no new member may be added;
// a translation-unit map keyed by object address was rejected because a
// default-constructed AppConfig reusing a dead object's stack slot would
// inherit stale keys and break the byte-identity pins. A per-instance member
// has exactly the right lifetime. Encoding (self-delimiting, binary-safe):
//   "EMEBALA_UNK_V1|" <count_top> "|" <count_openai> "|" <count_eh> "|"
//   then for each bucket in order, <klen> ":" <key> <vlen> ":" <value> ";"
// The values are raw JSON spans (CaptureRawValue bytes), so no escaping is
// needed. When the user_languages forward-compat carrier IS armed the member
// holds the raw version text instead and unknown keys are not carried (the
// downgrade-pair edge case; documented contract, pinned by the tests).
bool IsKnownTopLevelConfigKey(std::string_view k) {
    // The 67 keys the FromJsonString reader recognises. Keep in lockstep with
    // the reader's k == "..." ladder (a new known key MUST be added here or it
    // would be captured as unknown AND emitted twice).
    static const char* const kKeys[] = {
        "account_auth_enabled", "account_news_optin", "auto_send",
        "back_translation_enabled", "badge_visible", "badge_x", "badge_y",
        "cloud_fallback_enabled", "custom_prompt_to_engine_enabled",
        "diag_log_content", "diag_log_enabled", "drag_hotkey",
        "drag_source_language", "drag_target_language", "drag_target_pinned",
        "drag_to_translate", "engine_host", "engine_type",
        "explain_allow_openai_fallback", "explain_cloud_consent",
        "explain_cloud_consent_origin", "explain_on_drag",
        "explain_openai_model", "explain_system_prompt",
        "hotkey_explain_selection", "hotkey_lang", "hotkey_mode",
        "hotkey_selection_translate", "hotkey_toggle", "local",
        "local_context_enabled", "model_path", "openai",
        "openai_declared_languages", "openai_model_history", "openai_profiles",
        "privacy_notice_shown", "repetition_penalty", "sandbox_shown",
        "smart_bypass_pulse", "sound_enabled", "source_language",
        "system_prompt", "system_prompt_override", "system_prompt_presets",
        "target_language", "telemetry_consent", "telemetry_consent_at_utc",
        "telemetry_last_attempt_utc_date", "telemetry_last_sent_utc_date",
        "telemetry_policy_version", "telemetry_prompt_shown",
        "telemetry_schema_hash", "telemetry_schema_version", "temperature",
        "tooltip_font_scale", "top_k", "top_p", "tutorial_shown",
        "type_source_language", "type_target_language", "ui_language",
        "ui_theme", "user_gguf", "user_languages", "user_languages_version",
        "user_model_id"};
    for (const char* known : kKeys) {
        if (k == known) return true;
    }
    return false;
}

bool IsKnownOpenAiBlockKey(std::string_view k) {
    // The keys ParseOpenAiBlock / ApplyOpenAiConfigPair and the sibling raw
    // block readers (http_consent_origin, the temperature pair, the system
    // prompt pair, vision_trusted_models, the image consent pair) consume.
    static const char* const kKeys[] = {
        "api_key_dpapi", "api_key_sha256", "base_url",
        "explain_image_consent_once", "explain_image_consent_origin",
        "explain_reasoning_effort", "explain_send_temperature",
        "explain_temperature", "http_consent_given", "http_consent_origin",
        "model", "reasoning_effort", "send_temperature", "system_prompt",
        "system_prompt_override", "temperature", "vision_trusted_models"};
    for (const char* known : kKeys) {
        if (k == known) return true;
    }
    return false;
}

bool IsKnownEngineHostBlockKey(std::string_view k) {
    // The keys ParseEngineHostBlock consumes (REQ-043 + REQ-060).
    static const char* const kKeys[] = {"enabled", "idle_exit_ms", "spawn",
                                        "warmup", "worker_idle_ms"};
    for (const char* known : kKeys) {
        if (k == known) return true;
    }
    return false;
}

// 261231_P2 FIX-050 (review defect 1): defense-in-depth validation of a cut
// object/array span: it must start with '{' or '[', end at the matching closer,
// and be balanced with string literals (escapes included) and comments skipped.
// A span that fails here is NEVER carried (the writer would otherwise commit
// malformed JSON that the next load rejects -> defaults + .bak).
bool ValidateBalancedJsonValue(std::string_view text) {
    if (text.empty()) return false;
    if (text.front() != '{' && text.front() != '[') return false;
    std::vector<char> openers;
    bool in_string = false;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        const char c = text[i];
        if (in_string) {
            if (c == '\\' && i + 1 < n) {
                i += 2;
                continue;
            }
            if (c == '"') in_string = false;
            ++i;
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '{' || c == '[') {
            openers.push_back(c);
        } else if (c == '}' || c == ']') {
            if (openers.empty() ||
                (openers.back() == '{' && c != '}') ||
                (openers.back() == '[' && c != ']')) {
                return false;
            }
            openers.pop_back();
        }
        ++i;
    }
    return !in_string && openers.empty();
}

// 261231_P2 FIX-050 (review defect 1): a CaptureRawValue span of an
// object/array value is the balanced group followed by whatever trivia sat
// between the value and the enclosing ',' / '}'. Re-emitting a span verbatim
// with a TRAILING comment would comment out the writer's own comma, so the
// span is trimmed to its own syntactic end. The scanner is COMMENT-AWARE:
//   * string literals (with escapes) are skipped, so a "//" or "/*" inside a
//     string never opens a comment and a '{' inside a string never moves the
//     balance;
//   * // line comments run to the newline, /* block comments to their */
//     (an unterminated trailing comment ends at the span end);
//   * a comment INSIDE an object/array value is replaced by a single space in
//     the emitted slice so the re-emitted JSON stays valid without the
//     comment (the old code stopped the scan at the comment, producing an
//     unbalanced fragment that the writer then committed as malformed JSON).
// The result is VALIDATED (balanced, closed at its closer) before it is
// returned; an invalid span returns an empty string and the caller skips
// capturing that key (defense in depth, documented contract: a key whose
// value cannot be cut into a self-contained valid JSON value is not carried).
std::string SpanToSyntacticEnd(std::string_view span) {
    std::size_t i = 0;
    const std::size_t n = span.size();
    while (i < n && std::isspace(static_cast<unsigned char>(span[i]))) ++i;
    if (i >= n) return {};
    const char first = span[i];
    if (first == '"') {
        // String value: through the closing quote (escapes kept).
        ++i;
        while (i < n) {
            const char c = span[i];
            if (c == '\\' && i + 1 < n) {
                i += 2;
                continue;
            }
            ++i;
            if (c == '"') {
                return std::string(span.substr(0, i));
            }
        }
        return {}; // unterminated string: do not carry it
    }
    if (first == '{' || first == '[') {
        std::vector<char> openers;
        bool in_string = false;
        std::string out;
        out.reserve(n - i);
        std::size_t j = i;
        while (j < n) {
            const char c = span[j];
            if (in_string) {
                out += c;
                if (c == '\\' && j + 1 < n) {
                    out += span[j + 1];
                    j += 2;
                    continue;
                }
                if (c == '"') in_string = false;
                ++j;
                continue;
            }
            if (c == '"') {
                in_string = true;
                out += c;
                ++j;
                continue;
            }
            if (c == '/' && j + 1 < n && span[j + 1] == '/') {
                // Line comment: skip through the newline (keep the newline).
                j += 2;
                while (j < n && span[j] != '\n') ++j;
                if (!out.empty() && out.back() != ' ' && out.back() != '\n' &&
                    out.back() != '\t' && out.back() != '\r') {
                    out += ' ';
                }
                continue;
            }
            if (c == '/' && j + 1 < n && span[j + 1] == '*') {
                // Block comment: skip through the closing */ (or the span end).
                j += 2;
                while (j + 1 < n && !(span[j] == '*' && span[j + 1] == '/')) ++j;
                j = (j + 1 < n) ? j + 2 : n;
                if (!out.empty() && out.back() != ' ' && out.back() != '\n' &&
                    out.back() != '\t' && out.back() != '\r') {
                    out += ' ';
                }
                continue;
            }
            if (c == '{' || c == '[') {
                openers.push_back(c);
            } else if (c == '}' || c == ']') {
                if (openers.empty() ||
                    (openers.back() == '{' && c != '}') ||
                    (openers.back() == '[' && c != ']')) {
                    return {}; // mismatched closer: do not carry it
                }
                openers.pop_back();
                out += c;
                ++j;
                if (openers.empty()) {
                    // Closed at its own closer: trim any trailing whitespace the
                    // comment collapse left, then validate the result.
                    while (!out.empty() &&
                           std::isspace(static_cast<unsigned char>(out.back()))) {
                        out.pop_back();
                    }
                    return ValidateBalancedJsonValue(out) ? out : std::string();
                }
                continue;
            }
            out += c;
            ++j;
        }
        return {}; // never closed: do not carry it
    }
    // Primitive (number/true/false/null): runs to its delimiter; a comment
    // ends the value (the writer re-emits the primitive without it).
    std::size_t j = i;
    while (j < n && span[j] != ',' && span[j] != '}' && span[j] != ']' &&
           !std::isspace(static_cast<unsigned char>(span[j])) &&
           !(span[j] == '/' && j + 1 < n &&
             (span[j + 1] == '/' || span[j + 1] == '*'))) {
        ++j;
    }
    if (j == i) return {};
    const std::string prim(span.substr(i, j - i));
    return prim;
}

// Collect the unknown keys of one raw object block (raw_values=true: each
// value is the CaptureRawValue source span, byte-verbatim in the document).
void CollectUnknownBlockKeys(
    const std::string& raw_block,
    bool (*is_known)(std::string_view),
    std::vector<std::pair<std::string, std::string>>& out) {
    if (raw_block.empty() || raw_block.front() != '{') return;
    SimpleJsonReader block_reader(raw_block);
    std::vector<std::pair<std::string, std::string>> block_pairs;
    if (!block_reader.ParseObject(block_pairs, /*raw_values=*/true)) return;
    for (auto& [k, v] : block_pairs) {
        if (!is_known(k)) {
            std::string cut = SpanToSyntacticEnd(v);
            if (cut.empty()) continue; // uncuttable value: skip (fail closed)
            out.emplace_back(std::move(k), std::move(cut));
        }
    }
}

// Capture the unknown-key carrier from the RAW document (called under mutex_).
// The RAW reader is the same SimpleJsonReader with raw_values=true, so every
// value span is the document's own bytes (objects/arrays balanced, strings
// escaped, primitives delimiter-bounded) - re-emitting a span can never
// fabricate a sibling key (the user_languages carrier's PR9-04 rule).
UnknownKeyCarrier CaptureUnknownKeyCarrier(std::string_view json) {
    UnknownKeyCarrier carrier;
    SimpleJsonReader raw_reader(json);
    std::vector<std::pair<std::string, std::string>> raw_pairs;
    if (!raw_reader.ParseObject(raw_pairs, /*raw_values=*/true)) {
        return carrier;
    }
    for (auto& [k, v] : raw_pairs) {
        if (k == "openai") {
            CollectUnknownBlockKeys(v, &IsKnownOpenAiBlockKey, carrier.openai);
        } else if (k == "engine_host") {
            CollectUnknownBlockKeys(v, &IsKnownEngineHostBlockKey, carrier.engine_host);
        } else if (!IsKnownTopLevelConfigKey(k)) {
            std::string cut = SpanToSyntacticEnd(v);
            if (cut.empty()) continue; // uncuttable value: skip (fail closed)
            carrier.top_level.emplace_back(std::move(k), std::move(cut));
        }
    }
    return carrier;
}

constexpr const char kUnknownCarrierMagic[] = "EMEBALA_UNK_V1|";

std::string EncodeUnknownKeyCarrier(const UnknownKeyCarrier& carrier) {
    if (carrier.empty()) return {};
    std::string out(kUnknownCarrierMagic);
    out += std::to_string(carrier.top_level.size());
    out += "|";
    out += std::to_string(carrier.openai.size());
    out += "|";
    out += std::to_string(carrier.engine_host.size());
    out += "|";
    const auto append_bucket = [&out](const std::vector<std::pair<std::string, std::string>>& bucket) {
        for (const auto& [k, v] : bucket) {
            out += std::to_string(k.size());
            out += ":";
            out += k;
            out += std::to_string(v.size());
            out += ":";
            out += v;
            out += ";";
        }
    };
    append_bucket(carrier.top_level);
    append_bucket(carrier.openai);
    append_bucket(carrier.engine_host);
    return out;
}

bool DecodeUnknownKeyBucket(std::string_view text, std::size_t& pos,
                            std::size_t count,
                            std::vector<std::pair<std::string, std::string>>& out) {
    const auto read_size = [&text, &pos](std::size_t& value) -> bool {
        if (pos >= text.size() || text[pos] < '0' || text[pos] > '9') return false;
        std::size_t v = 0;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            v = v * 10 + static_cast<std::size_t>(text[pos] - '0');
            if (v > text.size()) return false; // cannot exceed the buffer
            ++pos;
        }
        if (pos >= text.size() || text[pos] != ':') return false;
        ++pos;
        value = v;
        return true;
    };
    out.clear();
    for (std::size_t i = 0; i < count; ++i) {
        std::size_t klen = 0, vlen = 0;
        if (!read_size(klen)) return false;
        if (pos + klen > text.size()) return false;
        std::string key(text.substr(pos, klen));
        pos += klen;
        if (!read_size(vlen)) return false;
        if (pos + vlen > text.size()) return false;
        std::string val(text.substr(pos, vlen));
        pos += vlen;
        if (pos >= text.size() || text[pos] != ';') return false;
        ++pos;
        out.emplace_back(std::move(key), std::move(val));
    }
    return true;
}

UnknownKeyCarrier DecodeUnknownKeyCarrier(std::string_view encoded) {
    UnknownKeyCarrier carrier;
    const std::size_t magic_len = sizeof(kUnknownCarrierMagic) - 1;
    if (encoded.size() < magic_len ||
        encoded.substr(0, magic_len) != std::string_view(kUnknownCarrierMagic)) {
        return carrier;
    }
    
    std::size_t pos = magic_len;
    const auto read_count = [&encoded, &pos](std::size_t& value) -> bool {
        if (pos >= encoded.size() || encoded[pos] < '0' || encoded[pos] > '9') return false;
        std::size_t v = 0;
        while (pos < encoded.size() && encoded[pos] >= '0' && encoded[pos] <= '9') {
            v = v * 10 + static_cast<std::size_t>(encoded[pos] - '0');
            if (v > encoded.size()) return false;
            ++pos;
        }
        if (pos >= encoded.size() || encoded[pos] != '|') return false;
        ++pos;
        value = v;
        return true;
    };
    std::size_t n_top = 0, n_oa = 0, n_eh = 0;
    if (!read_count(n_top) || !read_count(n_oa) || !read_count(n_eh)) {
        return carrier;
    }
    if (n_top + n_oa + n_eh > 4096) return UnknownKeyCarrier{}; // sanity cap
    UnknownKeyCarrier decoded;
    if (!DecodeUnknownKeyBucket(encoded, pos, n_top, decoded.top_level) ||
        !DecodeUnknownKeyBucket(encoded, pos, n_oa, decoded.openai) ||
        !DecodeUnknownKeyBucket(encoded, pos, n_eh, decoded.engine_host)) {
        return UnknownKeyCarrier{}; // malformed payload: fail closed (no keys)
    }
    return decoded;
}

// Emit one carrier member: a comma + newline separator in the writer's own
// indentation, the JSON-escaped key and the RAW value span verbatim. The
// caller's last known key already had its newline suppressed, so the
// leading comma here always continues a valid member list.
void EmitUnknownKeyMembers(
    std::ostream& ss,
    const std::vector<std::pair<std::string, std::string>>& members,
    const char* indent) {
    for (const auto& [k, raw] : members) {
        ss << ",\n" << indent << "\"" << EscapeJsonString(k)
           << "\": " << raw;
    }
}

} // namespace

std::filesystem::path AppConfig::GetDefaultConfigPath() {
    // REQ-029-B (설계서 §2.1 3-b): %LOCALAPPDATA% 우선, empty면 exe-dir 폐백,
    // 그마저 empty면 current_path 폐백(기존 동작 호환).
    const std::filesystem::path lad = GetLocalAppDataConfigPath();
    if (!lad.empty()) {
        return lad;
    }
    const std::filesystem::path exe_dir = GetExecutableDir();
    if (!exe_dir.empty()) {
        return exe_dir / "config.json";
    }
    return std::filesystem::current_path() / "config.json";
}

bool AppConfig::LoadFromFile(const std::filesystem::path& path) {
    std::filesystem::path target_path = path.empty() ? GetDefaultConfigPath() : path;

    // 261231_P2 FIX-054: fail closed when ANY existing component of the config
    // path is a reparse point (a symlink/junction planted at config.json or an
    // ancestor). This mirrors the write side's CREATE_NEW + OPEN_REPARSE_POINT
    // discipline (R2-18) and the account_store path-chain guard. Refusing here
    // also keeps the fresh-install auto-create branch from writing defaults
    // THROUGH a link. Shape-only DIAG (no path, no bytes).
    if (engine_client_policy_sync::PathChainHasReparsePoint(target_path)) {
        DIAG_F("CFG/Read/004: reparse point in config path chain; load refused\n");
        return false;
    }

    // REQ-029-B 마이그레이션: 신규 경로(%LOCALAPPDATA%)에 config가 없고
    // 레거시 exe-dir에만 있으면, 레거시를 읽어 신규 경로로 이관한다.
    // - 신규 경로가 이미 있으면 레거시는 무시(신규가 진실).
    // - 명시적 path 인자가 주어진 테스트/특수 호출은 마이그레이션 대상 아님.
    // - 레거시는 삭제하지 않고 읽기 전용으로 잔존시켜 롤백 여지 보존.
    // 프로세스 시작 시 main.cpp의 인자 없는 LoadFromFile() 호출 1회만 이 분기를
    // 타므로(설계서 §2.5: 스레드 생성 전, 1회, 원자적), 부작용 창은 없다.
    if (path.empty()) {  // 기본 경로 사용 시에만 마이그레이션 판단
        const std::filesystem::path exe_dir = GetExecutableDir();
        if (!exe_dir.empty()) {  // exe-dir 해석 실패 시 판단 보류(설계서 가드 강화)
            const std::filesystem::path legacy = exe_dir / "config.json";
            std::error_code ec_new, ec_legacy;
            const bool new_exists = std::filesystem::exists(target_path, ec_new);
            const bool legacy_exists = std::filesystem::exists(legacy, ec_legacy);
            const bool same_file = !legacy.empty() && !target_path.empty() &&
                                   std::filesystem::equivalent(legacy, target_path, ec_new) && !ec_new;
            if (!new_exists && legacy_exists && !same_file) {
                // 1) 레거시를 메모리로 로드
                // 261231_P2 FIX-054: the legacy read rides the SAME
                // reparse-safe reader as the primary path (a planted
                // junction at the exe-dir legacy file must not launder a
                // foreign document into the new location either).
                std::string legacy_document;
                if (ReadConfigFileReparseSafe(legacy, legacy_document)) {
                    if (FromJsonString(legacy_document)) {
                        // 2) 신규 경로로 저장 (디렉터리 자동 생성은 SaveToFileLocked가 담당)
                        // 3) 레거시는 삭제하지 않고 읽기 전용으로 잔존시켜 롤백 여지 보존
                        SaveToFile(target_path);
                    }
                }
            }
        }
    }

    if (!std::filesystem::exists(target_path)) {
        // Auto-create config file with defaults.
        // Phase 3 (REQ-007, plan §1.4/§2.3): the fresh-install drag target must
        // already be the OS-resolved default, not the compile-time "English"
        // placeholder, BEFORE the save below writes the sticky keys - plan §2.3
        // pins that "the saved value equals the default", and the default is
        // defined as (auto / OS language). Without this, first launch would
        // persist "English" as sticky and REQ-007 could never take effect.
        // The type pair's compile-time defaults already equal the system
        // defaults (REQ-015/016), so only the drag pair needs resolution.
        SetDragLanguages("Auto Detect", ResolveDragDefaultTarget());
        SaveToFile(target_path);
        return true;
    }

    // 261231_P2 FIX-054: reparse-safe read (the write side's CREATE_NEW +
    // OPEN_REPARSE_POINT discipline mirrored on the read path; a planted
    // symlink/junction at config.json fails closed instead of feeding the
    // loader an attacker-chosen document). Same failure status as the old
    // open failure: an unreadable config reads as a failed load, never as
    // "missing" (which would auto-create defaults and overwrite the link).
    std::string document;
    if (!ReadConfigFileReparseSafe(target_path, document)) {
        return false;
    }
    if (FromJsonString(document)) {
        // 261226_0001 Wave 2 Unit E: an absent "explain_on_drag" key was
        // seeded from drag_to_translate during the parse; persist that seeded
        // value immediately so the next load reads an explicit key (the
        // absent-key -> sticky transition the other toggles use).
        if (explain_on_drag_seeded_ || telemetry_schema_reset_seeded_) {
            SaveToFile(target_path);
        }
        return true;
    }
    // R1-13: the document did not parse, so every field is still at its
    // default and the next save (wWinMain's unconditional exit save, or any
    // settings change made in this session) would atomically replace the
    // user's file with those defaults. Preserve the exact bytes FIRST; a
    // healthy load never reaches this line, so a normal config.json round-trip
    // never produces a .bak.
    PreserveMalformedConfigBackup(target_path, document.size());
    return false;
}

namespace {

// 261229 W5: process-wide binding for GetAppConfig() (contract in config.hpp).
// wWinMain owns the ONE live AppConfig and binds it once after LoadFromFile();
// GUI helpers that never receive an AppConfig& (src/ui/text_zoom.cpp) read and
// write through this pointer. GUI-thread use only, like those helpers.
std::atomic<AppConfig*> g_app_config_instance{nullptr};

// Unbound GetAppConfig() answer: a memory-only instance (unit tests, tools).
// It never loaded the user's file, so SaveToFile() refuses for it (see the
// guard below) - a test press of the zoom button must never rewrite the
// user's real config.json with compile-time defaults.
AppConfig& UnboundAppConfigFallback() {
    static AppConfig fallback;
    return fallback;
}

} // namespace

void SetAppConfigInstance(AppConfig* instance) noexcept {
    g_app_config_instance.store(instance, std::memory_order_release);
}

AppConfig& GetAppConfig() {
    AppConfig* bound = g_app_config_instance.load(std::memory_order_acquire);
    return bound ? *bound : UnboundAppConfigFallback();
}

bool AppConfig::SaveToFile(const std::filesystem::path& path) const {
    // 261229 W5: the unbound GetAppConfig() fallback carries no loaded
    // document; saving it would atomically overwrite config.json with
    // compile-time defaults, so it refuses. The zoom helpers keep their
    // in-memory scale for the session in that case (no persistence seam bound).
    if (this == &UnboundAppConfigFallback()) {
        return false;
    }
    std::filesystem::path target_path = path.empty() ? GetDefaultConfigPath() : path;
    std::lock_guard<std::mutex> lock(mutex_); // I4: serialize saves + field reads
    return SaveToFileLocked(target_path);
}

bool AppConfig::SaveToFileLocked(const std::filesystem::path& target_path) const {
    // SP1-06: never replace the source file with a lossy interpretation of an
    // invalid prompt. Refuse before creating the temp file, leaving the original
    // over-cap/malformed document byte-untouched for the user to repair.
    if (HasInvalidSystemPromptsLocked()) {
        DIAG_F("CFG/Save/004: save refused, invalid system prompt scope or preset bank\n");
        return false;
    }
    // Caller MUST hold mutex_ (SaveToFile). The lock serializes INTRA-PROCESS
    // writers; the unique pid+counter temp name (below) covers cross-process
    // writers and stale leftovers from crashed runs.
    // R2-18 (261128_0001 security close): the temp file is created with a
    // reparse-safe handle (CREATE_NEW + an explicit REPARSE_POINT rejection)
    // and every failure path after the create runs the RAII cleanup, so a
    // planted symlink at the temp path can never redirect the write, and a
    // failed save leaves no orphan temp file behind (the same class closed in
    // the policy writer).
    // R6-01 (261128_0001 last micro): the guard is ARMED only after CreateFileW
    // succeeds. On a CREATE_NEW collision the object at the temp name (a plant
    // or a stale orphan) pre-existed this save and is not ours to delete, and
    // removing it would also be a false CFG/Save/001 cleanup.
    class SaveTempGuard {
      public:
        SaveTempGuard() = default;
        void Arm(const std::filesystem::path& p) {
            path_ = p;
            armed_ = true;
        }
        ~SaveTempGuard() {
            if (armed_ && !released_) {
                std::error_code ec;
                std::filesystem::remove(path_, ec); // best effort, no throw
                if (ec) {
                    // R5-04 (261128_0001 final close, security-reviewer finding
                    // 7): a temp the guard could not delete is a residue the user
                    // never sees, so it gets ONE shape-only line (the Win32 error
                    // code only - never the config bytes, never a path).
                    DIAG_F("CFG/Save/001: config temp cleanup failed (err=%d)\n",
                           static_cast<int>(ec.value()));
                }
            }
        }
        void Release() { released_ = true; }

      private:
        std::filesystem::path path_;
        bool armed_ = false;
        bool released_ = false;
    };

    try {
        if (target_path.has_parent_path()) {
            std::filesystem::create_directories(target_path.parent_path());
        }

        std::filesystem::path tmp_path = target_path;
        // F-07 (v0.10.5 review round 1): a UNIQUE temp name (pid + a
        // process-local counter). The caller-held mutex serializes
        // INTRA-PROCESS saves only; the old fixed ".tmp" sibling could
        // collide with a concurrent writer in another process (or a
        // leftover from a crashed run) and corrupt the config.
        static std::atomic<unsigned long long> save_tmp_seq{0};
        tmp_path += L".tmp." + std::to_wstring(::GetCurrentProcessId()) + L"." +
                     std::to_wstring(save_tmp_seq.fetch_add(1, std::memory_order_relaxed));
        SaveTempGuard temp_guard; // R2-18/R6-01: armed after the create succeeds

        std::string json_data = ToJsonStringLocked();
        {
            // CREATE_NEW: fail if anything (a crashed-run leftover or a
            // planted file) already occupies the unique name. The name is
            // pid+counter-unique, so this cannot collide with a legitimate
            // concurrent writer; a collision means tampering or a stale
            // orphan, and both must lose the write, not truncate the target.
            const HANDLE h = ::CreateFileW(
                tmp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                // R5-01 (261128_0001 final close): which of the two create-stage
                // refusals fired is the security signal (a collision means the
                // unique name was occupied - tampering or a stale orphan - and an
                // ACL/volume error is something else entirely). Shape-only: the
                // Win32 code, never the path or the bytes.
                // R6-01: the guard stays UNARMED here - whatever occupies the
                // temp name pre-existed this save and is left byte-untouched
                // (no delete, no false CFG/Save/001 cleanup).
                DIAG_F("CFG/Save/002: config temp create refused (err=%d)\n",
                       static_cast<int>(::GetLastError()));
                return false;
            }
            temp_guard.Arm(tmp_path); // R6-01: from here the temp IS ours
            // R2-18 reparse-safety: with OPEN_REPARSE_POINT the handle opens
            // the reparse point itself; refuse to write through anything that
            // IS one (a symlink/junction planted at the temp path must not
            // redirect the config bytes elsewhere).
            BY_HANDLE_FILE_INFORMATION info{};
            const BOOL info_ok = ::GetFileInformationByHandle(h, &info);
            // R6-02 (261128_0001 last micro): only a real
            // GetFileInformationByHandle failure carries a Win32 code; a pure
            // reparse rejection has none, so it logs err=0 instead of a stale
            // unrelated GetLastError().
            const DWORD reparse_err = info_ok ? DWORD{0} : ::GetLastError();
            if (!info_ok ||
                (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                ::CloseHandle(h);
                // R5-01: a reparse rejection is a TAMPERING signal worth a line of
                // its own; the attributes are logged as a bitmask only (shape).
                DIAG_F("CFG/Save/003: config temp reparse rejected (attrs=%lx err=%d)\n",
                       static_cast<unsigned long>(info.dwFileAttributes),
                       static_cast<int>(reparse_err));
                return false;
            }
            const auto write_all = [](HANDLE handle, const char* data,
                                      size_t size) -> bool {
                size_t written_total = 0;
                while (written_total < size) {
                    DWORD written = 0;
                    if (!::WriteFile(handle, data + written_total,
                                     static_cast<DWORD>(size - written_total),
                                     &written, nullptr)) {
                        return false;
                    }
                    // R5-02 (261128_0001 final close, security-reviewer finding 4):
                    // a TRUE return with a zero byte count would leave
                    // written_total frozen and spin this loop forever WHILE HOLDING
                    // mutex_ (the GUI thread, every snapshot reader and every other
                    // save would block). No progress is a write failure: bail out
                    // and let the guard remove the partial temp. The bound is the
                    // progress test itself, so a short write still advances normally.
                    if (written == 0) {
                        return false;
                    }
                    written_total += written;
                }
                return true;
            };
            const bool ok = write_all(h, json_data.data(), json_data.size()) &&
                            ::FlushFileBuffers(h);
            ::CloseHandle(h);
            if (!ok) {
                return false;
            }
        }

        // Atomic swap replacing target file safely
        // Backend P2-6 (v0.10.5 handoff section 4.4 item 10): short backoff
        // retry. A transient sharing/lock violation (OneDrive sync, AV scan,
        // an editor holding the file) used to lose the whole save on the
        // first attempt; retry transient errors up to 3 times with a
        // growing backoff before the rename fallback.
        for (int move_attempt = 0; move_attempt < 3; ++move_attempt) {
            if (::MoveFileExW(tmp_path.c_str(), target_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                temp_guard.Release(); // the temp name IS the target now
                return true;
            }
            const DWORD move_err = ::GetLastError();
            if (move_err != ERROR_SHARING_VIOLATION && move_err != ERROR_LOCK_VIOLATION &&
                move_err != ERROR_ACCESS_DENIED) {
                break; // non-transient: straight to the rename fallback
            }
            ::Sleep(static_cast<DWORD>(100 * (move_attempt + 1))); // 100, 200 ms
        }

        // Fallback standard rename
        std::error_code ec;
        std::filesystem::rename(tmp_path, target_path, ec);
        if (!ec) {
            temp_guard.Release();
            return true;
        }
        return false;
    } catch (...) {
        return false;
    }
}

// I4: thread-safe snapshot of the fields shared across UI/hook/worker threads.
AppConfig::Snapshot AppConfig::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Snapshot s;
    s.engine_type = engine_type;
    s.source_language = source_language;
    s.target_language = target_language;
    s.drag_source_language = drag_source_language; // Phase 3 (I4: same lock)
    s.drag_target_language = drag_target_language;
    s.drag_target_pinned = drag_target_pinned;     // F2: provenance
    s.type_source_language = type_source_language;
    s.type_target_language = type_target_language;
    s.type_target_revision = type_target_revision_; // 261209_0001 U5
    s.drag_target_revision = drag_target_revision_;
    s.ui_language = ui_language; // R6 Phase 6: selector read-back
    s.ui_theme = ui_theme;
    s.auto_send = auto_send.load(std::memory_order_relaxed);
    s.sound_enabled = sound_enabled.load(std::memory_order_relaxed);
    s.back_translation_enabled = back_translation_enabled.load(std::memory_order_relaxed);
    s.drag_to_translate = drag_to_translate;
    s.explain_on_drag = explain_on_drag; // 261226_0001 Wave 2 Unit E
    s.explain_allow_openai_fallback = explain_allow_openai_fallback;
    s.explain_cloud_consent = explain_cloud_consent;
    s.explain_cloud_consent_origin = explain_cloud_consent_origin; // 261229
    s.explain_openai_model = explain_openai_model; // 261226_0001 F8
    // 261229_0002 Wave 5: the Explain leg's own effort + temperature pair.
    s.explain_reasoning_effort = openai.explain_reasoning_effort;
    s.explain_send_temperature = explain_send_temperature;
    s.explain_temperature = explain_temperature;
    s.openai_vision_trusted_models = openai_vision_trusted_models; // 261230
    s.explain_image_consent_once = explain_image_consent_once;      // 261231 FIX 2
    s.explain_image_consent_origin = explain_image_consent_origin;  // 261231 FIX 5
    s.explain_system_prompt = explain_system_prompt;
    s.account_auth_enabled = account_auth_enabled; // 261226_0001 Wave 3 Unit F
    s.account_news_optin = account_news_optin;
    s.telemetry_consent = telemetry_consent; // 261226_0001 Wave 4a Unit G
    s.telemetry_schema_version = telemetry_schema_version;
    s.telemetry_last_sent_utc_date = telemetry_last_sent_utc_date;
    s.telemetry_consent_at_utc = telemetry_consent_at_utc;
    s.telemetry_policy_version = telemetry_policy_version;
    s.telemetry_schema_hash = telemetry_schema_hash;
    s.telemetry_prompt_shown = telemetry_prompt_shown; // Wave 4a remediation P1-1
    s.telemetry_last_attempt_utc_date = telemetry_last_attempt_utc_date;
    s.smart_bypass_pulse = smart_bypass_pulse; // 261226_0001 Wave 0.2 Unit C
    s.badge_visible = badge_visible; // 261226_0001 Wave 1 follow-up Unit D2
    s.sandbox_shown = sandbox_shown; // 261226_0001 Wave 0.2 Unit C review remediation
    s.tutorial_shown = tutorial_shown; // 261226_0001 F6: first-run interactive tutorial
    // 261226_0001 Wave 0.2 Unit C review remediation (P2-8/P2-9): the OpenAI
    // provenance / strip identity reads happen on worker threads; copy the
    // active block's model and its matched profile name under the SAME mutex_
    // the locked OpenAI write verbs (SetOpenAiConfig / SetOpenAiProfiles) hold.
    s.openai_model = openai.model;
    s.openai_base_url = openai.base_url; // 261226_0001 reconciliation (item 2)
    {
        const std::size_t profile_index =
            PlanOpenAiProfileUpsert(openai_profiles, openai);
        if (profile_index < openai_profiles.size()) {
            s.openai_profile = openai_profiles[profile_index].name;
        }
    }
    s.user_model_id = user_model_id; // 261123_0001: Bug A worker-thread routing
    s.local_context_enabled = local_context_enabled; // 261123_0001 ctx-pilot
    s.custom_prompt_to_engine_enabled = custom_prompt_to_engine_enabled; // 261231 A4
    return s;
}

// I4: locked mutators for shared strings.
void AppConfig::SetEngineTypeName(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    engine_type = std::move(value);
}

// R6 Phase 6: ui_language is runtime-mutable via the tray selector; same I4
// locking discipline as the engine/language setters above.
void AppConfig::SetUiLanguage(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    ui_language = std::move(value);
}

std::string AppConfig::NormalizeUiTheme(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
        value.remove_prefix(1);
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) {
        value.remove_suffix(1);
    }
    if (EqualsIgnoreCaseAscii<char>(value, "editorial") || EqualsIgnoreCaseAscii<char>(value, "b")) {
        return "editorial";
    }
    if (EqualsIgnoreCaseAscii<char>(value, "monolith") || EqualsIgnoreCaseAscii<char>(value, "c")) {
        return "monolith";
    }
    return "fluent";
}

void AppConfig::SetUiTheme(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    ui_theme = NormalizeUiTheme(value);

}

// REQ-045 P4-5 (item 3a-2): locked write of the third-party .gguf registry id
// (same I4 discipline as SetUiLanguage; the field is serialized by
// ToJsonStringLocked under the same mutex).
void AppConfig::SetUserModelId(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    user_model_id = std::move(value);
}

// 261116_0003 P9c-1a: locked write of the OpenAI declared-language set (the
// member contract next to `openai`). Sanitization + publication happen INSIDE
// the lock, so the stored member and the engine-view snapshot can never hold
// different sets, and a concurrent SaveToFile() serialising the config cannot
// observe a half-applied edit. Lock order is mutex_ -> the snapshot mutex, the
// same order the load path uses; no path takes them the other way round.
std::vector<std::string> AppConfig::SetOpenAiDeclaredLanguages(
    std::vector<std::string> declared) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_declared_languages = PublishOpenAiDeclaredLanguages(declared);
    return openai_declared_languages;
}

// 261226_0001 F8: the model-id history normalizer (the ONE rule the load path,
// this verb and the settings dialog share). Trim, drop empty, dedupe exactly
// (model ids are case-sensitive), keep the first occurrence, stop at the cap.
std::vector<std::string> NormalizeOpenAiModelHistory(std::vector<std::string> models) {
    std::vector<std::string> out;
    out.reserve(models.size() < kOpenAiModelHistoryCap ? models.size()
                                                        : kOpenAiModelHistoryCap);
    for (std::string& raw : models) {
        if (out.size() >= kOpenAiModelHistoryCap) break;
        std::size_t begin = 0;
        std::size_t end = raw.size();
        while (begin < end &&
               (raw[begin] == ' ' || raw[begin] == '\t' || raw[begin] == '\r' ||
                raw[begin] == '\n')) {
            ++begin;
        }
        while (end > begin &&
               (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r' ||
                raw[end - 1] == '\n')) {
            --end;
        }
        if (begin == end) continue;
        std::string token = raw.substr(begin, end - begin);
        if (std::find(out.begin(), out.end(), token) != out.end()) continue;
        out.push_back(std::move(token));
    }
    return out;
}

// 261226_0001 F8: the locked write surface for the model-id history (same
// discipline as SetOpenAiDeclaredLanguages: mutex_ is the SAME lock the
// serialiser holds while it iterates the vector).
void AppConfig::SetOpenAiModelHistory(std::vector<std::string> models) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_model_history = NormalizeOpenAiModelHistory(std::move(models));
}

// 261230 (vision trust): the ONE encoding of a trust entry. Binds the canonical
// origin AND the model id in a single "origin|model" string. An empty origin,
// an empty model, or a '|' inside either part yields "" (an unusable key is
// never stored and never matches), so the separator can never be forged to
// cross a provider or model boundary.
std::string MakeOpenAiVisionTrustKey(std::string_view origin, std::string_view model) {
    if (origin.empty() || model.empty()) return {};
    if (origin.find('|') != std::string_view::npos ||
        model.find('|') != std::string_view::npos) {
        return {};
    }
    if (origin.size() + 1 + model.size() > kOpenAiVisionTrustEntryMaxBytes) return {};
    std::string key;
    key.reserve(origin.size() + 1 + model.size());
    key.append(origin);
    key.push_back('|');
    key.append(model);
    return key;
}

// 261230: the trust-list normalizer (the ONE rule the load path and the locked
// verb share). Trim surrounding ASCII whitespace, drop empty entries, drop
// entries without both an origin and a model part (and over-cap entries),
// dedupe exactly, keep the first occurrence, stop at the cap.
std::vector<std::string> NormalizeOpenAiVisionTrustedModels(std::vector<std::string> entries) {
    std::vector<std::string> out;
    out.reserve(entries.size() < kOpenAiVisionTrustedModelsCap
                    ? entries.size()
                    : kOpenAiVisionTrustedModelsCap);
    for (std::string& raw : entries) {
        if (out.size() >= kOpenAiVisionTrustedModelsCap) break;
        std::size_t begin = 0;
        std::size_t end = raw.size();
        while (begin < end &&
               (raw[begin] == ' ' || raw[begin] == '\t' || raw[begin] == '\r' ||
                raw[begin] == '\n')) {
            ++begin;
        }
        while (end > begin &&
               (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r' ||
                raw[end - 1] == '\n')) {
            --end;
        }
        if (begin == end) continue;
        std::string token = raw.substr(begin, end - begin);
        if (token.size() > kOpenAiVisionTrustEntryMaxBytes) continue;
        const std::size_t bar = token.find('|');
        if (bar == std::string::npos || bar == 0 || bar + 1 >= token.size()) continue;
        if (token.find('|', bar + 1) != std::string::npos) continue;
        if (std::find(out.begin(), out.end(), token) != out.end()) continue;
        out.push_back(std::move(token));
    }
    return out;
}

// 261230: does `trusted` hold the exact "origin|model" entry? Both parts must
// match: a trust entry never applies across providers or across models.
bool IsOpenAiVisionTrusted(const std::vector<std::string>& trusted, std::string_view origin,
                           std::string_view model) {
    const std::string key = MakeOpenAiVisionTrustKey(origin, model);
    if (key.empty()) return false;
    return std::find(trusted.begin(), trusted.end(), key) != trusted.end();
}

// 261230 (vision trust): the locked write surface for the trust list (same
// discipline as SetOpenAiModelHistory: mutex_ is the SAME lock the serialiser
// holds while it iterates the vector). One entry per confirm click; the
// normalizer dedupes a repeat grant.
std::vector<std::string> AppConfig::AddOpenAiVisionTrustedModel(const std::string& origin,
                                                                const std::string& model) {
    const std::string key = MakeOpenAiVisionTrustKey(origin, model);
    std::lock_guard<std::mutex> lock(mutex_);
    if (!key.empty()) {
        openai_vision_trusted_models.push_back(key);
        openai_vision_trusted_models =
            NormalizeOpenAiVisionTrustedModels(openai_vision_trusted_models);
    }
    return openai_vision_trusted_models;
}

// 261231 FIX 2: the locked write surface for the one-time image-send consent
// record (same discipline as AddOpenAiVisionTrustedModel: mutex_ is the lock
// ToJsonStringLocked()/SaveToFile() hold while they serialise the block). The
// in-memory value flips immediately, so the rest of this session skips the
// consent card even when the caller's SaveToFile() fails.
void AppConfig::SetExplainImageConsentOnce(bool value, const std::string& origin) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_image_consent_once = value;
    if (value) {
        explain_image_consent_origin = origin;
    } else {
        explain_image_consent_origin.clear();
    }
}

// ---- 261122_0001 fix-A1 R1-02 BEGIN openai_profiles write surface ---------
// The locked write surface for the profile library (member contract next to
// the member). The lock is the SAME mutex_ ToJsonStringLocked()/SaveToFile()
// hold while they iterate the vector, so a GUI-thread fold edit can no longer
// interleave with an off-thread save (the R1-02 race: GUI-thread move-assign
// vs SaveToFile() iteration). openai_profiles_set is marked on EVERY call,
// including an empty fold: "the user deleted every profile" must survive the
// next save (the writer emits an explicit []) and the reload after it (R1-12).
// The B-U5 write-surface pin in tests/openai_profile_tests.inc scans this
// region; the FromJsonString load path (already under mutex_) is the one
// documented writer outside it.
void AppConfig::SetOpenAiProfiles(std::vector<OpenAiProfile> profiles) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_profiles = std::move(profiles);
    openai_profiles_set = true;
}
// ---- 261122_0001 fix-A1 R1-02 END openai_profiles write surface -----------

// ---- 261122_0001 fix-E R2-N2 BEGIN openai block write surface -------------
// The locked write surface for the active "openai" block (member contract
// next to the member). The lock is the SAME mutex_ ToJsonStringLocked()/
// SaveToFile() hold while they serialise the block, so the GUI-thread
// settings-dialog write can no longer interleave with an off-thread save
// (the round-2 N2 race: a direct member assignment vs SaveToFile()
// iteration — the same PR9-12 class fix-A1 closed for openai_profiles, on
// this older REQ-045/047/051-era member). The fix-E write-surface pin in
// tests/openai_profile_tests.inc scans this region; the FromJsonString load
// path (ParseOpenAiBlock -> ApplyOpenAiConfigPair, already under mutex_)
// is the one documented writer outside it.
void AppConfig::SetOpenAiConfig(OpenAiConfig block) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai = std::move(block);
}
// ---- 261122_0001 fix-E R2-N2 END openai block write surface ---------------

// ---- V10F-R1 F-17 BEGIN http consent origin write surface ------------------
// The locked write/read surface for the persisted openai-block
// "http_consent_origin" scope (member contract next to the member). Same
// mutex_ ToJsonStringLocked()/SaveToFile() hold while they serialise the
// openai block, so a GUI-thread consent write can never interleave with an
// off-thread save iteration (the fix-E R2-N2 / BUG-08 class). The
// FromJsonString load path is the one documented writer outside this verb
// (under mutex_).
void AppConfig::SetHttpConsentOrigin(std::string origin) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_http_consent_origin = std::move(origin);
}

std::string AppConfig::GetHttpConsentOrigin() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai_http_consent_origin;
}
// ---- V10F-R1 F-17 END http consent origin write surface --------------------

// ---- 261128_0001 (v0.10.11) openai temperature write surface ---------------
// The locked write/read surface for the persisted openai-block "send_
// temperature" / "temperature" pair (member contract next to the members).
// Same mutex_ ToJsonStringLocked()/SaveToFile() hold while they serialise the
// openai block, so a GUI-thread settings write can never interleave with an
// off-thread save iteration (the fix-E R2-N2 / BUG-08 class). The
// FromJsonString load path is the one documented writer outside these verbs
// (under mutex_, through ParseOpenAiTemperatureControls). SetOpenAiTemperature
// applies ClampOpenAiTemperature — byte-identical to the load choke — so a
// verb-written value survives save/load unchanged (the SetSamplingParams
// contract).
void AppConfig::SetOpenAiSendTemperature(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_send_temperature = enabled;
}

void AppConfig::SetOpenAiTemperature(float value) {
    std::lock_guard<std::mutex> lock(mutex_);
    openai_temperature = ClampOpenAiTemperature(value);
}

bool AppConfig::GetOpenAiSendTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai_send_temperature;
}

float AppConfig::GetOpenAiTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai_temperature;
}
// ---- 261128_0001 openai temperature write surface END ----------------------

namespace {
bool SystemPromptScopeInvalid(const SystemPromptScopeState& state) {
    return state.mode == SystemPromptMode::Invalid;
}
} // namespace

bool AppConfig::HasInvalidSystemPromptsLocked() const {
    if (system_prompt_presets_invalid) return true;
    for (const auto& preset : system_prompt_presets) {
        if (preset.invalid) return true;
    }
    if (SystemPromptScopeInvalid(common_system_prompt) ||
        SystemPromptScopeInvalid(openai_prompt) ||
        SystemPromptScopeInvalid(local_prompt) ||
        SystemPromptScopeInvalid(user_gguf_prompt)) {
        return true;
    }
    for (const auto& profile : openai_profiles) {
        if (SystemPromptScopeInvalid(profile.prompt)) return true;
    }
    return false;
}

bool AppConfig::HasInvalidSystemPrompts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return HasInvalidSystemPromptsLocked();
}

bool AppConfig::HasInvalidSystemPromptPresets() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return system_prompt_presets_invalid ||
           std::any_of(system_prompt_presets.begin(), system_prompt_presets.end(),
                       [](const SystemPromptPresetEntry& entry) { return entry.invalid; });
}

bool AppConfig::SetSystemPromptPreset(std::size_t slot,
                                      SystemPromptPresetEntry entry) {
    if (slot >= kSystemPromptPresetSlots) return false;
    entry.occupied = true;
    if (!entry.invalid &&
        (entry.name.size() > kMaxSystemPromptPresetNameBytes ||
         entry.text.size() > kMaxSystemPromptConfigBytes)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // 261205_0002 fix round 1 (R1-02/R1-12): every accepted slot Set is an
    // explicit bank edit and clears a malformed-container flag. Other slots
    // remain untouched, so their individual Invalid entries still block save.
    // Fix round 2 (R2-03): the true->false container-flag transition is
    // DIAG_F-logged (shape only) so a repair is distinguishable from a wash.
    if (system_prompt_presets_invalid) {
        DIAG_F("CFG/SPreset/001: preset-bank invalid flag true->false "
               "verb=SetSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    system_prompt_presets_set = true;
    system_prompt_presets_invalid = false;
    system_prompt_presets[slot] = std::move(entry);
    return true;
}

std::optional<SystemPromptPresetSnapshot> AppConfig::SnapshotSystemPromptPreset(
    std::size_t slot) const {
    if (slot >= kSystemPromptPresetSlots) return std::nullopt;
    std::lock_guard<std::mutex> lock(mutex_);
    SystemPromptPresetSnapshot snapshot;
    snapshot.slot = slot;
    snapshot.entry = system_prompt_presets[slot];
    snapshot.bank_was_touched = system_prompt_presets_set;
    // 261205_0002 R3-01: capture the container flag, not the aggregate predicate.
    snapshot.bank_was_invalid = system_prompt_presets_invalid;
    return snapshot;
}

bool AppConfig::RollbackSystemPromptPreset(SystemPromptPresetSnapshot snapshot) {
    const std::size_t slot = snapshot.slot;
    if (slot >= kSystemPromptPresetSlots) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    // 261205_0002 R3-03/R4-02: the reachable rollback transitions are logged
    // (shape only) and the flags are restored to the exact pre-mutation pair.
    // The touched false->true case is unreachable in production (no mutation
    // verb clears the flag after a snapshot taken while it was set), so it
    // carries no branch; only the invalid false->true (004) and the touched
    // true->false (005) transitions can occur here.
    if (!system_prompt_presets_invalid && snapshot.bank_was_invalid) {
        DIAG_F("CFG/SPreset/004: preset-bank invalid flag false->true "
               "verb=RollbackSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    if (system_prompt_presets_set && !snapshot.bank_was_touched) {
        DIAG_F("CFG/SPreset/005: preset-bank touched flag true->false "
               "verb=RollbackSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    system_prompt_presets[slot] = std::move(snapshot.entry);
    system_prompt_presets_set = snapshot.bank_was_touched;
    system_prompt_presets_invalid = snapshot.bank_was_invalid;
    return true;
}

bool AppConfig::ClearSystemPromptPreset(std::size_t slot) {
    if (slot >= kSystemPromptPresetSlots) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    // 261205_0002 fix round 2 (R2-03): explicit slot Clear is a repair verb —
    // it clears the container flag by design (R1-02) and logs the transition.
    if (system_prompt_presets_invalid) {
        DIAG_F("CFG/SPreset/002: preset-bank invalid flag true->false "
               "verb=ClearSystemPromptPreset slot=%d\n", static_cast<int>(slot));
    }
    system_prompt_presets[slot] = {};
    system_prompt_presets_set = true;
    // 261205_0002 fix round 1 (R1-02): an explicit slot Clear is the same
    // container repair as Set; unrelated invalid slots still fail closed.
    system_prompt_presets_invalid = false;
    return true;
}

// ---- 261203_0001 SP-1 BEGIN system-prompt scope write surface --------------
// The locked write surface for the four persisted system-prompt scopes
// (member contract next to the members — the same mutex_ ToJsonStringLocked()
// / SaveToFile() hold while they serialise these scopes, the fix-E R2-N2
// class). Each verb applies the 16 KiB code-point-boundary WRITE cap, so a
// verb-written value survives save/load unchanged. A default/Inherit state is
// the per-scope Reset: the fold clears
// and the keys disappear on the next save. The FromJsonString load path is
// the one documented writer outside these verbs.
void AppConfig::SetCommonSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    common_system_prompt = std::move(state);
}

void AppConfig::SetOpenAiSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    openai_prompt = std::move(state);
}

void AppConfig::SetLocalSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    local_prompt = std::move(state);
}

void AppConfig::SetUserGgufSystemPrompt(SystemPromptScopeState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    state.text = CapOpenAiConfigField(state.text, kMaxSystemPromptConfigBytes);
    user_gguf_prompt = std::move(state);
}
// ---- 261203_0001 SP-1 END system-prompt scope write surface ----------------

// ---- V10F (BUG-08, 261122_0002 P1-U4) engine_host block write surface -----
// The locked write surface for the persisted "engine_host" block (member
// contract next to the member). Same mutex_ the whole-config serialiser
// holds, so the GUI-thread settings write can no longer interleave with an
// off-thread SaveToFile() iteration (the fix-E R2-N2 class on this older
// REQ-043-era member). The FromJsonString load path is the one documented
// writer outside this verb (field-by-field under mutex_).
void AppConfig::SetEngineHostConfig(EngineHostConfig block) {
    std::lock_guard<std::mutex> lock(mutex_);
    engine_host = std::move(block);
}

EngineHostConfig AppConfig::GetEngineHostConfig() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return engine_host;
}
// ---- V10F BUG-08 END engine_host block write surface ----------------------

// ---- V10F-R1 F-02 BEGIN hub-applied field write surface -------------------
// The locked write surface for the settings-hub-applied hotkey_*/sampling/
// diag_log_* fields and the 261123_0001 ctx-pilot local-context switch. Same
// mutex_ ToJsonStringLocked()/SaveToFile() hold while
// they serialise these fields, so the GUI-thread hub writes can never
// interleave with an off-thread save iteration (the BUG-08 / fix-E class the
// R4 call sites now route through). The FromJsonString load path remains the
// documented writer outside these verbs.
void AppConfig::SetHotkeyToggle(std::string value) {
    // Verbatim storage, exactly like the load branch: the pure ParseHotkey
    // seam in hook Start() owns validation and falls back to the default
    // spec, so a junk stored value can never disable the flow.
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_toggle = std::move(value);
}

void AppConfig::SetHotkeyLang(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_lang = std::move(value);
}

void AppConfig::SetHotkeyMode(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_mode = std::move(value);
}

void AppConfig::SetHotkeySelectionTranslate(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_selection_translate = std::move(value);
}

// 261226_0001 Wave 2 Unit E: the Explain locked verbs (F-02/I4 discipline).
void AppConfig::SetExplainOnDrag(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_on_drag = enabled;
}

void AppConfig::SetExplainAllowOpenAiFallback(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_allow_openai_fallback = enabled;
}

void AppConfig::SetExplainCloudConsent(bool consent) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_cloud_consent = consent;
}

// 261229: the origin companion of the dedicated consent (same F-02/I4
// discipline). A plain canonical-origin string; no validation beyond the
// JSON escaping the writer applies — a mismatched value must fail CLOSED at
// the egress gate, never be "repaired" here.
void AppConfig::SetExplainCloudConsentOrigin(std::string origin) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_cloud_consent_origin = std::move(origin);
}

// 261226_0001 F8: the Explain model override (member contract next to the
// member). A plain single-token model id: no validation beyond the JSON
// escaping the writer applies — a custom deployment name must survive verbatim.
void AppConfig::SetExplainOpenAiModel(std::string model) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_openai_model = std::move(model);
}

std::string AppConfig::GetExplainOpenAiModel() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_openai_model;
}

// 261229_0002 Wave 5: the Explain leg's own effort + temperature pair. The
// effort is a free string (no whitelist — a gateway may advertise efforts this
// client does not know); 261229_0002 R1: the verb clamps at the SAME 64-char
// cap as the load choke (ParseOpenAiBlock), so a verb-written over-cap value
// cannot survive save/load in a different shape.
// The pair's temperature clamps through the SAME ClampOpenAiTemperature choke
// as the translate pair (verb clamp == load clamp), so a verb-written value
// survives save/load unchanged.
void AppConfig::SetExplainReasoningEffort(std::string effort) {
    constexpr std::size_t kMaxExplainReasoningEffortChars = 64;
    if (effort.size() > kMaxExplainReasoningEffortChars) {
        effort.resize(kMaxExplainReasoningEffortChars);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    openai.explain_reasoning_effort = std::move(effort);
}

std::string AppConfig::GetExplainReasoningEffort() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai.explain_reasoning_effort;
}

void AppConfig::SetExplainSendTemperature(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_send_temperature = enabled;
}

bool AppConfig::GetExplainSendTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_send_temperature;
}

void AppConfig::SetExplainTemperature(float value) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_temperature = ClampOpenAiTemperature(value);
}

float AppConfig::GetExplainTemperature() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_temperature;
}

void AppConfig::SetExplainSystemPrompt(std::string text) {
    std::lock_guard<std::mutex> lock(mutex_);
    explain_system_prompt = CapOpenAiConfigField(text, kMaxSystemPromptConfigBytes);
}

std::string AppConfig::GetExplainSystemPrompt() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return explain_system_prompt;
}

void AppConfig::SetAccountAuthEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    account_auth_enabled = enabled;
}

void AppConfig::SetAccountNewsOptin(bool optin) {
    std::lock_guard<std::mutex> lock(mutex_);
    account_news_optin = optin;
}

// 261226_0001 Wave 4a Unit G (T4a telemetry): locked verbs for the six additive
// telemetry keys (same F-02/I4 discipline as the account verbs above).
void AppConfig::SetTelemetryConsent(std::string consent) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_consent = std::move(consent);
}

void AppConfig::SetTelemetrySchemaVersion(int version) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_schema_version = version;
}

void AppConfig::SetTelemetryLastSentUtcDate(std::string date) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_last_sent_utc_date = std::move(date);
}

void AppConfig::SetTelemetryConsentAtUtc(std::string at_utc) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_consent_at_utc = std::move(at_utc);
}

void AppConfig::SetTelemetryPolicyVersion(std::string policy_version) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_policy_version = std::move(policy_version);
}

void AppConfig::SetTelemetrySchemaHash(std::string schema_hash) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_schema_hash = std::move(schema_hash);
}

void AppConfig::SetTelemetryPromptShown(bool shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_prompt_shown = shown;
}

void AppConfig::SetTelemetryLastAttemptUtcDate(std::string date) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_last_attempt_utc_date = std::move(date);
}

void AppConfig::SetTelemetryConsentRecord(std::string consent, int schema_version,
                                          std::string consent_at_utc,
                                          std::string policy_version,
                                          std::string schema_hash) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_consent = std::move(consent);
    telemetry_schema_version = schema_version;
    telemetry_consent_at_utc = std::move(consent_at_utc);
    telemetry_policy_version = std::move(policy_version);
    telemetry_schema_hash = std::move(schema_hash);
}

void AppConfig::SetHotkeyExplainSelection(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    hotkey_explain_selection = std::move(value);
}

// 261226_0001 Wave 2 Unit E: the locked OpenAI block READ for the off-GUI
// Explain worker (same mutex_ the serialiser and SetOpenAiConfig hold).
OpenAiConfig AppConfig::GetOpenAiConfig() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return openai;
}

void AppConfig::SetSamplingParams(float temperature_in, float top_p_in, int top_k_in,
                                  float repetition_penalty_in) {
    std::lock_guard<std::mutex> lock(mutex_);
    // The load-branch clamps verbatim (the FromJsonString sampling choke
    // point): applying them here keeps a verb-written value identical after
    // the save/load round trip. (The parameters carry an _in suffix: plain
    // names shadow the same-named members, /W4 C4458.)
    this->temperature = (std::isfinite(temperature_in) && temperature_in >= 0.0f)
                            ? (temperature_in > 2.0f ? 2.0f : temperature_in)
                            : 0.0f;
    this->top_p = (std::isfinite(top_p_in) && top_p_in > 0.0f && top_p_in <= 1.0f) ? top_p_in : 0.6f;
    this->top_k = (top_k_in >= 0 && top_k_in <= 1000) ? top_k_in : 20;
    this->repetition_penalty =
        (std::isfinite(repetition_penalty_in) && repetition_penalty_in >= 1.0f &&
         repetition_penalty_in <= 2.0f)
            ? repetition_penalty_in
            : 1.0f;
}

void AppConfig::SetDiagLogEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    diag_log_enabled = enabled;
}

void AppConfig::SetDiagLogContent(bool content) {
    std::lock_guard<std::mutex> lock(mutex_);
    diag_log_content = content;
}

// 261123_0001 ctx-pilot: locked write of the local translate-context switch
// (the F-02 surface above: same mutex_ the whole-config serialiser holds, so
// the settings-hub checkbox write can never interleave with an off-thread
// save iteration).
void AppConfig::SetLocalContextEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    local_context_enabled = enabled;
}

// 261231 A4: locked write of the local custom-prompt kill switch (same F-02
// discipline as SetLocalContextEnabled above).
void AppConfig::SetCustomPromptToEngineEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    custom_prompt_to_engine_enabled = enabled;
}

// 261226_0001 Wave 0.2 Unit C: locked write of the Smart-Bypass pulse switch
// (the same F-02 discipline as SetLocalContextEnabled above: the same mutex_
// the whole-config serialiser holds, so a runtime toggle can never interleave
// with an off-thread save iteration).
void AppConfig::SetSmartBypassPulse(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    smart_bypass_pulse = enabled;
}

// 261226_0001 Wave 1 follow-up Unit D2: same locked-verb discipline as
// SetSmartBypassPulse, shared by the hub, tray and direct double-click paths.
void AppConfig::SetBadgeVisible(bool visible) {
    std::lock_guard<std::mutex> lock(mutex_);
    badge_visible = visible;
}

// 261226_0001 Wave 0.2 Unit C review remediation (P1-2): locked write of the
// first-run sandbox record (the same F-02/I4 discipline as SetSmartBypassPulse
// above). wWinMain calls this ONLY after the card window was created.
void AppConfig::SetSandboxShown(bool shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    sandbox_shown = shown;
}

// 261226_0001 F6: locked write of the first-run interactive tutorial record
// (same locked-verb discipline as SetSandboxShown above). wWinMain calls this
// ONLY at completion or skip — never before the tutorial has been shown.
void AppConfig::SetTutorialShown(bool shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    tutorial_shown = shown;
}
// ---- V10F-R1 F-02 END hub-applied field write surface ---------------------

void AppConfig::SetSourceLanguage(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    source_language = std::move(value);
}

void AppConfig::SetTargetLanguage(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    target_language = std::move(value);
}

void AppConfig::SetLanguages(std::string source, std::string target) {
    std::lock_guard<std::mutex> lock(mutex_);
    source_language = std::move(source);
    target_language = std::move(target);
}

// Phase 3 (plan §2.3): locked pair mutators - both fields of one context
// update atomically under mutex_ so a snapshot never sees a half-applied pair.
// 261209_0001 U5: compare before either move, then advance only the target's
// own revision. Unsigned wrap makes a wrapped ledger identity fail closed.
void AppConfig::SetDragLanguages(std::string source, std::string target) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool target_changed = drag_target_language != target;
    drag_source_language = std::move(source);
    drag_target_language = std::move(target);
    if (target_changed) {
        ++drag_target_revision_;
    }
}

void AppConfig::SetTypeLanguages(std::string source, std::string target) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool target_changed = type_target_language != target;
    type_source_language = std::move(source);
    type_target_language = std::move(target);
    if (target_changed) {
        ++type_target_revision_;
    }
}

// F2 (session 260908_0003): plain bool under mutex_ (not std::atomic) - the
// same I4 discipline as the drag/type string fields it accompanies.
// 261209_0001 U5: provenance is independent of the target revision. Pin-only
// writes never advance drag_target_revision_.
void AppConfig::SetDragTargetPinned(bool pinned) {
    std::lock_guard<std::mutex> lock(mutex_);
    drag_target_pinned = pinned;
}

// ---- 261116_0003 P9b-3 PR9-12 BEGIN user_languages write surface --------
// The ONLY place this file mutates the user-language registry outside the load
// path (FromJsonString, which already holds mutex_). Every verb below takes the
// same mutex_ the whole-config serialiser takes, so a GUI edit can no longer
// interleave with a hook-thread / fx-worker SaveToFile() iteration. The P9b-3
// suite scans this region (markers included) to prove no other writer exists.
// Order of checks is deliberate: carrier (the edit would be discarded on save),
// then the entry exists, then the PR9-11 name verdict, then capacity.
bool AppConfig::HasUserLanguagesForwardCompatCarrierLocked() const {
    return !user_languages_forward_compat_json_.empty();
}

bool AppConfig::HasUserLanguagesForwardCompatCarrier() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return HasUserLanguagesForwardCompatCarrierLocked();
}

UserLanguageWriteResult AppConfig::AddUserLanguage(UserLanguage language) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    CleanUserLanguageNamesAtWrite(language);
    if (language.native_name.empty()) {
        return UserLanguageWriteResult::RejectedEmptyName; // the one required field
    }
    switch (ValidateUserLanguageName(language.native_name, language.english_name,
                                     user_languages)) {
        case UserLanguageNameVerdict::Reserved:
            return UserLanguageWriteResult::RejectedReservedName;
        case UserLanguageNameVerdict::Duplicate:
            return UserLanguageWriteResult::RejectedDuplicateName;
        case UserLanguageNameVerdict::Accepted:
            break;
    }
    if (user_languages.size() >= kMaxUserLanguages) {
        return UserLanguageWriteResult::RejectedCapacity;
    }
    user_languages.push_back(std::move(language));
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::UpdateUserLanguage(std::size_t index,
                                                      UserLanguage language) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    if (index >= user_languages.size()) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    CleanUserLanguageNamesAtWrite(language);
    if (language.native_name.empty()) {
        return UserLanguageWriteResult::RejectedEmptyName;
    }
    switch (ValidateUserLanguageName(language.native_name, language.english_name,
                                     user_languages, index)) {
        case UserLanguageNameVerdict::Reserved:
            return UserLanguageWriteResult::RejectedReservedName;
        case UserLanguageNameVerdict::Duplicate:
            return UserLanguageWriteResult::RejectedDuplicateName;
        case UserLanguageNameVerdict::Accepted:
            break;
    }
    user_languages[index] = std::move(language);
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::RemoveUserLanguage(std::size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    if (index >= user_languages.size()) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    user_languages.erase(user_languages.begin() + static_cast<std::ptrdiff_t>(index));
    return UserLanguageWriteResult::Applied;
}

// The stored-name address form (UserLanguageStoredName = the menu dispatch
// payload). FindUserLanguage is the app's single lookup; the offset back to a
// mutable entry keeps the const-correct public signature untouched.
namespace {

UserLanguage* FindMutableUserLanguage(std::vector<UserLanguage>& languages,
                                      std::string_view stored_name) {
    const UserLanguage* found = FindUserLanguage(languages, stored_name);
    if (found == nullptr) {
        return nullptr;
    }
    return &languages[static_cast<std::size_t>(found - languages.data())];
}

} // namespace

UserLanguageWriteResult AppConfig::RecordUserLanguageProbeResultFor(
    std::string_view stored_name,
    std::string_view engine,
    std::string_view model,
    const ProbeEvaluation& evaluation,
    std::string_view checked_at) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    UserLanguage* target = FindMutableUserLanguage(user_languages, stored_name);
    if (target == nullptr) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    if (key.engine.empty()) {
        return UserLanguageWriteResult::RejectedMissingProbeKey;
    }
    if (target->probes.size() >= kMaxUserLanguageProbes &&
        FindUserLanguageProbe(*target, key.engine, key.model) == nullptr) {
        // UpsertProbe would silently drop the new key at the cap; report it so
        // a re-test on a full cache is visible instead of a no-op.
        return UserLanguageWriteResult::RejectedCapacity;
    }
    RecordUserLanguageProbeResult(*target, key.engine, key.model, evaluation, checked_at);
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::RecordUserLanguageProbeOverrideFor(
    std::string_view stored_name,
    std::string_view engine,
    std::string_view model,
    UserLanguageProbeStatus status,
    std::string_view checked_at) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    if (status != UserLanguageProbeStatus::Supported &&
        status != UserLanguageProbeStatus::Unsupported) {
        return UserLanguageWriteResult::RejectedInvalidStatus; // an answer, not a state
    }
    UserLanguage* target = FindMutableUserLanguage(user_languages, stored_name);
    if (target == nullptr) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    if (key.engine.empty()) {
        return UserLanguageWriteResult::RejectedMissingProbeKey;
    }
    if (target->probes.size() >= kMaxUserLanguageProbes &&
        FindUserLanguageProbe(*target, key.engine, key.model) == nullptr) {
        return UserLanguageWriteResult::RejectedCapacity;
    }
    RecordUserLanguageProbeOverride(*target, key.engine, key.model, status, checked_at);
    return UserLanguageWriteResult::Applied;
}

UserLanguageWriteResult AppConfig::ClearUserLanguageProbeOverrideFor(
    std::string_view stored_name,
    std::string_view engine,
    std::string_view model) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (HasUserLanguagesForwardCompatCarrierLocked()) {
        return UserLanguageWriteResult::RefusedForwardCompatCarrier;
    }
    UserLanguage* target = FindMutableUserLanguage(user_languages, stored_name);
    if (target == nullptr) {
        return UserLanguageWriteResult::RejectedNotFound;
    }
    // Idempotent by design: clearing an override that is not set is the
    // requested end state, not an error.
    const UserLanguageProbeKey key = MakeUserLanguageProbeKey(engine, model);
    ClearUserLanguageProbeOverride(*target, key.engine, key.model);
    return UserLanguageWriteResult::Applied;
}

// ---- 261116_0003 P9b-3 PR9-12 END user_languages write surface ---------

std::string AppConfig::ToJsonString() const {
    std::lock_guard<std::mutex> lock(mutex_); // I4
    return ToJsonStringLocked();
}

std::string AppConfig::ToJsonStringLocked() const {
    // Caller MUST hold mutex_ (ToJsonString / SaveToFileLocked).
    // 261231_P2 FIX-050: the unknown-key carrier for THIS object (see
    // UnknownKeyCarrier above). It is re-emitted at the end of each owning
    // block; an object that never loaded an unknown key renders no extra
    // bytes, so every existing byte-identity pin stays green.
    // The carrier lives in user_languages_forward_compat_version_raw_
    // whenever the newer-schema user_languages carrier is NOT armed
    // (see EncodeUnknownKeyCarrier above).
    const UnknownKeyCarrier unknown_keys =
        user_languages_forward_compat_json_.empty()
            ? DecodeUnknownKeyCarrier(user_languages_forward_compat_version_raw_)
            : UnknownKeyCarrier{};
    std::ostringstream ss;
    ss << "{\n";
    ss << "  \"ui_language\": \"" << EscapeJsonString(ui_language) << "\",\n";
    ss << "  \"ui_theme\": \"" << EscapeJsonString(NormalizeUiTheme(ui_theme)) << "\",\n";
    ss << "  \"engine_type\": \"" << EscapeJsonString(engine_type) << "\",\n";
    ss << "  \"model_path\": \"" << EscapeJsonString(model_path) << "\",\n";
    // REQ-045 P4-5 (item 3a-2): ALWAYS serialized so a round trip preserves
    // the user's third-party model pick (same sticky-key policy as model_path).
    ss << "  \"user_model_id\": \"" << EscapeJsonString(user_model_id) << "\",\n";
    ss << "  \"source_language\": \"" << EscapeJsonString(source_language) << "\",\n";
    ss << "  \"target_language\": \"" << EscapeJsonString(target_language) << "\",\n";
    // Phase 3 (plan §2.3): the four context keys are ALWAYS serialized; the
    // sticky distinction lives in FromJsonString's key-presence check, and the
    // defaults-vs-user values are observationally identical until mutated.
    ss << "  \"drag_source_language\": \"" << EscapeJsonString(drag_source_language) << "\",\n";
    ss << "  \"drag_target_language\": \"" << EscapeJsonString(drag_target_language) << "\",\n";
    ss << "  \"drag_target_pinned\": " << (drag_target_pinned ? "true" : "false") << ",\n";
    ss << "  \"type_source_language\": \"" << EscapeJsonString(type_source_language) << "\",\n";
    ss << "  \"type_target_language\": \"" << EscapeJsonString(type_target_language) << "\",\n";
    // 261116_0003 P9a (plan §3 D5/D6): the user-language block and its schema
    // version are ALWAYS serialized (an empty registry as "[]"), same sticky-key
    // policy as the other blocks - the version stays visible and a round trip
    // cannot lose it. A block written by a NEWER schema version is re-emitted
    // verbatim together with ITS declared version (kUserLanguagesSchemaVersion),
    // so the next load keeps preserving it instead of reinterpreting it.
    const bool preserving_forward_compat = !user_languages_forward_compat_json_.empty();
    // 261116_0003 P9a fix PR9-09: a parsed newer version round-trips as its
    // integer; an unparseable one ("abc", "2junk") round-trips as its ORIGINAL
    // text, never as a number this build never saw.
    // 261116_0003 P9a fix2 PR10-01: that preserved text is emitted as a QUOTED,
    // escaped JSON string. The text is kept RAW in memory (never interpreted
    // as a version), so re-emitting it unquoted let a crafted
    // `"user_languages_version": "2\", \"cloud_fallback_enabled\": true"`
    // fabricate sibling config keys on the next save (the sibling-key class
    // PR9-04 closed for the block value). The read side DOES decode the
    // emission: the reader's ParseString unescapes the quoted form back to
    // the same text, so the carrier still round-trips.
    // 261116_0003 P9a fix2 PR10-02: an empty or whitespace-only version text
    // takes the same quoted path (it emits `""`), so the carrier is never armed
    // with the 0 numeric sentinel whose next load reads as "current version"
    // and half-parses the preserved newer block as v1.
    const std::string emitted_user_languages_version =
        preserving_forward_compat
            ? (user_languages_forward_compat_version_text_
                   ? "\"" + EscapeJsonString(user_languages_forward_compat_version_raw_) + "\""
                   : std::to_string(user_languages_forward_compat_version_))
            : std::to_string(kUserLanguagesSchemaVersion);
    ss << "  \"user_languages_version\": " << emitted_user_languages_version << ",\n";
    ss << "  \"user_languages\": "
       << SerializeUserLanguages(user_languages, user_languages_forward_compat_json_) << ",\n";
    ss << "  \"auto_send\": " << (auto_send.load(std::memory_order_relaxed) ? "true" : "false") << ",\n";
    ss << "  \"sound_enabled\": " << (sound_enabled.load(std::memory_order_relaxed) ? "true" : "false") << ",\n";
    // 261108_0002 (WS3): ALWAYS serialized (same sticky-key policy as the
    // other toggles) so a round trip preserves the user's opt-in; the key is
    // absent on every pre-261108 config.json and then reads as false.
    ss << "  \"back_translation_enabled\": " << (back_translation_enabled.load(std::memory_order_relaxed) ? "true" : "false") << ",\n";
    ss << "  \"drag_to_translate\": " << (drag_to_translate ? "true" : "false") << ",\n";
    // 261226_0001 Wave 2 Unit E: ALWAYS serialized (same sticky-key policy as
    // the other toggles) so a round trip preserves the user's choice; a config
    // that never carried the key was seeded from drag_to_translate at load.
    ss << "  \"explain_on_drag\": " << (explain_on_drag ? "true" : "false") << ",\n";
    ss << "  \"explain_allow_openai_fallback\": "
       << (explain_allow_openai_fallback ? "true" : "false") << ",\n";
    ss << "  \"explain_cloud_consent\": " << (explain_cloud_consent ? "true" : "false") << ",\n";
    // 261229: the consent's origin companion rides DIRECTLY next to its bool
    // (the pair is written together) and is ALWAYS serialized (the sticky-key
    // policy, same as the bool); "" (every pre-261229 file) reads as "no
    // origin recorded" = legacy grant.
    ss << "  \"explain_cloud_consent_origin\": \""
       << EscapeJsonString(explain_cloud_consent_origin) << "\",\n";
    // 261226_0001 F8: the Explain model override is ALWAYS serialized (the
    // sticky-key policy) so the round trip preserves the user's pick; "" means
    // "follow the translate model" and is the value every pre-F8 file reads as.
    ss << "  \"explain_openai_model\": \"" << EscapeJsonString(explain_openai_model) << "\",\n";
    ss << "  \"explain_system_prompt\": \"" << EscapeJsonString(explain_system_prompt) << "\",\n";
    // 261226_0001 Wave 3 Unit F: ALWAYS serialized (same sticky-key policy as
    // the other toggles) so a round trip preserves the readiness flag; the key
    // is absent on every pre-261226 config.json and then reads as false.
    ss << "  \"account_auth_enabled\": " << (account_auth_enabled ? "true" : "false") << ",\n";
    ss << "  \"account_news_optin\": " << (account_news_optin ? "true" : "false") << ",\n";
    // 261226_0001 Wave 4a Unit G (T4a telemetry, blueprint §4.2): the six
    // additive telemetry keys are ALWAYS serialized (sticky-key policy) so a
    // round trip preserves the consent token and its D1 consent record.
    // telemetry_consent is a STRING token ("unset" | "granted" | "declined");
    // telemetry_last_sent_utc_date is "" or "YYYY-MM-DD".
    ss << "  \"telemetry_consent\": \"" << EscapeJsonString(telemetry_consent) << "\",\n";
    ss << "  \"telemetry_schema_version\": " << telemetry_schema_version << ",\n";
    ss << "  \"telemetry_last_sent_utc_date\": \""
       << EscapeJsonString(telemetry_last_sent_utc_date) << "\",\n";
    ss << "  \"telemetry_consent_at_utc\": \"" << EscapeJsonString(telemetry_consent_at_utc)
       << "\",\n";
    ss << "  \"telemetry_policy_version\": \"" << EscapeJsonString(telemetry_policy_version)
       << "\",\n";
    ss << "  \"telemetry_schema_hash\": \"" << EscapeJsonString(telemetry_schema_hash)
       << "\",\n";
    // 261226_0001 Wave 4a remediation P1-1/P1-3: the modal prompt
    // latch + the attempt-day cap (separate from the confirmed send date).
    ss << "  \"telemetry_prompt_shown\": "
       << (telemetry_prompt_shown ? "true" : "false") << ",\n";
    ss << "  \"telemetry_last_attempt_utc_date\": \""
       << EscapeJsonString(telemetry_last_attempt_utc_date) << "\",\n";
    // 261226_0001 Wave 0.2 Unit C: ALWAYS serialized (same sticky-key policy as
    // the other toggles) so a round trip preserves the user's choice; the key
    // is absent on every pre-261226 config.json and then reads as true.
    ss << "  \"smart_bypass_pulse\": " << (smart_bypass_pulse ? "true" : "false") << ",\n";
    ss << "  \"badge_visible\": " << (badge_visible ? "true" : "false") << ",\n";
    ss << "  \"cloud_fallback_enabled\": " << (cloud_fallback_enabled ? "true" : "false") << ",\n";
    // 261123_0001 ctx-pilot: ALWAYS serialized (same sticky-key policy as the
    // other toggles) so a round trip preserves the user's choice; the key is
    // absent on every pre-261123 config.json and then reads as false.
    ss << "  \"local_context_enabled\": " << (local_context_enabled ? "true" : "false") << ",\n";
    // 261231 A4: ALWAYS serialized (same sticky-key policy as the sibling
    // toggles); the key is absent on every pre-261231 config.json and then
    // reads as the compile-time default true (the kill switch is on).
    ss << "  \"custom_prompt_to_engine_enabled\": "
       << (custom_prompt_to_engine_enabled ? "true" : "false") << ",\n";
    // REQ-043 (plan §5.1-2): the engine_host block is ALWAYS serialized so a
    // round trip preserves the values (same sticky-key policy as the Phase 3
    // language keys).
    ss << "  \"engine_host\": {\n";
    ss << "    \"enabled\": " << (engine_host.enabled ? "true" : "false") << ",\n";
    ss << "    \"spawn\": " << (engine_host.spawn ? "true" : "false") << ",\n";
    ss << "    \"idle_exit_ms\": " << engine_host.idle_exit_ms << ",\n";
    // REQ-060: the two new keys are ALWAYS serialized too (same sticky-key
    // policy), so an untouched round trip writes back the defaults.
    ss << "    \"worker_idle_ms\": " << engine_host.worker_idle_ms << ",\n";
    ss << "    \"warmup\": " << (engine_host.warmup ? "true" : "false");
    // 261231_P2 FIX-050: unknown engine_host.* keys re-emitted verbatim
    // (the newline the known tail above used to carry now follows the
    // extension).
    EmitUnknownKeyMembers(ss, unknown_keys.engine_host, "    ");
    ss << "\n  },\n";
    // REQ-045 P4-3 (design §3b): the openai block is ALWAYS serialized so a
    // round trip preserves the values (same sticky-key policy as engine_host).
    // The key is written DPAPI-protected, never in cleartext.
    ss << "  \"openai\": {\n";
    ss << "    \"base_url\": \"" << EscapeJsonString(openai.base_url) << "\",\n";
    ss << "    \"model\": \"" << EscapeJsonString(openai.model) << "\",\n";
    // 261121_0001 U-H (contract C2): ALWAYS serialized like every other key of
    // this block (the sticky-key policy above), so a round trip cannot lose
    // the user's pick and a config.json written by this build always shows the
    // setting. The encoded value "" means UNSET: the request body then omits
    // the reasoning_effort key entirely (a non-reasoning model rejects it with
    // HTTP 400), which is why "" is the default and can never be confused with
    // the standard "none" effort value.
    ss << "    \"reasoning_effort\": \"" << EscapeJsonString(openai.reasoning_effort) << "\",\n";
    // 261229_0002 Wave 5: the Explain leg's own effort, ALWAYS serialized
    // (the sticky-key policy of this block). "" = follow the translate block's
    // reasoning_effort (the pre-Wave-5 shape); a non-empty value overrides the
    // ExplainCompletion body ONLY.
    ss << "    \"explain_reasoning_effort\": \"" << EscapeJsonString(openai.explain_reasoning_effort)
       << "\",\n";
    ss << "    \"api_key_dpapi\": \"" << EscapeJsonString(openai.api_key_dpapi) << "\",\n";
    ss << "    \"api_key_sha256\": \"" << EscapeJsonString(openai.api_key_sha256) << "\",\n";
    ss << "    \"http_consent_given\": " << (openai.http_consent_given ? "true" : "false") << ",\n";
    // V10F-R1 F-17: ALWAYS serialized (the sticky-key policy of this block),
    // so a round trip preserves the consented origin next to the consent
    // itself; "" is the default (no origin ever consented). The value is
    // JSON-escaped on the write side, so it can never break the file.
    ss << "    \"http_consent_origin\": \"" << EscapeJsonString(openai_http_consent_origin)
       << "\",\n";
    // 261203_0001 SP-1: the openai-GLOBAL system-prompt pair, emitted INSIDE
    // the block ONLY while the scope is non-inherit (the fold-gated emission
    // discipline — both keys are absent on every pre-SP-1 file, so an
    // untouched block round-trips byte-identical). Empty is custom+"" on the
    // wire; Builtin carries the override token alone. Inserted ahead of the
    // always-emitted temperature tail so the block keeps valid trailing
    // commas in every branch.
    if (openai_prompt.mode == SystemPromptMode::Custom ||
        openai_prompt.mode == SystemPromptMode::Empty) {
        ss << "    \"system_prompt\": \"" << EscapeJsonString(openai_prompt.text)
           << "\",\n";
        ss << "    \"system_prompt_override\": \"custom\",\n";
    } else if (openai_prompt.mode == SystemPromptMode::Builtin) {
        ss << "    \"system_prompt_override\": \"builtin\",\n";
    }
    // 261128_0001 (v0.10.11): the opt-in temperature pair, ALWAYS serialized
    // (the sticky-key policy of this block), so an untouched round trip writes
    // back the defaults (false / 0.2) and a pre-261128_0001 reader ignores
    // both keys (ApplyOpenAiConfigPair has no branch for them).
    ss << "    \"send_temperature\": " << (openai_send_temperature ? "true" : "false") << ",\n";
    ss << "    \"temperature\": " << openai_temperature << ",\n";
    // 261229_0002 Wave 5: the Explain leg's own opt-in pair, ALWAYS serialized
    // with the same sticky-key policy (a pre-Wave-5 reader ignores both keys).
    // false (the default) emits no "temperature" on the explain body at all —
    // the translate pair never leaks into the explain leg.
    ss << "    \"explain_send_temperature\": "
       << (explain_send_temperature ? "true" : "false") << ",\n";
    ss << "    \"explain_temperature\": " << explain_temperature;
    // 261230 (vision trust): the per-(origin, model) trust list, emitted ONLY
    // while non-empty (the openai_model_history posture: absent == no trust
    // entries, so every pre-261230 config.json round-trips byte-identical and
    // an older reader ignores the unknown in-block key).
    if (!openai_vision_trusted_models.empty()) {
        ss << ",\n    \"vision_trusted_models\": [";
        for (std::size_t i = 0; i < openai_vision_trusted_models.size(); ++i) {
            if (i != 0) {
                ss << ", ";
            }
            ss << "\"" << EscapeJsonString(openai_vision_trusted_models[i]) << "\"";
        }
        ss << "]";
    }
    // 261231 FIX 2: the one-time image-send consent record, emitted ONLY while
    // true (absent == the card still shows; a pre-261231 file round-trips
    // byte-identical and an older reader ignores the unknown in-block key).
    if (explain_image_consent_once) {
        ss << ",\n    \"explain_image_consent_once\": true";
        // 261231 FIX 5: the grant is bound to the canonical origin it was
        // confirmed for (emitted only alongside the true flag).
        ss << ",\n    \"explain_image_consent_origin\": \""
           << EscapeJsonString(explain_image_consent_origin) << "\"";
    }
    // 261231_P2 FIX-050: unknown openai.* keys re-emitted verbatim at the
    // end of the block (key order normalises; values keep their source
    // bytes).
    EmitUnknownKeyMembers(ss, unknown_keys.openai, "    ");
    ss << "\n  },\n";
    // 261203_0001 SP-1: the COMMON pair (two top-level keys), emitted ONLY
    // while the scope is non-inherit. A pre-SP-1 config.json has neither key,
    // so the round trip stays byte-identical until the user edits the scope.
    if (common_system_prompt.mode == SystemPromptMode::Custom ||
        common_system_prompt.mode == SystemPromptMode::Empty) {
        ss << "  \"system_prompt\": \"" << EscapeJsonString(common_system_prompt.text)
           << "\",\n";
        ss << "  \"system_prompt_override\": \"custom\",\n";
    } else if (common_system_prompt.mode == SystemPromptMode::Builtin) {
        ss << "  \"system_prompt_override\": \"builtin\",\n";
    }
    // 261122_0001 B-U1 + fix-A1 (R1-12): the library is emitted while
    // non-empty; an EMPTY library emits an explicit [] once the fold has been
    // touched (openai_profiles_set — a delete-all is a real edit the next
    // load must not migrate away). The key stays omitted only while never
    // set, keeping every pre-261122_0001 config.json byte-identical (the
    // openai_declared_languages precedent).
    if (!openai_profiles.empty()) {
        ss << "  \"openai_profiles\": " << SerializeOpenAiProfiles(openai_profiles) << ",\n";
    } else if (openai_profiles_set) {
        ss << "  \"openai_profiles\": [],\n";
    }
    // 261205_0002 S2: one shared bank, emitted only after an explicit touch.
    // Slot order is storage order; cleared slots become empty entries so the
    // three UI positions remain stable across save/load. No text is preseeded.
    if (system_prompt_presets_set) {
        const bool any_occupied = std::any_of(
            system_prompt_presets.begin(), system_prompt_presets.end(),
            [](const SystemPromptPresetEntry& preset) { return preset.occupied; });
        if (!any_occupied) {
            ss << "  \"system_prompt_presets\": [],\n";
        } else {
            ss << "  \"system_prompt_presets\": [";
            for (std::size_t i = 0; i < kSystemPromptPresetSlots; ++i) {
                if (i != 0) ss << ", ";
                const auto& preset = system_prompt_presets[i];
                if (preset.occupied) {
                    ss << "{\"name\": \"" << EscapeJsonString(preset.name)
                       << "\", \"text\": \"" << EscapeJsonString(preset.text) << "\"}";
                } else {
                    ss << "{\"name\": \"\", \"text\": \"\"}";
                }
            }
            ss << "],\n";
        }
    }
    // 261116_0003 P9c-1a: the OpenAI declared-language set, emitted ONLY while
    // non-empty. Unlike the openai block above (sticky keys, so an untouched
    // round trip rewrites the defaults), an EMPTY set carries no information:
    // "key absent" already means "not declared", so omitting it keeps every
    // pre-P9c config.json byte-identical and adds no noise to new ones. The
    // member holds the canonical form (registry codes, registry order), so the
    // emitted order is stable for any input order.
    if (!openai_declared_languages.empty()) {
        ss << "  \"openai_declared_languages\": [";
        for (std::size_t i = 0; i < openai_declared_languages.size(); ++i) {
            if (i != 0) {
                ss << ", ";
            }
            ss << "\"" << EscapeJsonString(openai_declared_languages[i]) << "\"";
        }
        ss << "],\n";
    }
    // 261226_0001 F8: the model-id history, emitted ONLY while non-empty (the
    // openai_declared_languages posture: absent == no history, so every pre-F8
    // config.json stays byte-identical and an untouched new file adds no noise).
    if (!openai_model_history.empty()) {
        ss << "  \"openai_model_history\": [";
        for (std::size_t i = 0; i < openai_model_history.size(); ++i) {
            if (i != 0) {
                ss << ", ";
            }
            ss << "\"" << EscapeJsonString(openai_model_history[i]) << "\"";
        }
        ss << "],\n";
    }
    // 261203_0001 SP-1: the local / user_gguf scope objects, emitted ONLY
    // while the respective scope is non-inherit. Both are NEW top-level
    // objects (assumption A2) whose only members are the pair; absent on
    // every pre-SP-1 file, so the round trip stays byte-identical until a
    // scope is edited. Empty is custom+"" on the wire; Builtin carries the
    // override token alone.
    if (local_prompt.mode != SystemPromptMode::Inherit) {
        ss << "  \"local\": {\n";
        if (local_prompt.mode == SystemPromptMode::Custom ||
            local_prompt.mode == SystemPromptMode::Empty) {
            ss << "    \"system_prompt\": \"" << EscapeJsonString(local_prompt.text)
               << "\",\n";
            ss << "    \"system_prompt_override\": \"custom\"\n";
        } else {
            ss << "    \"system_prompt_override\": \"builtin\"\n";
        }
        ss << "  },\n";
    }
    if (user_gguf_prompt.mode != SystemPromptMode::Inherit) {
        ss << "  \"user_gguf\": {\n";
        if (user_gguf_prompt.mode == SystemPromptMode::Custom ||
            user_gguf_prompt.mode == SystemPromptMode::Empty) {
            ss << "    \"system_prompt\": \"" << EscapeJsonString(user_gguf_prompt.text)
               << "\",\n";
            ss << "    \"system_prompt_override\": \"custom\"\n";
        } else {
            ss << "    \"system_prompt_override\": \"builtin\"\n";
        }
        ss << "  },\n";
    }
    ss << "  \"diag_log_enabled\": " << (diag_log_enabled ? "true" : "false") << ",\n";
    ss << "  \"diag_log_content\": " << (diag_log_content ? "true" : "false") << ",\n";
    ss << "  \"privacy_notice_shown\": " << (privacy_notice_shown ? "true" : "false") << ",\n";
    // 261226_0001 Wave 0.2 Unit C: ALWAYS serialized (same sticky-key policy);
    // a pre-261226 config.json lacks the key and reads as false (card eligible).
    ss << "  \"sandbox_shown\": " << (sandbox_shown ? "true" : "false") << ",\n";
    // 261226_0001 F6: ALWAYS serialized (same sticky-key policy); a pre-261226
    // config.json lacks the key and reads as false (tutorial eligible once).
    ss << "  \"tutorial_shown\": " << (tutorial_shown ? "true" : "false") << ",\n";
    ss << "  \"drag_hotkey\": \"" << EscapeJsonString(drag_hotkey) << "\",\n";
    ss << "  \"hotkey_toggle\": \"" << EscapeJsonString(hotkey_toggle) << "\",\n";
    ss << "  \"hotkey_lang\": \"" << EscapeJsonString(hotkey_lang) << "\",\n";
    ss << "  \"hotkey_mode\": \"" << EscapeJsonString(hotkey_mode) << "\",\n";
    // V10F (L4-C, session 261122_0002 P2-D): the explicit selection-translate
    // combo. Emitted next to the other hotkeys so a reader sees the whole
    // hotkey surface in one block; a pre-V10F config.json has no such key and
    // keeps the compile-time default (the FromJsonString branch below leaves
    // the member untouched on absence, the REQ-201/diag-key precedent).
    ss << "  \"hotkey_selection_translate\": \"" << EscapeJsonString(hotkey_selection_translate) << "\",\n";
    // 261226_0001 Wave 2 Unit E: the optional selection-explain hotkey (default
    // "" = unset); always serialized so a round trip keeps a bound chord.
    ss << "  \"hotkey_explain_selection\": \"" << EscapeJsonString(hotkey_explain_selection) << "\",\n";
    ss << "  \"temperature\": " << temperature << ",\n";
    ss << "  \"top_p\": " << top_p << ",\n";
    ss << "  \"top_k\": " << top_k << ",\n";
    ss << "  \"repetition_penalty\": " << repetition_penalty << ",\n";
    // 261229 W5: the shared reading-text zoom, emitted ONLY while it differs
    // from the 1.0 default (the openai_declared_languages / openai_model_history
    // fold-gated posture): an untouched config.json stays byte-identical, and
    // an absent key reads back as the 1.0 default in the parser below.
    // The epsilon keeps a float-rounding residue of a -/+ round trip
    // (e.g. 1.0 - 0.15 + 0.15 -> 0.99999994) from printing as a bare "1".
    if (std::fabs(tooltip_font_scale - 1.0f) > 1e-4f) {
        ss << "  \"tooltip_font_scale\": " << tooltip_font_scale << ",\n";
    }
    ss << "  \"badge_x\": " << badge_x << ",\n";
    ss << "  \"badge_y\": " << badge_y;
    // 261231_P2 FIX-050: unknown top-level keys re-emitted verbatim at
    // the end of the document (the badge_y line above no longer carries
    // the final newline; the block close supplies it).
    EmitUnknownKeyMembers(ss, unknown_keys.top_level, "  ");
    ss << "\n}\n";
    return ss.str();
}

bool AppConfig::FromJsonString(std::string_view json) {
    SimpleJsonReader reader(json);
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!reader.ParseObject(pairs)) {
        // 261231_P2 FIX-050: a failed load keeps defaults; clear the
        // in-object unknown-key carrier so a previous document's keys
        // cannot leak into the next save.
        const std::lock_guard<std::mutex> lock(mutex_);
        if (user_languages_forward_compat_json_.empty()) {
            user_languages_forward_compat_version_raw_.clear();
        }
        return false; // Retain defaults on parse failure
    }

    const std::lock_guard<std::mutex> lock(mutex_); // I4: writes are visible to all reader threads
    // 261231_P2 FIX-050: the in-object unknown-key carrier is rebuilt
    // from THIS document at the end of the parse (after the
    // user_languages block decided which use the shared member has).
    // 261209_0001 U5: identities describe this process's target-value history,
    // not persisted config history. Every successful load starts a new epoch.
    type_target_revision_ = 0;
    drag_target_revision_ = 0;
    bool has_new_schema = false; // Phase 3: drag_target_language key present?
    // 261226_0001 Wave 2 Unit E: the Explain bar toggle's PRESENCE flag. An
    // absent key seeds from drag_to_translate (after the loop, once every key
    // is parsed) and marks the load for an immediate persist.
    bool has_explain_on_drag_key = false;
    // 261226_0001 Wave 4a Unit G (T4a telemetry): deferred consent-state
    // normalization (schema-version reset) after the loop.
    int raw_telemetry_schema_version = 0;
    bool has_telemetry_schema_version_key = false;
    // 261116_0003 P9a: the user-language block is DEFERRED to after the loop.
    // The version key may appear after the array in a hand-edited file, and the
    // version decides whether the array is parsed or preserved verbatim.
    // 261116_0003 P9a fix PR9-04/PR9-09: the block value is the RAW source
    // text (the reader captured it undecoded), and the version text is kept
    // for the strict digit-only validation below.
    std::string raw_user_languages;
    bool has_user_languages_key = false;
    std::string raw_user_languages_version;
    bool has_user_languages_version_key = false;
    // 261116_0003 P9c-1a: the declared-language array is captured RAW too (an
    // array value always is) and parsed after the loop.
    std::string raw_openai_declared_languages;
    bool has_openai_declared_languages_key = false;
    // 261226_0001 F8: the model-id history array (same RAW capture posture);
    // normalized after the loop.
    std::string raw_openai_model_history;
    bool has_openai_model_history_key = false;
    // 261122_0001 B-U1: the profile library array is captured RAW (the same
    // posture) and parsed after the loop, next to the migration check.
    std::string raw_openai_profiles;
    bool has_openai_profiles_key = false;
    // 261205_0002 S2: capture the optional preset bank raw to preserve value types.
    std::string raw_system_prompt_presets;
    bool has_system_prompt_presets_key = false;
    // 261203_0001 SP-1: the COMMON pair rides the top level as two decoded
    // string keys (scalar posture, like the other top-level strings); the
    // scope is normalized after the loop next to the other deferred blocks.
    std::string raw_common_system_prompt_text;
    bool has_common_system_prompt_text_key = false;
    std::string raw_common_system_prompt_override;
    bool has_common_system_prompt_override_key = false;
    for (const auto& [k, v] : pairs) {
        if (k == "ui_language") {
            ui_language = v;
        } else if (k == "ui_theme") {
            ui_theme = NormalizeUiTheme(v);
        } else if (k == "engine_type") {
            engine_type = v;
        } else if (k == "model_path") {
            model_path = v;
        } else if (k == "user_model_id") {
            // REQ-045 P4-5 (item 3a-2): key absent on every pre-REQ-045
            // config.json => the field keeps its compile-time default ""
            // (the pinned Hy-MT2 model keeps serving, AC-4).
            user_model_id = v;
        } else if (k == "source_language") {
            source_language = v;      // legacy
        } else if (k == "target_language") {
            target_language = v;      // legacy
        } else if (k == "drag_source_language") {
            drag_source_language = v;
        } else if (k == "drag_target_language") {
            drag_target_language = v;
            has_new_schema = true;
        } else if (k == "drag_target_pinned") {
            // F2: user-picked target provenance. Key absent on every pre-F2
            // config => pinned stays false (AUTO default, re-pivotable),
            // which is the correct backward-compatible reading.
            drag_target_pinned = (v == "true");
        } else if (k == "type_source_language") {
            type_source_language = v;
        } else if (k == "type_target_language") {
            type_target_language = v;
        } else if (k == "auto_send") {
            auto_send.store(v == "true", std::memory_order_relaxed);
        } else if (k == "sound_enabled") {
            sound_enabled.store(v == "true", std::memory_order_relaxed);
        } else if (k == "back_translation_enabled") {
            // 261108_0002 (WS3): key absent on every pre-261108 config.json =>
            // the field keeps its compile-time default false (opt-in card).
            back_translation_enabled.store(v == "true", std::memory_order_relaxed);
        } else if (k == "drag_to_translate") {
            drag_to_translate = (v == "true");
        } else if (k == "smart_bypass_pulse") {
            // 261226_0001 Wave 0.2 Unit C: key absent on every pre-261226
            // config.json => the field keeps its compile-time default true.
            smart_bypass_pulse = (v == "true");
        } else if (k == "badge_visible") {
            // 261226_0001 Wave 1 follow-up Unit D2: absent keeps true, matching
            // the pre-persistence startup behavior.
            badge_visible = (v == "true");
        } else if (k == "cloud_fallback_enabled") {
            cloud_fallback_enabled = (v == "true");
        } else if (k == "local_context_enabled") {
            // 261123_0001 ctx-pilot: key absent on every pre-261123 config.json
            // => the field keeps its compile-time default false (the pilot
            // starts disabled). The same tolerant bool discipline as the
            // sibling bools: only the exact string "true" reads as true.
            local_context_enabled = (v == "true");
        } else if (k == "custom_prompt_to_engine_enabled") {
            // 261231 A4: key absent on every pre-261231 config.json => the
            // field keeps its compile-time default true (the kill switch is
            // on). Same tolerant bool discipline as the sibling bools: only
            // the exact string "true" reads as true, so a malformed value
            // fails CLOSED (no custom prompt reaches the engine).
            custom_prompt_to_engine_enabled = (v == "true");
        } else if (k == "engine_host") {
            // REQ-043: nested block captured verbatim by the reader; absent
            // on every pre-REQ-043 config.json => the defaults survive.
            ParseEngineHostBlock(v, engine_host);
        } else if (k == "openai") {
            // REQ-045 P4-3: nested block captured verbatim by the reader;
            // absent on every pre-REQ-045 config.json => the defaults survive.
            ParseOpenAiBlock(v, openai);
            // V10F-R1 F-17: the consent origin rides the same raw block (the
            // active block only; profile entries carry no scope).
            openai_http_consent_origin = ParseOpenAiHttpConsentOrigin(v);
            // 261128_0001 (v0.10.11): the opt-in temperature pair rides the
            // same raw block (the ParseOpenAiHttpConsentOrigin posture —
            // absent keys -> compile-time defaults false / 0.2f, so every
            // pre-261128_0001 config loads with the send OFF).
            const OpenAiTemperatureControls temperature_controls =
                ParseOpenAiTemperatureControls(v);
            openai_send_temperature = temperature_controls.send_temperature;
            openai_temperature = temperature_controls.temperature;
            // 261229_0002 Wave 5: the Explain leg's own pair rides the same raw
            // block (absent keys -> false / 0.2f, so the explain body keeps the
            // pre-Wave-5 default shape until the user opts in here).
            explain_send_temperature = temperature_controls.explain_send_temperature;
            explain_temperature = temperature_controls.explain_temperature;
            // 261203_0001 SP-1: the openai-GLOBAL system-prompt pair rides
            // the same raw block (the same posture — absent keys ->
            // Inherit+untouched, so every pre-SP-1 config loads untouched and
            // the request bytes stay identical).
            openai_prompt = ParseSystemPromptPair(v);
            // 261230 (vision trust): the (origin|model) trust list rides the
            // same raw block (the ParseOpenAiHttpConsentOrigin posture: absent
            // key -> empty list, so every pre-261230 config loads untrusted).
            openai_vision_trusted_models = ParseOpenAiVisionTrustedModels(v);
            // 261231 FIX 2: the one-time image-send consent record rides the
            // same raw block; absent -> false (every pre-261231 config still
            // asks for its first image consent).
            explain_image_consent_once = ParseOpenAiExplainImageConsentOnce(v);
            // 261231 FIX 5: the origin the grant belongs to rides the same
            // raw block; absent -> empty (the gate re-asks once).
            explain_image_consent_origin = ParseOpenAiExplainImageConsentOrigin(v);
        } else if (k == "system_prompt") {
            // 261203_0001 SP-1: the COMMON pair's payload (a top-level
            // string, decoded by the reader). Key absent on every pre-SP-1
            // config.json => the scope stays Inherit+untouched (handled with
            // its sibling key after the loop).
            raw_common_system_prompt_text = v;
            has_common_system_prompt_text_key = true;
        } else if (k == "system_prompt_override") {
            raw_common_system_prompt_override = v;
            has_common_system_prompt_override_key = true;
        } else if (k == "local") {
            // 261203_0001 SP-1: NEW top-level object, captured RAW by the
            // reader; parsed through the shared choke. A PRESENT object is
            // authoritative for the scope; an ABSENT key keeps the member
            // (the reader-wide top-level convention).
            if (SystemPromptScopeState parsed = ParseSystemPromptPair(v); parsed.touched) {
                local_prompt = std::move(parsed);
            }
        } else if (k == "user_gguf") {
            // 261203_0001 SP-1: the user-GGUF scope object (the "local"
            // discipline verbatim).
            if (SystemPromptScopeState parsed = ParseSystemPromptPair(v); parsed.touched) {
                user_gguf_prompt = std::move(parsed);
            }
        } else if (k == "openai_declared_languages") {
            // 261116_0003 P9c-1a: an ARRAY value is captured RAW by the reader
            // (the same path engine_host takes for its object), so the text is
            // parsed after the loop, next to the publish that mirrors it into
            // the engine-view filter.
            raw_openai_declared_languages = v;
            has_openai_declared_languages_key = true;
        } else if (k == "openai_profiles") {
            // 261122_0001 B-U1: an ARRAY value is captured RAW by the reader,
            // parsed after the loop next to the migration check (the key's
            // PRESENCE suppresses the synthesis, so both need their flags).
            raw_openai_profiles = v;
            has_openai_profiles_key = true;
        } else if (k == "system_prompt_presets") {
            raw_system_prompt_presets = v;
            has_system_prompt_presets_key = true;
        } else if (k == "user_languages_version") {
            // 261116_0003 P9a fix PR9-09: the text is validated STRICTLY
            // (digit-only) in the deferred handling below; a non-numeric or
            // newer version is never guessed at as the current version.
            raw_user_languages_version = v;
            has_user_languages_version_key = true;
        } else if (k == "user_languages") {
            // 261116_0003 P9a: deferred (see the declaration above).
            raw_user_languages = v;
            has_user_languages_key = true;
        } else if (k == "diag_log_enabled") {
            // REQ-201: key absent on every pre-260911 config.json => the field
            // keeps its compile-time default false (opt-in log FILE sink — the
            // release posture ships with logging OFF).
            diag_log_enabled = (v == "true");
        } else if (k == "diag_log_content") {
            // REQ-003: key absent on every pre-260909 config.json => the field
            // keeps its compile-time default false (opt-in content logging).
            diag_log_content = (v == "true");
        } else if (k == "privacy_notice_shown") {
            // REQ-208/SEC-1: key absent on every pre-260911 config.json => the
            // field keeps its compile-time default false, so a fresh install
            // fires the first-run privacy popup (the blocking serving gate —
            // design 144800 §2.3/§2.6 option (i)).
            privacy_notice_shown = (v == "true");
        } else if (k == "sandbox_shown") {
            // 261226_0001 Wave 0.2 Unit C: key absent on every pre-261226
            // config.json => the field keeps its compile-time default false
            // (the first-run sandbox card stays eligible once).
            sandbox_shown = (v == "true");
        } else if (k == "tutorial_shown") {
            // 261226_0001 F6: key absent on every pre-261226 config.json =>
            // the field keeps its compile-time default false, so the first-run
            // interactive tutorial stays eligible once.
            tutorial_shown = (v == "true");
        } else if (k == "drag_hotkey") {
            drag_hotkey = v;
        } else if (k == "badge_x") {
            try { badge_x = std::stoi(v); } catch (...) {}
        } else if (k == "badge_y") {
            try { badge_y = std::stoi(v); } catch (...) {}
        } else if (k == "hotkey_toggle") {
            hotkey_toggle = v;
        } else if (k == "hotkey_lang") {
            hotkey_lang = v;
        } else if (k == "hotkey_mode") {
            hotkey_mode = v;
        } else if (k == "explain_on_drag") {
            // 261226_0001 Wave 2 Unit E: PRESENT key is authoritative. The
            // absent-key seeding runs after the loop (from drag_to_translate).
            explain_on_drag = (v == "true");
            has_explain_on_drag_key = true;
        } else if (k == "explain_allow_openai_fallback") {
            // Key absent on every pre-261226 config.json => keeps false.
            explain_allow_openai_fallback = (v == "true");
        } else if (k == "explain_cloud_consent") {
            // SEC-04 dedicated cloud consent: absent => false (never inferred
            // from cloud_fallback_enabled or the engine type).
            explain_cloud_consent = (v == "true");
        } else if (k == "explain_cloud_consent_origin") {
            // 261229: the origin companion of the consent bool (a decoded
            // top-level string, the explain_openai_model posture). Absent =>
            // "" = legacy grant with no recorded host, which the egress gate
            // treats exactly as before. A garbage/non-matching value can only
            // INVALIDATE a grant at the gate (fail closed), so no repair here.
            explain_cloud_consent_origin = v;
        } else if (k == "explain_system_prompt") {
            // 261226_0001 F4: plain string only. Validate the raw JSON type and
            // byte cap before accepting; an over-cap/non-string value is ignored
            // and never joins the translation Invalid/save-refusal contract.
            // 261226_0001 3-seat remediation (seat B P2): the cap is measured on
            // the DECODED value, the same unit SetExplainSystemPrompt caps on
            // save (CapOpenAiConfigField over the decoded bytes). Measuring the
            // raw escaped bytes here made an escape-heavy prompt (newlines,
            // quotes, backslashes) that SAVED at the 16384-byte cap fail the
            // reload check and be silently dropped.
            std::vector<std::pair<std::string, std::string>> raw_pairs;
            SimpleJsonReader raw_reader(json);
            if (raw_reader.ParseObject(raw_pairs, true)) {
                for (const auto& [raw_key, raw_value] : raw_pairs) {
                    if (raw_key == k && raw_value.size() >= 2 &&
                        raw_value.front() == '\"' && raw_value.back() == '\"' &&
                        v.size() <= kMaxSystemPromptConfigBytes) {
                        explain_system_prompt = v;
                    }
                }
            }
        } else if (k == "explain_openai_model") {
            // 261226_0001 F8: the Explain model override. Absent => "" = follow
            // the translate model (every pre-F8 config.json). The value is a
            // raw model id; the writer escapes it, so the reader's decoded text
            // round-trips unchanged.
            explain_openai_model = v;
        } else if (k == "openai_model_history") {
            // 261226_0001 F8: an ARRAY value is captured RAW by the reader;
            // normalized (cap / trim / dedupe) after the loop.
            raw_openai_model_history = v;
            has_openai_model_history_key = true;
        } else if (k == "account_auth_enabled") {
            // 261226_0001 Wave 3 Unit F; v0.10.14 FIX-1 F1: absent => the
            // compile-time default TRUE (email/password sign-in is the
            // working path); an explicit "false" still restores the full
            // zero-surface gate.
            account_auth_enabled = (v == "true");
        } else if (k == "account_news_optin") {
            // 261226_0001 Wave 3 Unit F (D5): absent => false (server
            // default verified OFF; UI lands with Wave 4b).
            account_news_optin = (v == "true");
        } else if (k == "telemetry_consent") {
            // 261226_0001 Wave 4a Unit G: absent => "unset" (the one-time
            // modal is still due; NEVER defaulted to granted). Normalized
            // after the loop.
            telemetry_consent = v;
        } else if (k == "telemetry_schema_version") {
            // Deferred normalization: any version != the current schema
            // resets the consent to "unset" (re-prompt) after the loop.
            raw_telemetry_schema_version = 0;
            try {
                raw_telemetry_schema_version = std::stoi(v);
            } catch (...) {
                raw_telemetry_schema_version = 0;
            }
            has_telemetry_schema_version_key = true;
        } else if (k == "telemetry_last_sent_utc_date") {
            telemetry_last_sent_utc_date = v;
        } else if (k == "telemetry_consent_at_utc") {
            telemetry_consent_at_utc = v;
        } else if (k == "telemetry_policy_version") {
            telemetry_policy_version = v;
        } else if (k == "telemetry_schema_hash") {
            telemetry_schema_hash = v;
        } else if (k == "telemetry_prompt_shown") {
            telemetry_prompt_shown = (v == "true");
        } else if (k == "telemetry_last_attempt_utc_date") {
            telemetry_last_attempt_utc_date = v;
        } else if (k == "hotkey_explain_selection") {
            // Stored verbatim like every other hotkey_* field; unset/invalid
            // simply leaves the hotkey unregistered.
            hotkey_explain_selection = v;
        } else if (k == "hotkey_selection_translate") {
            // V10F (L4-C, 261122_0002 P2-D): stored verbatim, exactly like the
            // other hotkey_* fields - the pure ParseHotkey seam in hook
            // Start() owns validation and falls back to the default spec, so a
            // junk value here can never disable the flow or be re-saved as a
            // non-parseable combo by itself.
            hotkey_selection_translate = v;
        } else if (k == "temperature") {
            // SEC Batch B (Medium 3 hardening, accepted per 235914 §5): clamp at
            // the single JSON choke point. std::stof accepts quoted "nan"/"inf"
            // strings, so std::isfinite + range tests run here; a non-finite or
            // out-of-range value falls back to the field default (config.hpp
            // sampler note: 0.0f/0.6f/20/1.0f since v0.10.7 U4, Batch 2 grid 260913_0002).
            // Upper-edge temperature saturates to 2.0 (report spec); 0 stays
            // meaningful (engine greedy branch, engine.cpp L1004).
            try { float t = std::stof(v);
                  // (t > 2.0f ? 2.0f : t) saturation instead of std::min:
                  // <windows.h> above is included without NOMINMAX, so the
                  // min macro would corrupt the std::min qualified call.
                  temperature = (std::isfinite(t) && t >= 0.0f) ? (t > 2.0f ? 2.0f : t) : 0.0f; } catch (...) {}
        } else if (k == "top_p") {
            try { float p = std::stof(v);
                  top_p = (std::isfinite(p) && p > 0.0f && p <= 1.0f) ? p : 0.6f; } catch (...) {}
        } else if (k == "top_k") {
            try { int k_ = std::stoi(v);
                  top_k = (k_ >= 0 && k_ <= 1000) ? k_ : 20; } catch (...) {}
        } else if (k == "repetition_penalty") {
            try { float r = std::stof(v);
                  repetition_penalty = (std::isfinite(r) && r >= 1.0f && r <= 2.0f) ? r : 1.0f; } catch (...) {}
        } else if (k == "tooltip_font_scale") {
            // 261229 W5: shared reading-text zoom. Fail-soft like the sampling
            // floats above: unparseable / non-finite ("nan"/"inf" parse through
            // std::stof) keeps the 1.0 default; a FINITE value is stored RAW.
            // The clamp lives on READ (src/ui/text_zoom.hpp's TextZoomScale()),
            // so a hand-edited out-of-range value clamps when used instead of
            // being rewritten here.
            try { float z = std::stof(v);
                  if (std::isfinite(z)) tooltip_font_scale = z; } catch (...) {}
        }
    }
    // Phase 3 migration (plan §2.1): no new-schema keys => this is a pre-Phase-3
    // config.json. RESET the four context fields to the system defaults instead
    // of copying the legacy shared pair (REQ-020 alignment: copying e.g. a
    // legacy "Korean" into type_target_language would violate REQ-016's English
    // default). The legacy source_language/target_language keys stay parsed
    // (deprecated schema members, Batch 2 removes the last runtime reads).
    // The next SaveToFile persists the new keys, so from then on the values are
    // sticky (REQ-008/009). ResolveDragDefaultTarget() locks nothing - mutex_ is
    // non-recursive but the call is safe (pure read-only locale query).
    if (!has_new_schema) {
        drag_source_language = "Auto Detect";              // REQ-006
        drag_target_language = ResolveDragDefaultTarget(); // REQ-007 (OS lang)
        drag_target_pinned = false;                         // F2: never-touched default
        type_source_language = "Auto Detect";              // REQ-015
        type_target_language = "English";                  // REQ-016
    }
    if (has_user_languages_key) {
        // 261116_0003 P9a fix PR9-09: STRICT digit-only version parse; an
        // ABSENT key is version 1. Anything else, an unparseable text
        // ("abc", "2junk") or a parsed version newer than this build, is never
        // guessed at: the block is preserved verbatim (forward compat,
        // kUserLanguagesSchemaVersion) so a downgrade cannot half-read it.
        int declared_version = kUserLanguagesSchemaVersion;
        bool version_is_current = true;
        bool version_digits_only = false;
        std::string version_text;
        if (has_user_languages_version_key) {
            version_text = std::string(TrimAsciiSpaceView(raw_user_languages_version));
            version_digits_only = !version_text.empty() &&
                std::all_of(version_text.begin(), version_text.end(),
                            [](char c) { return c >= '0' && c <= '9'; });
            if (version_digits_only) {
                try {
                    declared_version = std::stoi(version_text);
                } catch (...) {
                    // A digit run outside int range: the raw text is the only
                    // faithful form, so it takes the verbatim round trip too.
                    version_digits_only = false;
                    declared_version = kUserLanguagesSchemaVersion + 1;
                }
            }
            version_is_current =
                version_digits_only && declared_version <= kUserLanguagesSchemaVersion;
        }
        // The block is authoritative when PRESENT (it replaces the in-memory
        // registry, so a save-after-load round trip is lossless); when the key
        // is ABSENT the field keeps its current value, exactly like every other
        // key in this reader.
        if (!version_is_current) {
            // 261116_0003 P9a fix PR9-04: the carrier preserves ONLY a
            // bracket-balanced ARRAY span, re-emitted byte-identically (the
            // raw capture was never decoded, so a string value keeps its
            // quotes and escapes and can never be re-emitted unquoted to
            // fabricate sibling config keys). A non-array value FAILS CLOSED:
            // no carrier, the registry reads empty and the next save writes a
            // clean current-version block.
            // 261116_0003 P9a fix2 PR10-04: eligibility scans to the matching
            // ']' instead of testing the first/last byte, and the stored span
            // is that balanced group alone (a trailing "// next-version note"
            // is trivia, not part of the array value).
            const std::string_view trimmed_block = TrimAsciiSpaceView(raw_user_languages);
            std::string carrier_block;
            if (IsSingleJsonArraySpan(trimmed_block, carrier_block)) {
                user_languages_forward_compat_json_ = std::move(carrier_block);
                if (version_digits_only) {
                    user_languages_forward_compat_version_ = declared_version;
                    user_languages_forward_compat_version_raw_.clear();
                    user_languages_forward_compat_version_text_ = false;
                } else {
                    user_languages_forward_compat_version_ = 0;
                    user_languages_forward_compat_version_raw_ = version_text;
                    // 261116_0003 P9a fix2 PR10-02: text-typed version,
                    // including the EMPTY text an empty/whitespace-only
                    // `user_languages_version` yields. The save emits it
                    // quoted, so the next load preserves the block again
                    // instead of reading the old 0 sentinel as "current".
                    user_languages_forward_compat_version_text_ = true;
                }
            } else {
                user_languages_forward_compat_json_.clear();
                user_languages_forward_compat_version_ = 0;
                user_languages_forward_compat_version_raw_.clear();
                user_languages_forward_compat_version_text_ = false;
            }
            user_languages.clear();
        } else {
            user_languages_forward_compat_json_.clear();
            user_languages_forward_compat_version_ = 0;
            user_languages_forward_compat_version_raw_.clear();
            user_languages_forward_compat_version_text_ = false;
            std::vector<UserLanguage> parsed;
            ParseUserLanguagesBlock(raw_user_languages, parsed);
            user_languages = std::move(parsed);
        }
    }
    // 261116_0003 P9c-1a: mirror the declaration into the engine-view filter.
    // A PRESENT key replaces the set (the block is authoritative, the same rule
    // the user_languages block follows); an ABSENT key keeps the member's
    // current value, exactly like every other key in this reader. The publish
    // therefore runs on BOTH branches: the snapshot must always mirror the
    // member the menus are documented to render (a stale snapshot would filter
    // the OpenAI views with a set this document never named). The publish
    // sanitizes, so the stored member and the filtered views hold the same
    // canonical set; an unknown code is dropped and the load still succeeds.
    if (has_openai_declared_languages_key) {
        openai_declared_languages = PublishOpenAiDeclaredLanguages(
            ParseOpenAiDeclaredLanguagesArray(raw_openai_declared_languages));
    } else {
        PublishOpenAiDeclaredLanguages(openai_declared_languages);
    }
    // 261226_0001 F8: the model-id history. PRESENT is authoritative (an empty
    // array clears it); ABSENT keeps the member (the default is empty on a
    // fresh load). The SAME normalization the locked verb applies runs here, so
    // the stored value survives the round trip unchanged.
    if (has_openai_model_history_key) {
        openai_model_history =
            NormalizeOpenAiModelHistory(ParseOpenAiDeclaredLanguagesArray(raw_openai_model_history));
    }
    // 261203_0001 SP-1: a PRESENT common pair (either key) is authoritative —
    // it replaces the scope, the same top-level convention every other key
    // follows; an ABSENT pair keeps the member untouched. The normalization
    // runs through the SAME MakeSystemPromptScopeState choke the block
    // surfaces use, so every surface derives the four states identically.
    if (has_common_system_prompt_text_key || has_common_system_prompt_override_key) {
        common_system_prompt =
            MakeSystemPromptScopeState(raw_common_system_prompt_override,
                                       raw_common_system_prompt_text,
                                       has_common_system_prompt_override_key,
                                       has_common_system_prompt_text_key);
    }
    if (has_system_prompt_presets_key) {
        // 261205_0002 S2: PRESENT is authoritative, including [] and malformed
        // values. Never rewrite damaged input until an explicit repair lands.
        // Fix round 2 (R2-03): the load path is a documented flag writer too,
        // so a true->false container-flag transition is DIAG_F-logged here as
        // well (shape only — never user content).
        const bool presets_invalid_was = system_prompt_presets_invalid;
        system_prompt_presets_set = true;
        ParseSystemPromptPresetsBlock(raw_system_prompt_presets,
                                      system_prompt_presets,
                                      system_prompt_presets_invalid);
        if (presets_invalid_was && !system_prompt_presets_invalid) {
            DIAG_F("CFG/SPreset/007: preset-bank invalid flag true->false "
                   "verb=FromJsonString slot=-1\n");
        }
    }
    // 261122_0001 B-U1 (design-pick §2 "마이그레이션"): a PRESENT key is
    // authoritative — it replaces the in-memory library, exactly like the
    // user_languages block. An ABSENT key never erases: when the "openai"
    // block is non-empty (any of the four identity/key fields set — consent
    // alone is not "configured"), ONE profile is synthesized from it with a
    // name derived through the pure helpers under the FIXED migration
    // template, so the same input file always yields the same library. The
    // "openai" block itself is copied BYTE-IDENTICALLY (never moved, never
    // rewritten); when it is empty the member keeps its current value, the
    // reader-wide absent-key convention.
    // 261122_0001 fix-A1 (R1-03): the synthesized profile inherits the
    // field caps and the fail-closed digest check for free — `openai` above
    // was parsed through the shared capped ApplyOpenAiConfigPair choke point,
    // so its four identity/key fields are already capped/shape-checked when
    // they are copied here.
    if (has_openai_profiles_key) {
        std::vector<OpenAiProfile> parsed_profiles;
        ParseOpenAiProfilesBlock(raw_openai_profiles, parsed_profiles);
        openai_profiles = std::move(parsed_profiles);
        // 261122_0001 fix-A1 (R1-12): a PRESENT key marks the fold touched, so
        // a re-save keeps emitting [] and the migration below cannot re-run on
        // the round trip ("deleted all profiles" survives reload + save).
        openai_profiles_set = true;
    } else if (!openai.base_url.empty() || !openai.model.empty() ||
               !openai.api_key_dpapi.empty() || !openai.api_key_sha256.empty()) {
        OpenAiProfile synthesized;
        synthesized.name = MakeOpenAiProfileName(
            OpenAiHostAbbrev(openai.base_url), openai.model,
            kOpenAiMigrationNameTemplate);
        synthesized.cfg = openai;
        // 261128_0001: the synthesized mirror inherits the active block's
        // temperature pair too, so a legacy config's opt-in survives the
        // one-shot migration exactly like its endpoint identity does.
        synthesized.send_temperature = openai_send_temperature;
        synthesized.temperature = openai_temperature;
        // 261203_0001 SP-1: the synthesized mirror inherits the active
        // block's system-prompt scope too (the send_temperature precedent),
        // so a legacy config's openai-global prompt survives the one-shot
        // migration exactly like its endpoint identity does.
        synthesized.prompt = openai_prompt;
        openai_profiles.clear();
        openai_profiles.push_back(std::move(synthesized));
    }
    // 261226_0001 Wave 2 Unit E (decisions.md 2026-12-26, locked decision):
    // absent-key seeding. A config.json with no "explain_on_drag" key takes the
    // value of drag_to_translate AS LOADED in this same parse, so a user who
    // turned the drag bar off is never resurrected into a bar by the upgrade
    // (and a downgrade that dropped the key re-seeds identically on the next
    // upgrade). LoadFromFile persists the seeded value immediately.
    if (!has_explain_on_drag_key) {
        explain_on_drag = drag_to_translate;
        explain_on_drag_seeded_ = true;
    } else {
        explain_on_drag_seeded_ = false;
    }
    // 261226_0001 Wave 4a Unit G (T4a telemetry consent state machine,
    // blueprint §4.2 + decisions.md 2026-12-26 D1); remediation P1-1/P3-11:
    // normalize the consent token and enforce the schema/policy/hash reset.
    // A config whose consent record does not match the CURRENT schema
    // version + policy version + schema hash never inherits that consent:
    // reset to "unset", clear the record, the send dates and the prompt
    // latch, and mark the reset for an immediate persist (LoadFromFile saves
    // it, the explain_on_drag_seeded_ pattern) so the re-prompt is one-time.
    // A MISSING telemetry_schema_version counts as a mismatch (re-prompt).
    // A file with no telemetry state at all keeps the safe defaults and
    // never triggers a write.
    if (telemetry_consent != "granted" && telemetry_consent != "declined") {
        telemetry_consent = "unset";
    }
    {
        const bool has_any_state =
            has_telemetry_schema_version_key || telemetry_consent != "unset" ||
            telemetry_prompt_shown || !telemetry_consent_at_utc.empty() ||
            !telemetry_policy_version.empty() || !telemetry_schema_hash.empty() ||
            !telemetry_last_sent_utc_date.empty() ||
            !telemetry_last_attempt_utc_date.empty();
        if (!has_any_state) {
            telemetry_schema_version = kConfigTelemetrySchemaVersion;
            telemetry_schema_reset_seeded_ = false;
        } else {
            const bool version_ok =
                has_telemetry_schema_version_key &&
                raw_telemetry_schema_version == kConfigTelemetrySchemaVersion;
            const bool record_ok =
                telemetry_policy_version == kConfigTelemetryPolicyVersion &&
                telemetry_schema_hash == kConfigTelemetrySchemaHash;
            const bool consent_unset =
                telemetry_consent.empty() || telemetry_consent == "unset";
            const bool mismatch = !version_ok || (!consent_unset && !record_ok);
            if (mismatch) {
                telemetry_consent = "unset";
                telemetry_consent_at_utc.clear();
                telemetry_policy_version.clear();
                telemetry_schema_hash.clear();
                telemetry_schema_version = kConfigTelemetrySchemaVersion;
                telemetry_last_sent_utc_date.clear();
                telemetry_last_attempt_utc_date.clear();
                telemetry_prompt_shown = false;
                telemetry_schema_reset_seeded_ = true;
            } else {
                telemetry_schema_version = raw_telemetry_schema_version;
                telemetry_schema_reset_seeded_ = false;
            }
        }
    }
    if (!telemetry_last_sent_utc_date.empty() &&
        !telemetry::IsValidTelemetryUtcDate(telemetry_last_sent_utc_date)) {
        telemetry_last_sent_utc_date.clear();
    }
    if (!telemetry_last_attempt_utc_date.empty() &&
        !telemetry::IsValidTelemetryUtcDate(telemetry_last_attempt_utc_date)) {
        telemetry_last_attempt_utc_date.clear();
    }
    // 261231_P2 FIX-050: store this document's unknown top-level and nested
    // block keys RAW in the in-object carrier (the member is free while
    // the newer-schema user_languages carrier is not armed).
    if (user_languages_forward_compat_json_.empty()) {
        user_languages_forward_compat_version_raw_ =
            EncodeUnknownKeyCarrier(CaptureUnknownKeyCarrier(json));
    }
    return true;
}

void AppConfig::SetBadgePosition(int x, int y) {
    std::lock_guard<std::mutex> lock(mutex_); // I4: read by badge Create on other paths
    badge_x = x;
    badge_y = y;
}

std::string AppConfig::CycleLanguage() {
    std::string next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        next = CycleTargetLanguage(target_language);
        target_language = next;
    }
    SaveToFile(); // SaveToFile takes the lock itself; do not hold it across (non-recursive mutex)
    return next;
}

} // namespace emebalachat
