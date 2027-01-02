#include "i18n.hpp"
#include "config.hpp"
#include "diag_logger.hpp" // 261231_P2 FIX-051: shape-only registry failure lines
#include "unicode_utils.hpp"

#include <algorithm>
#include <array>
#include <atomic> // R6 Phase 6 (plan §5.4): race-free runtime locale switching
#include <cctype>
#include <deque>  // REQ-037 B-3: persistent endonym storage for the selector join
#include <unordered_map>
#include <cwctype> // LocaleFromBcp47Tag: std::towlower for ASCII/BCP-47 case-fold

namespace emebalachat {

namespace {

// R6 Phase 6 (plan §5.4): the UI-language selector mutates the active locale at
// RUNTIME while the hook thread may concurrently read I18n::Get for its
// toggle bubble. A plain global was a data race; the enum-sized atomic is
// lock-free on MSVC x64.
std::atomic<UiLocale> s_current_locale{UiLocale::English};

const wchar_t kRunRegistryKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// Compat token: intentionally NOT rebranded to "Emebala Chat". Installed 0.9.x
// builds wrote this exact value name under HKCU\...\Run; renaming it would
// orphan (duplicate) existing auto-start entries on upgrade. Not user-visible.
const wchar_t kRunValueName[] = L"Emebalachat";

} // namespace

// Wave E3 E-3.3 (270102): UiLocale -> table dispatch. The 89 table
// definitions moved to the generated src/i18n_tables.cpp (source of truth
// i18n/strings.json); the declarations the generated TU needs live in
// src/i18n.hpp. The 450-case I18n::Get switch moved there as well.
const LocalizedStrings& GetStrings(UiLocale loc) {
    // REQ-037/B-3: one case per authored locale (89 since phase-3 batch 4,
    // the FINAL batch: every kLocaleMappings row is authored=true, so the
    // selector exposes all 89 targets; design §2.1.2). The default branch
    // keeps the Auto/unknown -> English
    // explicit-fallback contract (design §2-Q4.3): a
    // SELECTABLE locale never reaches here half-wired, because the authenticity
    // gate withholds non-authored tables from the selector and PlanUiLocaleChange.
    switch (loc) {
        case UiLocale::Korean:               return kStringsKorean;
        case UiLocale::English:              return kStringsEnglish;
        case UiLocale::Vietnamese:           return kStringsVietnamese;
        case UiLocale::ChineseSimplified:    return kStringsChineseSimp;
        case UiLocale::ChineseTraditional:   return kStringsChineseTrad;
        case UiLocale::Japanese:             return kStringsJapanese;
        case UiLocale::Spanish:              return kStringsSpanish;
        case UiLocale::French:               return kStringsFrench;
        case UiLocale::German:               return kStringsGerman;
        case UiLocale::Russian:              return kStringsRussian;
        case UiLocale::Thai:                 return kStringsThai;
        case UiLocale::Arabic:               return kStringsArabic;
        case UiLocale::Portuguese:           return kStringsPortuguese;
        case UiLocale::Italian:              return kStringsItalian;
        case UiLocale::Indonesian:           return kStringsIndonesian;
        case UiLocale::Malay:                return kStringsMalay;
        case UiLocale::Filipino:             return kStringsFilipino;
        case UiLocale::Khmer:                return kStringsKhmer;
        case UiLocale::Lao:                  return kStringsLao;
        case UiLocale::Hindi:                return kStringsHindi;
        case UiLocale::Bengali:              return kStringsBengali;
        case UiLocale::Turkish:              return kStringsTurkish;
        case UiLocale::Polish:               return kStringsPolish;
        case UiLocale::Dutch:                return kStringsDutch;
        case UiLocale::Ukrainian:            return kStringsUkrainian;
        case UiLocale::Persian:              return kStringsPersian;
        case UiLocale::Urdu:                 return kStringsUrdu;
        case UiLocale::Hebrew:               return kStringsHebrew;
        case UiLocale::Czech:                return kStringsCzech;
        case UiLocale::Hungarian:            return kStringsHungarian;
        case UiLocale::Swedish:              return kStringsSwedish;
        case UiLocale::Greek:                return kStringsGreek;
        case UiLocale::Romanian:             return kStringsRomanian;
        case UiLocale::Danish:               return kStringsDanish;
        case UiLocale::Finnish:              return kStringsFinnish;
        case UiLocale::Norwegian:            return kStringsNorwegian;
        case UiLocale::Burmese:              return kStringsBurmese;
        // 261119_0001 phase-3 batch 1: the first 13 authored UI-language-89
        // tables (registry order Gujarati..Slovenian).
        case UiLocale::Gujarati:             return kStringsGujarati;
        case UiLocale::Telugu:               return kStringsTelugu;
        case UiLocale::Marathi:              return kStringsMarathi;
        case UiLocale::Tamil:                return kStringsTamil;
        case UiLocale::Tibetan:              return kStringsTibetan;
        case UiLocale::Kazakh:               return kStringsKazakh;
        case UiLocale::Mongolian:            return kStringsMongolian;
        case UiLocale::Uyghur:               return kStringsUyghur;
        case UiLocale::Cantonese:            return kStringsCantonese;
        case UiLocale::Bosnian:              return kStringsBosnian;
        case UiLocale::Serbian:              return kStringsSerbian;
        case UiLocale::Croatian:             return kStringsCroatian;
        case UiLocale::Slovenian:            return kStringsSlovenian;
        // 261119_0001 phase-3 batch 2: the next 13 authored UI-language-89
        // tables (registry order Slovak..Basque).
        case UiLocale::Slovak:               return kStringsSlovak;
        case UiLocale::Bulgarian:            return kStringsBulgarian;
        case UiLocale::Lithuanian:           return kStringsLithuanian;
        case UiLocale::Latvian:              return kStringsLatvian;
        case UiLocale::Estonian:             return kStringsEstonian;
        case UiLocale::Afrikaans:            return kStringsAfrikaans;
        case UiLocale::Catalan:              return kStringsCatalan;
        case UiLocale::Icelandic:            return kStringsIcelandic;
        case UiLocale::Albanian:             return kStringsAlbanian;
        case UiLocale::Macedonian:           return kStringsMacedonian;
        case UiLocale::Welsh:                return kStringsWelsh;
        case UiLocale::Irish:                return kStringsIrish;
        case UiLocale::Basque:               return kStringsBasque;
        // 261119_0001 phase-3 batch 3: the next 13 authored UI-language-89
        // tables (registry order Galician..Malayalam).
        case UiLocale::Galician:             return kStringsGalician;
        case UiLocale::Swahili:              return kStringsSwahili;
        case UiLocale::HaitianCreole:        return kStringsHaitianCreole;
        case UiLocale::Uzbek:                return kStringsUzbek;
        case UiLocale::Azerbaijani:          return kStringsAzerbaijani;
        case UiLocale::Belarusian:           return kStringsBelarusian;
        case UiLocale::Kyrgyz:               return kStringsKyrgyz;
        case UiLocale::Tajik:                return kStringsTajik;
        case UiLocale::Esperanto:            return kStringsEsperanto;
        case UiLocale::Armenian:             return kStringsArmenian;
        case UiLocale::Georgian:             return kStringsGeorgian;
        case UiLocale::Sinhala:              return kStringsSinhala;
        case UiLocale::Malayalam:            return kStringsMalayalam;
        // 261119_0001 phase-3 batch 4 (FINAL): the last 13 UI-language-89
        // tables (registry order Kannada..KonkaniGoan); every locale row is
        // authored=true, so the selector exposes all 89 targets.
        case UiLocale::Kannada:              return kStringsKannada;
        case UiLocale::Punjabi:              return kStringsPunjabi;
        case UiLocale::Odia:                 return kStringsOdia;
        case UiLocale::Amharic:              return kStringsAmharic;
        case UiLocale::Tigrinya:             return kStringsTigrinya;
        case UiLocale::Pashto:               return kStringsPashto;
        case UiLocale::Sindhi:               return kStringsSindhi;
        case UiLocale::Nepali:               return kStringsNepali;
        case UiLocale::Assamese:             return kStringsAssamese;
        case UiLocale::Dzongkha:             return kStringsDzongkha;
        case UiLocale::Sanskrit:             return kStringsSanskrit;
        case UiLocale::Maithili:             return kStringsMaithili;
        case UiLocale::KonkaniGoan:          return kStringsKonkaniGoan;
        case UiLocale::Auto:
        default:
            return kStringsEnglish;
    }
}

// ---- REQ-037 (design §2.1.3): the single LocaleMapping table -------------
//
// 89 rows in UiLocale enum order (== kAllLanguages registry order, design
// §2.1.1): the 37 REQ-037 locales (all authored since B-3) plus the 52
// UI-language-89 phase-1A rows (GU..GOM); their authored flag flipped true
// batch by batch as the phase-3 string tables landed (52 authored at batch 4:
// all 89 rows open, the authenticity gate now withholds nothing).
// StringToLocale, LocaleToString,
// GetLocaleCode and BOTH phases of DetectSystemLocale are data-driven from
// here, so adding a future locale is a one-row change plus a translation
// table. The table is exposed via GetLocaleMappings() for the headless
// TestReq037LocaleMapping round-trips.
//
// The three Chinese rows (zh-CN, zh-TW, Cantonese) carry prefix L"zh" for the
// completeness assertion but never participate in generic prefix matching:
// Chinese is resolved by the explicit script-subtag pre-check in
// LocaleFromBcp47Tag (design §2.1.3: script disambiguation is not prefix-
// matchable), which consumes EVERY "zh" tag - returning a Chinese locale or
// the Auto sentinel - before the generic prefix loop runs. The loop therefore
// needs its explicit skip only for the two authored Chinese rows; the gated
// Cantonese row cannot fire there even though it shares L"zh", because no zh
// tag ever reaches the loop (261119_0001 FIX-R1 R1-05: the earlier wording
// claimed the loop skipped all three). The LANGID phase keeps the SUBLANG
// disambiguation as an explicit pre-check too (legacy zh-TW/HK/MO behavior
// preserved verbatim), so a zh-HK OS still resolves to ChineseTraditional
// there and the Cantonese row's LANG_CHINESE never fires in detection either:
// that pre-check returns before the primary-LANGID loop. The LANGID loop also
// cannot distinguish the three 0x1a primaries (bs/sr/hr): first table row
// wins, so a Bosnian/Serbian/Croatian OS detects as Bosnian - acceptable
// (their tables are authored since 261119_0001 phase 3; only the OS-detection
// disambiguation stays Bosnian-first, a cosmetic detection-order note).
namespace {

// SDK 10.0.26100 winnt.h defines no LANG_BURMESE symbol; the primary LANGID
// for Burmese (my-MM) is 0x0055. Named here once to keep the table readable.
constexpr WORD kLangidBurmese = 0x0055;

// UI-language-89 phase 1A (verified against the 10.0.26100.0 winnt.h): the SDK
// defines NO primary-LANGID symbol for these four languages, so they can never
// be auto-detected from the OS locale. The LANG_NEUTRAL 0x00 value never
// matches a real GetUserDefaultUILanguage() primary, so the detection loops
// always fall through to the explicit English fallback for them.
constexpr WORD kLangidHaitianCreole = 0x00; // no LANG_HAITIAN in winnt.h
constexpr WORD kLangidEsperanto     = 0x00; // no LANG_ESPERANTO in winnt.h
constexpr WORD kLangidDzongkha      = 0x00; // no LANG_DZONGKHA in winnt.h
constexpr WORD kLangidMaithili      = 0x00; // no LANG_MAITHILI in winnt.h

const LocaleMapping kLocaleMappings[] = {
    // locale                             config   prefix   alt      full       primary LANGID
    { UiLocale::Korean,               "ko",   L"ko",  nullptr,  L"ko-KR",  LANG_KOREAN,      true },
    { UiLocale::English,              "en",   L"en",  nullptr,  L"en-US",  LANG_ENGLISH,     true },
    { UiLocale::Vietnamese,           "vi",   L"vi",  nullptr,  L"vi-VN",  LANG_VIETNAMESE,  true },
    { UiLocale::ChineseSimplified,    "zh-CN", L"zh", nullptr,  L"zh-CN",  LANG_CHINESE,     true },
    { UiLocale::ChineseTraditional,   "zh-TW", L"zh", nullptr,  L"zh-TW",  LANG_CHINESE,     true },
    { UiLocale::Japanese,             "ja",   L"ja",  nullptr,  L"ja-JP",  LANG_JAPANESE,    true },
    { UiLocale::Spanish,              "es",   L"es",  nullptr,  L"es-ES",  LANG_SPANISH,     true },
    { UiLocale::French,               "fr",   L"fr",  nullptr,  L"fr-FR",  LANG_FRENCH,      true },
    { UiLocale::German,               "de",   L"de",  nullptr,  L"de-DE",  LANG_GERMAN,      true },
    { UiLocale::Russian,              "ru",   L"ru",  nullptr,  L"ru-RU",  LANG_RUSSIAN,     true },
    { UiLocale::Thai,                 "th",   L"th",  nullptr,  L"th-TH",  LANG_THAI,        true },
    { UiLocale::Arabic,               "ar",   L"ar",  nullptr,  L"ar-SA",  LANG_ARABIC,      true },
    { UiLocale::Portuguese,           "pt",   L"pt",  nullptr,  L"pt-PT",  LANG_PORTUGUESE,  true },
    { UiLocale::Italian,              "it",   L"it",  nullptr,  L"it-IT",  LANG_ITALIAN,     true },
    { UiLocale::Indonesian,           "id",   L"id",  nullptr,  L"id-ID",  LANG_INDONESIAN,  true },
    { UiLocale::Malay,                "ms",   L"ms",  nullptr,  L"ms-MY",  LANG_MALAY,       true },
    { UiLocale::Filipino,             "fil",  L"fil", nullptr,  L"fil-PH", LANG_FILIPINO,    true },
    { UiLocale::Khmer,                "km",   L"km",  nullptr,  L"km-KH",  LANG_KHMER,       true },
    { UiLocale::Lao,                  "lo",   L"lo",  nullptr,  L"lo-LA",  LANG_LAO,         true },
    { UiLocale::Hindi,                "hi",   L"hi",  nullptr,  L"hi-IN",  LANG_HINDI,       true },
    { UiLocale::Bengali,              "bn",   L"bn",  nullptr,  L"bn-BD",  LANG_BENGALI,     true },
    { UiLocale::Turkish,              "tr",   L"tr",  nullptr,  L"tr-TR",  LANG_TURKISH,     true },
    { UiLocale::Polish,               "pl",   L"pl",  nullptr,  L"pl-PL",  LANG_POLISH,      true },
    { UiLocale::Dutch,                "nl",   L"nl",  nullptr,  L"nl-NL",  LANG_DUTCH,       true },
    { UiLocale::Ukrainian,            "uk",   L"uk",  nullptr,  L"uk-UA",  LANG_UKRAINIAN,   true },
    { UiLocale::Persian,              "fa",   L"fa",  nullptr,  L"fa-IR",  LANG_PERSIAN,     true },
    { UiLocale::Urdu,                 "ur",   L"ur",  nullptr,  L"ur-PK",  LANG_URDU,        true },
    { UiLocale::Hebrew,               "he",   L"he",  nullptr,  L"he-IL",  LANG_HEBREW,      true },
    { UiLocale::Czech,                "cs",   L"cs",  nullptr,  L"cs-CZ",  LANG_CZECH,       true },
    { UiLocale::Hungarian,            "hu",   L"hu",  nullptr,  L"hu-HU",  LANG_HUNGARIAN,   true },
    { UiLocale::Swedish,              "sv",   L"sv",  nullptr,  L"sv-SE",  LANG_SWEDISH,     true },
    { UiLocale::Greek,                "el",   L"el",  nullptr,  L"el-GR",  LANG_GREEK,       true },
    { UiLocale::Romanian,             "ro",   L"ro",  nullptr,  L"ro-RO",  LANG_ROMANIAN,    true },
    { UiLocale::Danish,               "da",   L"da",  nullptr,  L"da-DK",  LANG_DANISH,      true },
    { UiLocale::Finnish,              "fi",   L"fi",  nullptr,  L"fi-FI",  LANG_FINNISH,     true },
    // Norwegian: Windows reports nb-NO (Bokmål); the legacy "no" tag is kept
    // as the alternate prefix (design §2.1.3 edge case). Both resolve to the
    // single Norwegian locale.
    { UiLocale::Norwegian,            "no",   L"nb",  L"no",   L"nb-NO",   LANG_NORWEGIAN,   true },
    { UiLocale::Burmese,              "my",   L"my",  nullptr,  L"my-MM",  kLangidBurmese,   true },
    // ---- UI-language-89 phase 1A (2026-11-19): the 52 GU..GOM registry
    // rows. The rows landed gated authored=false (no string tables yet);
    // phase 3 (261119_0001 batches 1-4) authored every table, so all 89
    // rows carry true now and the gate stays as the future-locale knob.
    // PRIMARYLANGID symbols verified against the 10.0.26100.0 winnt.h; the
    // four languages Windows assigns no primary LANGID fall back to the
    // named 0x00 constants above (never auto-detected from the OS locale).
    { UiLocale::Gujarati,             "gu",   L"gu",  nullptr,  L"gu-IN",  LANG_GUJARATI,    true },
    { UiLocale::Telugu,               "te",   L"te",  nullptr,  L"te-IN",  LANG_TELUGU,      true },
    { UiLocale::Marathi,              "mr",   L"mr",  nullptr,  L"mr-IN",  LANG_MARATHI,     true },
    { UiLocale::Tamil,                "ta",   L"ta",  nullptr,  L"ta-IN",  LANG_TAMIL,       true },
    { UiLocale::Tibetan,              "bo",   L"bo",  nullptr,  L"bo-CN",  LANG_TIBETAN,     true },
    { UiLocale::Kazakh,               "kk",   L"kk",  nullptr,  L"kk-KZ",  LANG_KAZAK,       true },
    { UiLocale::Mongolian,            "mn",   L"mn",  nullptr,  L"mn-MN",  LANG_MONGOLIAN,   true },
    { UiLocale::Uyghur,               "ug",   L"ug",  nullptr,  L"ug-CN",  LANG_UIGHUR,      true },
    // Cantonese (261119_0001 FIX-R1 R1-01): the CONFIG CODE is the registry /
    // CLDR code "yue" - the join column of GetUiLocaleJoin compares it against
    // LanguageInfo::code ("YUE") ASCII case-insensitively, so "zh-HK" here
    // would never join and a phase-3 authored=true flip would silently
    // withhold the locale. The BCP-47 pair stays the DWrite tags L"zh" /
    // L"zh-HK" (the 261116_0002 probe trap), which is what keeps a zh-HK OS
    // resolving through the zh-block pre-check.
    { UiLocale::Cantonese,            "yue",  L"zh", nullptr,  L"zh-HK",  LANG_CHINESE,     true },
    { UiLocale::Bosnian,              "bs",   L"bs",  nullptr,  L"bs-BA",  LANG_BOSNIAN,     true },
    { UiLocale::Serbian,              "sr",   L"sr",  nullptr,  L"sr-RS",  LANG_SERBIAN,     true },
    { UiLocale::Croatian,             "hr",   L"hr",  nullptr,  L"hr-HR",  LANG_CROATIAN,    true },
    { UiLocale::Slovenian,            "sl",   L"sl",  nullptr,  L"sl-SI",  LANG_SLOVENIAN,   true },
    { UiLocale::Slovak,               "sk",   L"sk",  nullptr,  L"sk-SK",  LANG_SLOVAK,      true },
    { UiLocale::Bulgarian,            "bg",   L"bg",  nullptr,  L"bg-BG",  LANG_BULGARIAN,   true },
    { UiLocale::Lithuanian,           "lt",   L"lt",  nullptr,  L"lt-LT",  LANG_LITHUANIAN,  true },
    { UiLocale::Latvian,              "lv",   L"lv",  nullptr,  L"lv-LV",  LANG_LATVIAN,     true },
    { UiLocale::Estonian,             "et",   L"et",  nullptr,  L"et-EE",  LANG_ESTONIAN,    true },
    { UiLocale::Afrikaans,            "af",   L"af",  nullptr,  L"af-ZA",  LANG_AFRIKAANS,   true },
    { UiLocale::Catalan,              "ca",   L"ca",  nullptr,  L"ca-ES",  LANG_CATALAN,     true },
    { UiLocale::Icelandic,            "is",   L"is",  nullptr,  L"is-IS",  LANG_ICELANDIC,   true },
    { UiLocale::Albanian,             "sq",   L"sq",  nullptr,  L"sq-AL",  LANG_ALBANIAN,    true },
    { UiLocale::Macedonian,           "mk",   L"mk",  nullptr,  L"mk-MK",  LANG_MACEDONIAN,  true },
    { UiLocale::Welsh,                "cy",   L"cy",  nullptr,  L"cy-GB",  LANG_WELSH,       true },
    { UiLocale::Irish,                "ga",   L"ga",  nullptr,  L"ga-IE",  LANG_IRISH,       true },
    { UiLocale::Basque,               "eu",   L"eu",  nullptr,  L"eu-ES",  LANG_BASQUE,      true },
    { UiLocale::Galician,             "gl",   L"gl",  nullptr,  L"gl-ES",  LANG_GALICIAN,    true },
    { UiLocale::Swahili,              "sw",   L"sw",  nullptr,  L"sw-KE",  LANG_SWAHILI,     true },
    { UiLocale::HaitianCreole,        "ht",   L"ht",  nullptr,  L"ht-HT",  kLangidHaitianCreole, true },
    { UiLocale::Uzbek,                "uz",   L"uz",  nullptr,  L"uz-UZ",  LANG_UZBEK,       true },
    { UiLocale::Azerbaijani,          "az",   L"az",  nullptr,  L"az-AZ",  LANG_AZERBAIJANI, true },
    { UiLocale::Belarusian,           "be",   L"be",  nullptr,  L"be-BY",  LANG_BELARUSIAN,  true },
    { UiLocale::Kyrgyz,               "ky",   L"ky",  nullptr,  L"ky-KG",  LANG_KYRGYZ,      true },
    { UiLocale::Tajik,                "tg",   L"tg",  nullptr,  L"tg-TJ",  LANG_TAJIK,       true },
    { UiLocale::Esperanto,            "eo",   L"eo",  nullptr,  L"eo",     kLangidEsperanto, true },
    { UiLocale::Armenian,             "hy",   L"hy",  nullptr,  L"hy-AM",  LANG_ARMENIAN,    true },
    { UiLocale::Georgian,             "ka",   L"ka",  nullptr,  L"ka-GE",  LANG_GEORGIAN,    true },
    { UiLocale::Sinhala,              "si",   L"si",  nullptr,  L"si-LK",  LANG_SINHALESE,   true },
    { UiLocale::Malayalam,            "ml",   L"ml",  nullptr,  L"ml-IN",  LANG_MALAYALAM,   true },
    { UiLocale::Kannada,              "kn",   L"kn",  nullptr,  L"kn-IN",  LANG_KANNADA,     true },
    { UiLocale::Punjabi,              "pa",   L"pa",  nullptr,  L"pa-IN",  LANG_PUNJABI,     true },
    { UiLocale::Odia,                 "or",   L"or",  nullptr,  L"or-IN",  LANG_ODIA,        true },
    { UiLocale::Amharic,              "am",   L"am",  nullptr,  L"am-ET",  LANG_AMHARIC,     true },
    { UiLocale::Tigrinya,             "ti",   L"ti",  nullptr,  L"ti-ET",  LANG_TIGRINYA,    true },
    { UiLocale::Pashto,               "ps",   L"ps",  nullptr,  L"ps-AF",  LANG_PASHTO,      true },
    { UiLocale::Sindhi,               "sd",   L"sd",  nullptr,  L"sd-PK",  LANG_SINDHI,      true },
    { UiLocale::Nepali,               "ne",   L"ne",  nullptr,  L"ne-NP",  LANG_NEPALI,      true },
    { UiLocale::Assamese,             "as",   L"as",  nullptr,  L"as-IN",  LANG_ASSAMESE,    true },
    { UiLocale::Dzongkha,             "dz",   L"dz",  nullptr,  L"dz-BT",  kLangidDzongkha,  true },
    { UiLocale::Sanskrit,             "sa",   L"sa",  nullptr,  L"sa-IN",  LANG_SANSKRIT,    true },
    { UiLocale::Maithili,             "mai",  L"mai", nullptr,  L"mai-IN", kLangidMaithili,  true },
    { UiLocale::KonkaniGoan,          "gom",  L"gom", nullptr,  L"gom-IN", LANG_KONKANI,     true },
};

} // namespace

const std::vector<LocaleMapping>& GetLocaleMappings() {
    static const std::vector<LocaleMapping> kMappings(kLocaleMappings,
                                                      kLocaleMappings + sizeof(kLocaleMappings) / sizeof(kLocaleMappings[0]));
    return kMappings;
}

namespace {
// ASCII, case-insensitive equality for config locale codes ("zh-CN" == "zh_cn"
// handled explicitly by StringToLocale's alias list).
bool IEqualsAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}
} // namespace

void I18n::Initialize(std::string_view config_ui_lang) {
    if (config_ui_lang == "auto" || config_ui_lang.empty()) {
        s_current_locale.store(DetectSystemLocale(), std::memory_order_relaxed);
    } else {
        s_current_locale.store(StringToLocale(config_ui_lang), std::memory_order_relaxed);
    }
}

void I18n::SetLocale(UiLocale locale) {
    s_current_locale.store(locale, std::memory_order_relaxed);
}

UiLocale I18n::GetCurrentLocale() {
    return s_current_locale.load(std::memory_order_relaxed);
}

std::string_view I18n::GetLocaleCode() {
    // REQ-037/B-3 (design §2.1.3): data-driven from LocaleMapping. The Auto
    // sentinel is never stored past Initialize() (it maps to DetectSystemLocale
    // at startup and at apply time), and its "en" fallback branch is kept
    // explicit - same contract as the legacy switch, now table-fed.
    const UiLocale loc = GetCurrentLocale();
    if (loc != UiLocale::Auto) {
        for (const LocaleMapping& m : kLocaleMappings) {
            if (m.locale == loc) return m.config_code;
        }
    }
    return "en";
}

I18nStrings I18n::GetThemeStrings() {
    const auto& s = GetStrings(GetCurrentLocale());
    return I18nStrings{
        s.menu_ui_theme,
        s.theme_fluent,
        s.theme_editorial,
        s.theme_monolith
    };
}

std::wstring I18n::GetLanguageDisplayName(std::string_view lang_code) {
    if (lang_code == "AUTO" || lang_code == "Auto Detect") {
        return Get(StringId::AutoDetect);
    }

    // Look up in the 90-row language registry (261116_0003 P3 fix round 3,
    // PR3-02: the 38-language count predated both the P2 and P3 growth)
    for (const auto& lang : GetSupportedLanguages()) {
        if (lang.code == lang_code || lang.name_en == lang_code) {
            // Form display name: Native Name (English Name)
            // e.g. "한국어 (Korean)", "日本語 (Japanese)", "Tiếng Việt (Vietnamese)"
            if (GetCurrentLocale() == UiLocale::Korean) {
                return ToUtf16(lang.name_native) + L" (" + ToUtf16(lang.name_en) + L")";
            } else if (GetCurrentLocale() == UiLocale::Japanese) {
                return ToUtf16(lang.name_native) + L" (" + ToUtf16(lang.name_en) + L")";
            } else if (GetCurrentLocale() == UiLocale::ChineseSimplified || GetCurrentLocale() == UiLocale::ChineseTraditional) {
                return ToUtf16(lang.name_native) + L" (" + ToUtf16(lang.name_en) + L")";
            } else {
                return ToUtf16(lang.name_en) + L" (" + ToUtf16(lang.name_native) + L")";
            }
        }
    }

    return ToUtf16(lang_code);
}

UiLocale I18n::DetectSystemLocale() {
    // Phase 1 (design §2.1.3): BCP-47 tag -> table-driven prefix match.
    wchar_t localeName[LOCALE_NAME_MAX_LENGTH] = {};
    if (::GetUserDefaultLocaleName(localeName, LOCALE_NAME_MAX_LENGTH) > 0) {
        const UiLocale byTag = LocaleFromBcp47Tag(localeName);
        if (byTag != UiLocale::Auto) { // Auto = the "no match" sentinel
            return byTag;
        }
    }

    // Phase 2: LANGID fallback, also table-driven. Chinese keeps the legacy
    // SUBLANG script disambiguation as an explicit pre-check (the two zh rows
    // share LANG_CHINESE, so first-match-on-primary would flatten it).
    const LANGID langId = ::GetUserDefaultUILanguage();
    const WORD primary = PRIMARYLANGID(langId);
    const WORD sub = SUBLANGID(langId);
    if (primary == LANG_CHINESE) {
        if (sub == SUBLANG_CHINESE_SIMPLIFIED || sub == SUBLANG_CHINESE_SINGAPORE) {
            return UiLocale::ChineseSimplified;
        }
        return UiLocale::ChineseTraditional;
    }
    for (const LocaleMapping& m : kLocaleMappings) {
        if (m.locale == UiLocale::ChineseSimplified || m.locale == UiLocale::ChineseTraditional) {
            continue; // handled by the SUBLANG pre-check above
        }
        if (primary == m.langid_primary) {
            return m.locale;
        }
    }
    // Explicit English fallback (design §2.1.5): an unsupported OS language
    // (e.g. sw-KE) gets the English UI - never a silent half-wired locale.
    return UiLocale::English;
}

UiLocale LocaleFromBcp47Tag(std::wstring_view tag) {
    // Phase-1 half of DetectSystemLocale, exposed for headless tests
    // (design §2.1.6). Returns UiLocale::Auto as the "no match" sentinel so
    // the caller can fall through to the LANGID phase.

    // Chinese: script-subtag disambiguation is NOT prefix-matchable, so the
    // legacy exact-match pre-checks are preserved verbatim (design §2.1.3).
    // A zh-* tag outside these lists deliberately falls through to the LANGID
    // phase, which disambiguates by SUBLANG (legacy behavior).
    auto tagEquals = [](std::wstring_view a, std::wstring_view b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (std::towlower(a[i]) != std::towlower(b[i])) return false;
        }
        return true;
    };
    if (tag.size() >= 2 && tagEquals(tag.substr(0, 2), L"zh")) {
        if (tagEquals(tag, L"zh-CN") || tagEquals(tag, L"zh-Hans") || tagEquals(tag, L"zh-SG")) {
            return UiLocale::ChineseSimplified;
        }
        if (tagEquals(tag, L"zh-TW") || tagEquals(tag, L"zh-Hant") || tagEquals(tag, L"zh-HK") ||
            tagEquals(tag, L"zh-MO")) {
            return UiLocale::ChineseTraditional;
        }
        return UiLocale::Auto;
    }

    // Hyphen/underscore-boundary prefix match (design §5.1 R6): the tag must
    // equal the prefix or continue with '-'/'_' - never a raw starts_with, so
    // L"fi" cannot swallow fil-PH and L"no" cannot swallow "nob"/"nobil".
    // Takes the RAW pointer (not a string_view): wstring_view(nullptr) would
    // strlen a null pointer - the 35 rows without an alternate prefix pass
    // nullptr here by design and must short-circuit BEFORE view construction.
    auto prefixHit = [&](const wchar_t* prefixRaw) {
        if (prefixRaw == nullptr || prefixRaw[0] == L'\0') return false;
        const std::wstring_view prefix{prefixRaw};
        if (tag.size() < prefix.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i) {
            if (std::towlower(tag[i]) != std::towlower(prefix[i])) return false;
        }
        return tag.size() == prefix.size() || tag[prefix.size()] == L'-' || tag[prefix.size()] == L'_';
    };
    for (const LocaleMapping& m : kLocaleMappings) {
        if (m.locale == UiLocale::ChineseSimplified || m.locale == UiLocale::ChineseTraditional) {
            continue; // zh rows resolve via the script pre-check only
        }
        if (prefixHit(m.bcp47_prefix) || prefixHit(m.bcp47_prefix_alt)) {
            return m.locale;
        }
    }
    return UiLocale::Auto;
}

UiLocale I18n::StringToLocale(std::string_view str) {
    // Table-driven (design §2.1.3) with the legacy aliases preserved verbatim:
    // "zh_cn"/"zh_tw" (underscore spellings) and bare "zh" -> Simplified.
    if (IEqualsAscii(str, "auto")) return UiLocale::Auto;
    if (IEqualsAscii(str, "zh_cn")) return UiLocale::ChineseSimplified;
    if (IEqualsAscii(str, "zh_tw")) return UiLocale::ChineseTraditional;
    if (IEqualsAscii(str, "zh")) return UiLocale::ChineseSimplified;
    for (const LocaleMapping& m : kLocaleMappings) {
        if (IEqualsAscii(str, m.config_code)) return m.locale;
    }
    // Unknown value -> explicit English fallback (design §2.1.5, R7-safe:
    // persisted config stores these same canonical codes, so every old value
    // still resolves; only truly unknown strings degrade to English).
    return UiLocale::English;
}

std::string I18n::LocaleToString(UiLocale locale) {
    if (locale == UiLocale::Auto) return "auto";
    for (const LocaleMapping& m : kLocaleMappings) {
        if (m.locale == locale) return m.config_code;
    }
    return "en"; // defensive: an enum value without a mapping row
}

// REQ-037 (design §2.1.4): built ONCE by joining LocaleMapping against the
// kAllLanguages registry (name_native = endonym source of truth, so the
// two tables cannot drift) through the authenticity gate (§2-Q4.2): rows
// with authored=false stay out of the selector, and PlanUiLocaleChange
// therefore refuses their codes - the proven half-wired guard, kept as
// the gate knob. All 89 rows are authored since UI-language-89 phase 3
// (261119_0001 batches 1-4: B-3's first 37 + the 52 phase-1A GU..GOM
// tables), so the selector exposes all 89 locales; the gate mechanism
// stays pinned synthetically (TestR6P5P6I18n section 2b').
//
// Display order per design §2-Q3: legacy muscle-memory front block
// (KO, JA, zh-CN, zh-TW, VI, ES), then the remaining locales in registry
// order, English last.
//
// 261119_0001 U1 (UI-language-89 phase 2, architect-pick.md "Pool build"):
// ONE join walk now emits BOTH views - the selector entries AND the picker
// pool rows - from this single builder, so the two can never drift (the
// codebase's own "two tables cannot drift" discipline). Pool contract: the
// registry AUTO row FIRST, then one registry-row pointer per AUTHORED
// selector entry in the selector's exact display order; engine-mask
// independent; the same gate keeps unauthored locales out of both views.
// LANDED (U1..U5): the picker's TrayUiLanguage surface reads the pool through
// PickerState::RefreshHits (src/ui/language_search_palette.hpp) and main.cpp's
// kMsgOpenLanguagePalette arm dispatches the commit, so the pool is live
// production data, not an inert staging surface.
namespace {

struct UiLocaleJoin {
    // deque (not vector): its elements keep stable addresses when more are
    // appended, so the const wchar_t* we hand out never dangles.
    std::deque<std::wstring> storage;
    std::vector<UiLocaleEntry> entries;
    std::vector<const LanguageInfo*> rows;
};

const UiLocaleJoin& GetUiLocaleJoin() {
    static const UiLocaleJoin kJoin = [] {
        UiLocaleJoin j;
        j.entries.reserve(sizeof(kLocaleMappings) / sizeof(kLocaleMappings[0]));
        j.rows.reserve(sizeof(kLocaleMappings) / sizeof(kLocaleMappings[0]) + 1);
        const auto& registry = GetSupportedLanguages();

        // Pool row 0: the registry AUTO row. Unlike the selector walk below,
        // the pool keeps AUTO (architect-pick.md "AUTO in pool": an empty
        // query reproduces the retired flat menu's order, and "auto" stays
        // searchable/committable through the planner's existing auto branch).
        for (const LanguageInfo& lang : registry) {
            if (lang.code == "AUTO") {
                j.rows.push_back(&lang);
                break;
            }
        }

        auto append = [&](UiLocale locale) {
            for (const LocaleMapping& m : kLocaleMappings) {
                if (m.locale != locale) continue;
                if (!m.authored) return; // gate: withheld locale never listed
                for (const LanguageInfo& lang : registry) {
                    if (lang.code == "AUTO") continue;
                    // config_code ("ko", "zh-CN", "fil", ...) matches the
                    // registry code ("KO", "ZH-CN", "FIL", ...) ASCII
                    // case-insensitively (the IEqualsAscii idiom above).
                    if (!IEqualsAscii(m.config_code, lang.code)) continue;
                    j.storage.push_back(ToUtf16(lang.name_native));
                    j.entries.push_back({ locale, j.storage.back().c_str() });
                    j.rows.push_back(&lang);
                    return;
                }
                return; // no registry row: fail closed (entry withheld)
            }
        };
        append(UiLocale::Korean);
        append(UiLocale::Japanese);
        append(UiLocale::ChineseSimplified);
        append(UiLocale::ChineseTraditional);
        append(UiLocale::Vietnamese);
        append(UiLocale::Spanish);
        for (const LocaleMapping& m : kLocaleMappings) {
            if (m.locale == UiLocale::Korean || m.locale == UiLocale::Japanese ||
                m.locale == UiLocale::ChineseSimplified || m.locale == UiLocale::ChineseTraditional ||
                m.locale == UiLocale::Vietnamese || m.locale == UiLocale::Spanish ||
                m.locale == UiLocale::English) {
                continue; // front block already appended; English closes the list
            }
            append(m.locale);
        }
        append(UiLocale::English);
        return j;
    }();
    return kJoin;
}

} // namespace

const std::vector<UiLocaleEntry>& GetSupportedUiLocales() {
    return GetUiLocaleJoin().entries;
}

const std::vector<const LanguageInfo*>& GetSupportedUiLocalePickerPool() {
    return GetUiLocaleJoin().rows;
}

UiLocaleChangePlan PlanUiLocaleChangeWithSelector(const std::vector<UiLocaleEntry>& selector,
                                                  std::string_view current_persisted,
                                                  std::string_view requested) {
    UiLocaleChangePlan plan;
    const std::string req(requested);

    // Reject at the selector boundary: "auto" or an exact AUTHORED-locale code
    // (any ASCII case - normalized to the canonical table spelling). The
    // gate's ENFORCEMENT POINT is this loop: a mapping row withheld from the
    // selector (authored=false) has no entry here, so its code is refused and
    // can never be persisted half-wired. Split out as a pure overload so the
    // unit test can pin the refusal with a synthetic reduced selector even
    // while every real locale is authored (design §2-Q4.2).
    std::string canonical;
    if (IEqualsAscii(req, "auto")) {
        canonical = "auto";
    } else {
        for (const auto& entry : selector) {
            const std::string code = I18n::LocaleToString(entry.locale);
            if (IEqualsAscii(req, code)) {
                canonical = code;
                break;
            }
        }
    }
    if (canonical.empty()) {
        plan.valid = false; // unknown/unauthored locale: apply NOTHING (half-wired guard)
        return plan;
    }

    plan.applied = IEqualsAscii(canonical, "auto")
                       ? UiLocale::Auto
                       : I18n::StringToLocale(canonical);
    plan.valid = true;
    plan.changed = !IEqualsAscii(current_persisted, canonical);
    plan.persisted_value = std::move(canonical);
    // Plan §5.4 propagation order: tray -> badge -> tooltip -> About.
    plan.surfaces = { LocaleSurface::Tray, LocaleSurface::Badge,
                      LocaleSurface::Tooltip, LocaleSurface::About };
    return plan;
}

UiLocaleChangePlan PlanUiLocaleChange(std::string_view current_persisted,
                                      std::string_view requested) {
    return PlanUiLocaleChangeWithSelector(GetSupportedUiLocales(), current_persisted, requested);
}

// 261231_P2 FIX-051: the running executable's FULL path, growing the buffer
// until GetModuleFileNameW no longer reports truncation (the return is the
// char count copied WITHOUT the terminator; ret == buffer size means "may be
// truncated", Vista+ also sets ERROR_INSUFFICIENT_BUFFER). The old fixed
// MAX_PATH buffer silently cut paths >= 260 chars, so a deep install wrote a
// dead Run value while the checkbox showed ON.
bool GetCurrentExePathForRunKey(std::wstring& out) {
    out.clear();
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD ret = ::GetModuleFileNameW(
            nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (ret == 0) {
            return false;
        }
        if (ret < static_cast<DWORD>(buf.size())) {
            out.assign(buf.data(), static_cast<std::size_t>(ret));
            return !out.empty();
        }
        if (buf.size() >= 32768u) {
            return false; // beyond the NT extended-length ceiling
        }
        buf.resize(buf.size() * 2);
    }
}

// 261231_P2 FIX-051 (pure): does the Run value `value` launch `exe_path`?
// Accepts the quoted form this code writes ("C:\dir\app.exe"), the unquoted
// form an older/manual entry may carry, and an optional space-separated
// argument tail after the quoted path. Comparison is ASCII case-insensitive
// (Windows paths) with '/' normalised to '\\'. A stale or foreign path (an
// uninstalled location, another program) answers false, so the checkbox no
// longer shows ON for a dead auto-start.
bool StartWithWindowsValueMatchesExe(std::wstring_view value,
                                     std::wstring_view exe_path) {
    auto trim = [](std::wstring_view v) {
        while (!v.empty() && (v.front() == L' ' || v.front() == L'\t' ||
                              v.front() == L'\r' || v.front() == L'\n')) {
            v.remove_prefix(1);
        }
        while (!v.empty() && (v.back() == L' ' || v.back() == L'\t' ||
                              v.back() == L'\r' || v.back() == L'\n')) {
            v.remove_suffix(1);
        }
        return v;
    };
    value = trim(value);
    if (value.empty() || exe_path.empty()) {
        return false;
    }
    std::wstring_view path;
    if (value.front() == L'"') {
        const std::size_t close = value.find(L'"', 1);
        if (close == std::wstring_view::npos) {
            return false; // unterminated quote: malformed value
        }
        path = value.substr(1, close - 1);
        // Anything after the closing quote must be an argument tail; a value
        // that continues with another path-ish token is not our entry.
        const std::wstring_view rest = trim(value.substr(close + 1));
        if (!rest.empty() && rest.front() != L'-' && rest.front() != L'/') {
            return false;
        }
    } else {
        const std::size_t sp = value.find(L' ');
        path = sp == std::wstring_view::npos ? value : value.substr(0, sp);
    }
    path = trim(path);
    auto normalize = [](std::wstring_view p) {
        std::wstring out(p);
        for (wchar_t& c : out) {
            if (c == L'/') c = L'\\';
            if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        }
        return out;
    };
    return normalize(path) == normalize(trim(exe_path));
}

bool I18n::IsStartWithWindowsEnabled() {
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegistryKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    // 261231_P2 FIX-051: grow the query buffer (a REG_SZ can exceed MAX_PATH
    // and the old fixed buffer made RegQueryValueExW answer
    // ERROR_MORE_DATA, which the presence-only check read as "enabled").
    DWORD size = 0;
    DWORD type = 0;
    LSTATUS status = ::RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &size);
    if (status != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t)) {
        ::RegCloseKey(hKey);
        return false;
    }
    std::wstring raw(size / sizeof(wchar_t), L'\0');
    status = ::RegQueryValueExW(hKey, kRunValueName, nullptr, &type,
                                reinterpret_cast<LPBYTE>(raw.data()), &size);
    ::RegCloseKey(hKey);
    if (status != ERROR_SUCCESS || type != REG_SZ) {
        return false;
    }
    // Trim the terminator(s) the query leaves inside the sized buffer.
    while (!raw.empty() && raw.back() == L'\0') {
        raw.pop_back();
    }
    // 261231_P2 FIX-051: COMPARE the stored value with the CURRENT exe path.
    // Presence alone reported a stale (uninstalled) or foreign entry as ON;
    // a value that does not launch this exe is OFF.
    std::wstring exe_path;
    if (!GetCurrentExePathForRunKey(exe_path)) {
        return false;
    }
    return StartWithWindowsValueMatchesExe(raw, exe_path);
}

// 261231_P2 FIX-051: the CHECKED setter. Every Win32 result is inspected and
// reported (shape-only: the LSTATUS code, never the path): the old void body
// ignored RegOpenKeyExW / RegSetValueExW / RegDeleteValueW and truncated the
// exe path at MAX_PATH, so a failed registry write was silent and the UI's
// optimistic checkbox state claimed success. Returns true when the registry
// now reflects `enable` (deleting an absent value counts as success: the
// requested end state holds). I18n::SetStartWithWindows (the frozen header
// signature, outside this unit's write set) delegates here.
// 261231_P2 FIX-051: test-only failure injection for the hub refusal pin (the
// account_store.cpp SetWriteFailureForTest precedent). When armed,
// SetStartWithWindowsChecked answers false WITHOUT touching the registry, so a
// headless hub apply can exercise the refusal arm without writing (or
// deleting) the user's real Run value.
bool& StartWithWindowsWriteFailureForTestFlag() {
    static bool flag = false;
    return flag;
}

void SetStartWithWindowsWriteFailureForTest(bool fail) {
    StartWithWindowsWriteFailureForTestFlag() = fail;
}

bool SetStartWithWindowsChecked(bool enable) {
    if (StartWithWindowsWriteFailureForTestFlag()) {
        return false;
    }
    HKEY hKey = nullptr;
    const LSTATUS open = ::RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegistryKey, 0,
                                         KEY_SET_VALUE, &hKey);
    if (open != ERROR_SUCCESS) {
        DIAG_F("I18N/StartWithWindows/001: Run key open failed (err=%ld)\n",
               static_cast<long>(open));
        return false;
    }
    bool ok = false;
    if (enable) {
        std::wstring exe_path;
        if (!GetCurrentExePathForRunKey(exe_path)) {
            DIAG_F("I18N/StartWithWindows/002: exe path unresolved/truncated\n");
            ::RegCloseKey(hKey);
            return false;
        }
        const std::wstring quoted = L"\"" + exe_path + L"\"";
        const LSTATUS st = ::RegSetValueExW(
            hKey, kRunValueName, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(quoted.c_str()),
            static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
        ok = (st == ERROR_SUCCESS);
        if (!ok) {
            DIAG_F("I18N/StartWithWindows/003: Run value write failed (err=%ld)\n",
                   static_cast<long>(st));
        }
    } else {
        const LSTATUS st = ::RegDeleteValueW(hKey, kRunValueName);
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
        if (!ok) {
            DIAG_F("I18N/StartWithWindows/004: Run value delete failed (err=%ld)\n",
                   static_cast<long>(st));
        }
    }
    ::RegCloseKey(hKey);
    return ok;
}

void I18n::SetStartWithWindows(bool enable) {
    // 261231_P2 FIX-051: the void signature is frozen in i18n.hpp (outside
    // this unit's write set); the real verdict comes from the checked body.
    (void)SetStartWithWindowsChecked(enable);
}

} // namespace emebalachat
