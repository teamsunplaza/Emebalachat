#!/usr/bin/env python3
"""Installer DISPLAY-text gate (session 260911_0001, REQ-006 permanent gate).

Why this gate exists
--------------------
The static gate (tools/check_installer_encoding.py) audits compile *inputs*.
The 0.10.0 mojibake bug lived in the *display* layer: CreateOutputMsgMemoPage
hands its string to TRichEditViewer; when given PLAIN text the viewer's
internal plain->RTF conversion writes non-ASCII as ANSI hex escapes under the
language code page (CP949 for Korean), so AboutBody/GuideBody rendered as
CP949-misdecode-of-UTF-8 in every language containing non-ASCII characters.
See docs/260911_0001_session_installer-mojibake-regression/
115200_debug-rootcause-installer-mojibake.md for the byte-level proof.

What it does
------------
1. Extracts the REAL [Languages] + [CustomMessages] sections and the actual
   ToRtf()/MessageLines() functions from installer/setup.iss (verbatim code
   transplant) and compiles a lowest-privilege, payload-free probe wizard
   carrying the same three memo pages as the product installer (About,
   SharedEngine, Guide).
2. For each /LANG in the 11 authored About/SharedEngine/Guide locales (plus
   english fallback for the other 21), launches the probe wizard and dumps
   every TRichEditViewer child
   via WM_GETTEXT. TRichEditViewer parses its RTF at assignment time inside
   InitializeWizard, so all three memo viewers are fully populated (and the
   display conversion is exercised) without needing page navigation — this is
   exactly the read-back mechanism the debug session used to reproduce the
   bug and validate the fix (tools_tmp_mb17b_dump.py / tools_tmp_mb19_rtf.py).
   Assertions:
     - all three memo pages materialise (3 viewers, distinct content);
     - About/SharedEngine/Guide-body clean tokens are present, assigned to
       the right viewer (about tokens in the viewer WITHOUT guide tokens, etc.);
     - no mojibake signature: U+FFFD, nor the CP949-misdecode-of-UTF-8 form
       of each body's own non-ASCII seed (the exact bug output);
     - no raw RTF control words leaked into the rendered text.
   A modal #32770 error dialog (raised by InitializeWizard) owned by the
   probe fails the gate.
3. Exit code 0 = PASS, non-zero = FAIL (fails closed; run before shipping
   alongside tools/check_installer_encoding.py).

Non-intrusive mode (261226_0001): the probe wizard must never appear on the
user's desktop. The parent process creates a dedicated desktop
(CreateDesktopW, name "emebala-display-gate", on the current window station,
access = DESKTOP_READOBJECTS|CREATEWINDOW|ENUMERATE|WRITEOBJECTS; never
SWITCHDESKTOP) and then re-execs THIS script onto it via
CreateProcessW(STARTUPINFOW.lpDesktop=..., --on-hidden-desktop <name>),
waiting and relaying the child's exit code; CloseDesktop runs in a finally.
The child process starts ON that desktop (lpDesktop, not SetThreadDesktop:
SetThreadDesktop fails on any thread that owns windows and a desktop cannot
be inherited by a fresh thread - a fresh PROCESS picks it up from lpDesktop
instead), so its EnumWindows/WM_GETTEXT/close sequence sees the probe there
and the probe can never be shown on the interactive desktop. The probe
dgate.exe is itself launched with an explicit lpDesktop. Fallbacks, printed
as WARNING and running exactly the legacy interactive path: CreateDesktopW
failure, or re-exec CreateProcessW failure. Env kill-switch
EMEGATE_INTERACTIVE=1 forces the legacy path. The R3-03 ownership/title/kill
safeguards below are per-process-tree and desktop-agnostic - unchanged.

Run isolation (R3-03, 261205_0002): each gate invocation compiles its probe
with a UNIQUE AppName/AppId token (InstDispGate-<pid>-<hex>), and ownership of
every window this gate reads, closes or kills is bound to the LAUNCHED process
tree - a Toolhelp32 parent/child walk from the Popen'd probe plus a process
creation-time guard against PID reuse. A stale or concurrent probe wizard can
therefore never be selected as "the" wizard, misread as an error/exit dialog,
or terminated. Cleanup answers the wizard's own "Exit Setup?" confirm dialog
(posted BM_CLICK on its IDYES/IDOK button) and touches only the run's own
windows/processes; all interaction is posted messages - no foreground
activation, no synthetic input (headless rule preserved).

Project rule enforced (installer/README.md):
  - About/SharedEngine/Guide memo bodies MUST be produced by the RTF-safe
    MessageLines(); plain non-ASCII text must never reach a memo page.

Usage:
  python tools/check_installer_display_text.py [--langs korean,english]
                                               [--inno "C:\\path\\to\\Inno Setup 6"]
                                               [--keep]  (keep the probe dir)
"""
from __future__ import annotations

import argparse
import ctypes
import msvcrt
import os
import pathlib
import re
import secrets
import shutil
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

WS = pathlib.Path(__file__).resolve().parent.parent
ISS = WS / "installer" / "setup.iss"

user32 = ctypes.windll.user32
kernel32 = ctypes.windll.kernel32
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

# Hidden-desktop mode (261226_0001): full-width HANDLE results and exact
# signatures for the calls the re-exec/hidden-desktop path makes (the
# defaults would truncate handles to 32 bits on x64).
user32.CreateDesktopW.restype = wintypes.HANDLE
user32.CloseDesktop.argtypes = [wintypes.HANDLE]
user32.CloseDesktop.restype = wintypes.BOOL
kernel32.GetCurrentProcess.restype = wintypes.HANDLE
kernel32.DuplicateHandle.argtypes = [
    wintypes.HANDLE, wintypes.HANDLE, wintypes.HANDLE,
    ctypes.POINTER(wintypes.HANDLE), wintypes.DWORD, wintypes.BOOL,
    wintypes.DWORD,
]
kernel32.DuplicateHandle.restype = wintypes.BOOL
kernel32.GetStdHandle.restype = wintypes.HANDLE
kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
kernel32.WaitForSingleObject.restype = wintypes.DWORD
kernel32.GetExitCodeProcess.argtypes = [
    wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD),
]
kernel32.GetExitCodeProcess.restype = wintypes.BOOL
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL
kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
kernel32.TerminateProcess.restype = wintypes.BOOL

WM_GETTEXT = 0x000D
WM_GETTEXTLENGTH = 0x000E
WM_CLOSE = 0x0010
PROCESS_TERMINATE = 0x0001
BM_CLICK = 0x00F5
IDOK = 1
IDYES = 6
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
TH32CS_SNAPPROCESS = 0x00000002
FILETIME_SLACK = 10_000_000  # 1 s, in 100 ns FILETIME units

# Appears in the wizard title 'Setup - <name>'. R3-03 (261205_0002): the name
# carries a per-run token so a stale or concurrent probe wizard can never share
# this run's title/AppId; the launched process tree (never the title) is the
# ownership authority for every window this gate touches.
PROBE_APP_NAME = f"InstDispGate-{os.getpid():x}-{secrets.token_hex(2)}"

LANGS_DEFAULT = ["korean", "japanese", "chinesesimplified", "chinesetraditional",
                 "english", "spanish", "portuguese", "brazilianportuguese",
                 "french", "german", "italian"]

# Clean tokens expected in each memo body (verbatim prefixes from
# installer/setup.iss [CustomMessages]; %n = Inno line break, not matched here).
EXPECTED_ABOUT = {
    "korean": ["에메발라 챗 — 텍스트를 입력하는", "핵심 기능", "모든 텍스트 상자",
               "기본 로컬 모델 102개", "Google 102개", "모델 107개", "GGUF",
               "Hy-MT3 1.8B", "Apache-2.0", "보장하지 않습니다"],
    "japanese": ["エメバラチャット — テキストを入力する", "主な機能",
                 "内蔵ローカルモデル102言語", "Google 102言語", "モデル107言語", "GGUF",
                 "Hy-MT3 1.8B", "Apache-2.0", "保証するものではありません"],
    "chinesesimplified": ["埃梅巴拉 翻译——在您输入的任何地方", "主要功能",
                          "内置本地模型支持102种目标语言", "Google支持102种",
                          "GGUF模型支持107种", "GGUF", "Hy-MT3 1.8B", "Apache-2.0",
                          "不代表"],
    "chinesetraditional": ["埃梅巴拉 翻譯——在您輸入的任何地方", "主要功能",
                           "內建本機模型支援102種目標語言", "Google支援102種",
                           "GGUF模型支援107種", "GGUF", "Hy-MT3 1.8B", "Apache-2.0",
                           "不代表"],
    "english": ["Emebala Chat \u2014 real-time AI translation", "Key features:",
                "\u2022", "102 target languages", "102 with Google", "107 with",
                "Hy-MT3 1.8B", "Apache-2.0", "not a guarantee"],
    "spanish": ["Emebala Chat \u2014 traducci\u00f3n por IA", "Funciones principales:",
                "102 idiomas de destino", "102 con Google", "107 con",
                "Hy-MT3 1.8B", "Apache-2.0", "no garantizan"],
    "portuguese": ["O Emebala Chat \u2014 tradu\u00e7\u00e3o por IA", "Funcionalidades principais:",
                   "102 idiomas de destino", "102 com o Google", "107 com",
                   "Hy-MT3 1.8B", "Apache-2.0", "n\u00e3o garantem"],
    "brazilianportuguese": ["O Emebala Chat \u2014 tradu\u00e7\u00e3o de IA", "Principais recursos:",
                            "102 idiomas de destino", "102 com o Google", "107 com",
                            "Hy-MT3 1.8B", "Apache-2.0", "n\u00e3o garantem"],
    "french": ["Emebala Chat \u2014 la traduction IA", "Fonctionnalit\u00e9s cl\u00e9s :",
               "102 langues cibles", "102 avec Google", "107 avec",
               "Hy-MT3 1.8B", "Apache-2.0", "sans garantir"],
    "german": ["Emebala Chat \u2014 Echtzeit-KI-\u00dcbersetzung", "Hauptfunktionen:",
               "102 Zielsprachen", "102 mit Google", "107 mit",
               "Hy-MT3 1.8B", "Apache-2.0", "garantieren nicht"],
    "italian": ["Emebala Chat \u2014 traduzione IA", "Funzionalit\u00e0 principali:",
                "102 lingue di destinazione", "102 con Google", "107 con",
                "Hy-MT3 1.8B", "Apache-2.0", "non garantiscono"],
}
EXPECTED_GUIDE = {
    "korean": ["단축키 (config.json에서 변경 가능)", "번역 켜기/끄기", "\u2014"],
    "japanese": ["ホットキー（config.jsonで変更可能）", "翻訳のオン/オフ", "\u2014"],
    "chinesesimplified": ["快捷键（可在 config.json 中配置）", "开启/关闭翻译", "\u2014"],
    "chinesetraditional": ["快捷鍵（可在 config.json 中設定）", "開啟/關閉翻譯", "\u2014"],
    "english": ["Hotkeys (configurable in config.json)", "F9 \u2014", "\u2014",
                "Enjoy Emebala Chat!"],
    "spanish": ["Teclas de acceso rápido", "F9 \u2014", "\u2014",
                "Disfrute de Emebala Chat!"],
    "portuguese": ["Teclas de atalho", "F9 \u2014", "\u2014",
                   "Aproveite o Emebala Chat!"],
    "brazilianportuguese": ["Teclas de atalho", "F9 \u2014", "\u2014",
                            "Aproveite o Emebala Chat!"],
    "french": ["Raccourcis clavier", "F9 \u2014", "\u2014",
               "Profitez d'Emebala Chat !"],
    "german": ["Tastenk\u00fcrzel", "F9 \u2014", "\u2014", "Viel Spa\u00df mit Emebala Chat!"],
    "italian": ["Scorciatoie da tastiera", "F9 \u2014", "\u2014", "Goditi Emebala Chat!"],
}
EXPECTED_SHARED = {
    "korean": ["다른 Emebala 제품(Reader/Listener)과 공유하는",
               "(%LOCALAPPDATA%\\Emebala\\Common)", "공유 엔진과 AI 모델은 그대로 유지됩니다"],
    "japanese": ["他のEmebala製品（Reader/Listener）と共有する",
                 "（%LOCALAPPDATA%\\Emebala\\Common）", "共有エンジンとAIモデルは保持されます"],
    "chinesesimplified": ["与其他埃梅巴拉产品（Reader/Listener）共享的",
                          "（%LOCALAPPDATA%\\Emebala\\Common）", "共享引擎和AI模型就会保留"],
    "chinesetraditional": ["與其他埃梅巴拉產品（Reader/Listener）共用的",
                           "（%LOCALAPPDATA%\\Emebala\\Common）", "共用引擎和AI模型就會保留"],
    "spanish": ["compartido con otros productos Emebala",
                "(%LOCALAPPDATA%\\Emebala\\Common)",
                "el motor compartido y el modelo de IA se conservan"],
    "portuguese": ["partilhado com outros produtos Emebala",
                   "(%LOCALAPPDATA%\\Emebala\\Common)",
                   "o motor partilhado e o modelo de IA s\u00e3o conservados"],
    "brazilianportuguese": ["compartilhado com outros produtos Emebala",
                            "(%LOCALAPPDATA%\\Emebala\\Common)",
                            "o motor compartilhado e o modelo de IA s\u00e3o mantidos"],
    "french": ["partag\u00e9 avec d'autres produits Emebala",
               "(%LOCALAPPDATA%\\Emebala\\Common)",
               "le moteur partag\u00e9 et le mod\u00e8le IA sont conserv\u00e9s"],
    "german": ["mit anderen Emebala-Produkten", "(%LOCALAPPDATA%\\Emebala\\Common)",
               "die geteilte Engine und das KI-Modell erhalten"],
    "italian": ["condiviso con altri prodotti Emebala",
                "(%LOCALAPPDATA%\\Emebala\\Common)",
                "il motore condiviso e il modello IA vengono conservati"],
    "english": ["shared with other Emebala products",
                "(%LOCALAPPDATA%\\Emebala\\Common)",
                "keeps the shared engine and AI model"],
}

# Populated by load_bodies() from the real [CustomMessages] at run time.
BODIES: dict[str, dict[str, str]] = {}


def find_inno_dir(override: str | None) -> pathlib.Path | None:
    if override:
        p = pathlib.Path(override)
        return p if p.exists() else None
    candidates = []
    local_appdata = os.environ.get("LOCALAPPDATA", "")
    if local_appdata:
        # 261205_0002 sec-fix: an empty LOCALAPPDATA must not build the relative
        # candidate "Programs/Inno Setup 6" (CWD-relative execution risk).
        candidates.append(pathlib.Path(local_appdata) / "Programs" / "Inno Setup 6")
    candidates += [
        pathlib.Path(r"C:\Program Files (x86)\Inno Setup 6"),
        pathlib.Path(r"C:\Program Files\Inno Setup 6"),
    ]
    try:
        import winreg

        for hive in (winreg.HKEY_LOCAL_MACHINE, winreg.HKEY_CURRENT_USER):
            for view in (getattr(winreg, "KEY_WOW64_64KEY", 0), 0):
                try:
                    key = winreg.OpenKey(
                        hive,
                        r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1",
                        0, winreg.KEY_READ | view,
                    )
                    loc = winreg.QueryValueEx(key, "InstallLocation")[0]
                    if loc and pathlib.Path(loc).exists():
                        return pathlib.Path(loc)
                except OSError:
                    pass
    except ImportError:
        pass
    for c in candidates:
        if c.exists():
            return c
    return None


def extract(raw: str, name: str) -> str:
    m = re.search(rf"(?ms)^\[{re.escape(name)}\]\s*\n(.*?)(?=^\[|\Z)", raw)
    if not m:
        raise SystemExit(f"SETUP-ISS-PARSE-ERROR: section [{name}] not found")
    return m.group(1)


def extract_func(raw: str, signature: str) -> str:
    """Grab a top-level Pascal function verbatim (to its own 'end;')."""
    m = re.search(rf"(?ms)^{re.escape(signature)}.*?^end;$", raw)
    if not m:
        raise SystemExit(
            f"SETUP-ISS-PARSE-ERROR: function '{signature}' not found in "
            f"{ISS.name}. The About/SharedEngine/Guide memo pages require the RTF-safe "
            "MessageLines() (see installer/README.md); gate refuses to run "
            "against an installer without it."
        )
    return m.group(0)


def load_bodies(raw: str) -> None:
    """Store AboutBody/SharedEngineBody/GuideBody per probed language for
    mojibake seeding."""
    cm = extract(raw, "CustomMessages")
    entries: dict[str, str] = {}
    cur: str | None = None
    for line in cm.splitlines():
        m = re.match(r"(?i)^([a-z]+)\.([A-Za-z][A-Za-z0-9]*)=(.*)$", line)
        if m:
            cur = f"{m.group(1).lower()}.{m.group(2)}"
            entries[cur] = m.group(3)
        elif line.lstrip().startswith((">", "\"")) and cur:  # rare continuations
            entries[cur] += line.strip()
    for lang in LANGS_DEFAULT:
        about = entries.get(f"{lang}.AboutBody")
        shared = entries.get(f"{lang}.SharedEngineBody")
        guide = entries.get(f"{lang}.GuideBody")
        if not about or not shared or not guide:
            raise SystemExit(
                f"SETUP-ISS-PARSE-ERROR: AboutBody/SharedEngineBody/GuideBody "
                f"missing for {lang}"
            )
        BODIES[lang] = {"about": about, "shared": shared, "guide": guide}


def check_current_claims(raw: str) -> None:
    """261203_0001: pin the current About memo in every authored locale."""
    cm = extract(raw, "CustomMessages")
    about = {}
    for line in cm.splitlines():
        m = re.match(r"(?i)^([a-z]+)\.AboutBody=(.*)$", line)
        if m:
            about[m.group(1).lower()] = m.group(2)
    errors = []
    if set(about) != set(LANGS_DEFAULT):
        errors.append(f"AboutBody locales {sorted(about)} != {sorted(LANGS_DEFAULT)}")
    stale = ("38 languages", "38 idiomas", "38 lingue", "38 langues", "38 Sprachen",
             "38개", "38言語", "38种", "38種", "88 languages", "88 idiomas",
             "88 lingue", "88 langues", "88 Sprachen", "88개", "88言語",
             "88种", "88種", "89 languages", "89 idiomas", "89 lingue",
             "89 langues", "89 Sprachen", "89개", "89言語", "89种", "89種",
             "Hy-MT2")
    for lang in LANGS_DEFAULT:
        body = about.get(lang, "")
        if any(token in body for token in stale):
            errors.append(f"{lang}: stale language count or Hy-MT2 claim")
        nums = re.findall(r"\d+", body)
        if nums[:3] != ["102", "102", "107"]:
            errors.append(f"{lang}: AboutBody counts {nums[:3]} != ['102', '102', '107']")
        if "GGUF" not in body:
            errors.append(f"{lang}: AboutBody does not name the GGUF model route")
        if "Hy-MT3 1.8B" not in body or "Apache-2.0" not in body:
            errors.append(f"{lang}: AboutBody lost the Hy-MT3 Apache-2.0 attribution")
        if "%n%n" not in body:
            errors.append(f"{lang}: AboutBody lost the MessageLines paragraph separator")
    if errors:
        raise SystemExit("CURRENT-ABOUT-TEXT-FAIL:\n  " + "\n  ".join(errors))
    print("CURRENT ABOUT TEXT: PASS - 11 authored locales state 102/102/107, "
          "Hy-MT3 1.8B, Apache-2.0 and GGUF; no stale 38/88/89 or Hy-MT2.")


def mojibake_markers(lang: str) -> list[str]:
    """The bug's own output: body non-ASCII seeds re-encoded UTF-8 -> CP949.
    Only non-ASCII fragments are used (an ASCII seed cannot garble this way)."""
    markers = ["\ufffd"]
    for page in ("about", "shared", "guide"):
        body = BODIES[lang][page].replace("%n", "")
        # all maximal non-ASCII runs of >= 3 chars, first 2 runs per body
        runs = re.findall(r"[^\x00-\x7f]{3,}", body)
        for run in runs[:2]:
            markers.append(run[:8].encode("utf-8").decode("cp949", "replace"))
    return [m for m in markers if m and m != "\ufffd" or m == "\ufffd"]


def build_probe(inno_dir: pathlib.Path, workdir: pathlib.Path) -> pathlib.Path:
    raw = ISS.read_bytes().decode("utf-8-sig")
    check_current_claims(raw)
    load_bodies(raw)
    languages = extract(raw, "Languages").replace(
        '"languages\\', f'"{WS}\\installer\\languages\\'
    )
    custom = extract(raw, "CustomMessages")
    to_rtf = extract_func(raw, "function ToRtf(const S: String): String;")
    msg_lines = extract_func(raw, "function MessageLines(const MsgName: String): String;")

    code = (
        "[Code]\n"
        + to_rtf
        + "\n\n"
        + msg_lines
        + "\n\nvar\n  AboutPage: TWizardPage;\n  SharedPage: TWizardPage;\n\n"
        "procedure InitializeWizard();\n"
        "begin\n"
        "  AboutPage := CreateOutputMsgMemoPage(wpWelcome,\n"
        "    CustomMessage('AboutTitle'), '', '', MessageLines('AboutBody'));\n"
        "  SharedPage := CreateOutputMsgMemoPage(AboutPage.ID,\n"
        "    CustomMessage('SharedEngineTitle'), '', '', MessageLines('SharedEngineBody'));\n"
        "  CreateOutputMsgMemoPage(SharedPage.ID,\n"
        "    CustomMessage('GuideTitle'), '', '', MessageLines('GuideBody'));\n"
        "end;\n"
    )
    script = (
        "[Setup]\n"
        f"AppName={PROBE_APP_NAME}\n"
        "AppVersion=1.0\n"
        "DefaultDirName={localappdata}\\Programs\\installer_display_gate\n"
        "PrivilegesRequired=lowest\n"
        "WindowVisible=no\n"
        "DisableProgramGroupPage=yes\n"
        "OutputDir=" + str(workdir / "out").replace("\\", "\\\\") + "\n"
        "OutputBaseFilename=dgate\n"
        "Compression=none\n"
        "Uninstallable=no\n"
        "CreateAppDir=no\n"
        "\n[Languages]\n" + languages + "\n[CustomMessages]\n" + custom + "\n" + code
    )
    iss = workdir / "dgate.iss"
    iss.write_bytes(b"\xef\xbb\xbf" + script.encode("utf-8"))
    r = subprocess.run(
        [str(inno_dir / "ISCC.exe"), str(iss)], capture_output=True, text=True,
        encoding="utf-8", errors="replace", timeout=900,
    )
    exe = workdir / "out" / "dgate.exe"
    if r.returncode != 0 or not exe.exists():
        print(r.stdout[-2000:])
        raise SystemExit("PROBE-COMPILE-FAIL: see ISCC output above")
    return exe


# --------------------------------------------------------------------- win32
def get_class(hwnd) -> str:
    b = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, b, 256)
    return b.value


def window_pid(hwnd) -> int:
    pid = wintypes.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def window_title(hwnd) -> str:
    b = ctypes.create_unicode_buffer(512)
    user32.GetWindowTextW(hwnd, b, 512)
    return b.value


def get_text(hwnd) -> str:
    n = user32.SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, 0)
    if n > 0:
        buf = ctypes.create_unicode_buffer(n + 2)
        user32.SendMessageW(hwnd, WM_GETTEXT, n + 2, buf)
        return buf.value
    return window_title(hwnd)


# ------------------------------------------------- R3-03 ownership binding
class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD),
        ("cntUsage", wintypes.DWORD),
        ("th32ProcessID", wintypes.DWORD),
        ("th32DefaultHeapID", ctypes.c_size_t),
        ("th32ModuleID", wintypes.DWORD),
        ("cntThreads", wintypes.DWORD),
        ("th32ParentProcessID", wintypes.DWORD),
        ("pcPriClassBase", ctypes.c_long),
        ("dwFlags", wintypes.DWORD),
        ("szExeFile", ctypes.c_wchar * 260),
    ]


INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


def filetime_now() -> int:
    ft = wintypes.FILETIME()
    kernel32.GetSystemTimeAsFileTime(ctypes.byref(ft))
    return (ft.dwHighDateTime << 32) | ft.dwLowDateTime


def process_creation_time(pid: int) -> int | None:
    """Creation FILETIME of `pid`, or None if the process is gone/unreadable.
    Used to defeat PID reuse when adopting and killing process-tree members."""
    h = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None
    try:
        c = wintypes.FILETIME()
        e = wintypes.FILETIME()
        k = wintypes.FILETIME()
        x = wintypes.FILETIME()
        if not kernel32.GetProcessTimes(h, ctypes.byref(c), ctypes.byref(e),
                                        ctypes.byref(k), ctypes.byref(x)):
            return None
        return (c.dwHighDateTime << 32) | c.dwLowDateTime
    finally:
        kernel32.CloseHandle(h)


def collect_owned_pids(root_pid: int, not_before: int) -> dict[int, int]:
    """pid -> creation FILETIME for the process TREE rooted at the launched
    probe (`root_pid`), including only processes created at/after `not_before`
    (the pre-launch stamp). The tree walk survives the launcher stub exiting:
    children keep their recorded parent PID. This dict is the gate's ONLY
    ownership authority - a window is never read, closed or killed unless its
    PID is in here (and re-verified at kill time)."""
    owned: dict[int, int] = {}
    children: dict[int, list[int]] = {}
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap in (0, INVALID_HANDLE_VALUE):
        return owned
    try:
        entry = PROCESSENTRY32W()
        entry.dwSize = ctypes.sizeof(PROCESSENTRY32W)
        ok = kernel32.Process32FirstW(snap, ctypes.byref(entry))
        while ok:
            children.setdefault(entry.th32ParentProcessID, []).append(
                entry.th32ProcessID)
            ok = kernel32.Process32NextW(snap, ctypes.byref(entry))
    finally:
        kernel32.CloseHandle(snap)
    pending = [root_pid]
    seen: set[int] = set()
    while pending:
        pid = pending.pop()
        if pid in seen:
            continue
        seen.add(pid)
        ft = process_creation_time(pid)
        if ft is None or ft < not_before - FILETIME_SLACK:
            continue  # dead, unreadable, or a reused PID from an older process
        owned[pid] = ft
        pending.extend(children.get(pid, ()))
    return owned


def owned_wizards(owned: dict[int, int]) -> list[tuple[int, int]]:
    """(hwnd, pid) of TWizardForm windows OWNED by this run's process tree and
    carrying this run's unique title. Ownership is authoritative; the title is
    a secondary sanity check - a leftover wizard from another run can match
    neither."""
    found: list[tuple[int, int]] = []

    def cb(h, lp):
        pid = window_pid(h)
        if (get_class(h) == "TWizardForm" and pid in owned
                and PROBE_APP_NAME in window_title(h)):
            found.append((h, pid))
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return sorted(found)


def error_dialogs(owned: dict[int, int]) -> list[int]:
    """Visible #32770 dialogs OWNED by this run's process tree only."""
    found: list[int] = []

    def cb(h, lp):
        if (get_class(h) == "#32770" and window_pid(h) in owned
                and user32.IsWindowVisible(h)):
            found.append(h)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return sorted(found)


def memo_viewer_texts(wnd) -> list[str]:
    out: list[str] = []

    def cb(h, lp):
        if get_class(h) == "TRichEditViewer":
            out.append(get_text(h))
        return True

    user32.EnumChildWindows(wnd, WNDENUMPROC(cb), 0)
    return out


def kill_owned(pid: int, adopted_ft: int) -> None:
    """Terminate a process this gate adopted into its OWN tree - and only if
    the PID still names the same process instance (creation FILETIME match),
    so a reused PID can never be killed. Never call this for anything else."""
    if process_creation_time(pid) != adopted_ft:
        return
    h = kernel32.OpenProcess(PROCESS_TERMINATE, False, pid)
    if h:
        kernel32.TerminateProcess(h, 1)
        kernel32.CloseHandle(h)


def answer_exit_dialogs(owned: dict[int, int], deadline: float) -> None:
    """Inno's wizard raises a modal '#32770' confirm ("Exit Setup?") on
    WM_CLOSE. Dismiss it by posting BM_CLICK to its IDYES/IDOK button (or
    WM_CLOSE to the dialog) - posted messages only, never foreground input.
    Only dialogs owned by this run's tree are touched."""
    while time.time() < deadline:
        dlgs = error_dialogs(owned)
        if not dlgs:
            return
        for d in dlgs:
            clicked = []

            def cb(h, lp):
                if get_class(h) == "Button" and user32.GetDlgCtrlID(h) in (IDOK, IDYES):
                    clicked.append(h)
                return True

            user32.EnumChildWindows(d, WNDENUMPROC(cb), 0)
            if clicked:
                for b in sorted(clicked):
                    user32.PostMessageW(b, BM_CLICK, 0, 0)
            else:
                user32.PostMessageW(d, WM_CLOSE, 0, 0)
        time.sleep(0.3)


def close_owned_wizards(owned: dict[int, int]) -> None:
    """Close THIS run's probe wizard(s) and their exit dialogs, then terminate
    whatever remains of this run's tree. Nothing outside `owned` is touched."""
    for h, _pid in owned_wizards(owned):
        user32.PostMessageW(h, WM_CLOSE, 0, 0)
    answer_exit_dialogs(owned, time.time() + 5.0)
    time.sleep(0.5)
    for h, _pid in owned_wizards(owned):
        user32.PostMessageW(h, WM_CLOSE, 0, 0)
    answer_exit_dialogs(owned, time.time() + 3.0)
    for pid, ft in owned.items():
        kill_owned(pid, ft)


# ---------------------------------------------------- hidden desktop (261226_0001)
# The gate's own window/enum thread must SEE the probe, and the probe must
# never be shown on the user's interactive desktop. SetThreadDesktop cannot
# deliver that: it fails on any thread that owns windows (a GUI-ish host may
# own some), and a fresh thread cannot inherit a desktop. A fresh PROCESS can:
# STARTUPINFOW.lpDesktop puts every thread of the child on the named desktop
# from process start, before it creates anything. So the parent stays on the
# interactive desktop, creates the gate desktop, re-execs THIS script onto it
# (--on-hidden-desktop), waits and relays the exit code; the child runs the
# whole gate (compile + probe launches + enum/read/close) on that desktop.
HIDDEN_DESKTOP_NAME = "emebala-display-gate"
# DESKTOP_READOBJECTS | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE |
# DESKTOP_WRITEOBJECTS. DESKTOP_SWITCHDESKTOP deliberately absent: nothing
# in this gate ever makes the gate desktop the input desktop.
DESKTOP_ACCESS = 0x0001 | 0x0002 | 0x0040 | 0x0080
EMEGATE_INTERACTIVE_ENV = "EMEGATE_INTERACTIVE"
STARTF_USESTDHANDLES = 0x00000100
DUPLICATE_SAME_ACCESS = 0x00000002
INFINITE = 0xFFFFFFFF
STILL_ACTIVE = 259
STD_INPUT_HANDLE = -10
STD_OUTPUT_HANDLE = -11
STD_ERROR_HANDLE = -12

# Desktop the current process runs this gate on: None = interactive desktop
# (the legacy path). Set in main() before any probe is launched; the probe
# inherits it explicitly, never by accident.
PROBE_DESKTOP: str | None = None


class STARTUPINFOW(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("lpReserved", wintypes.LPWSTR),
        ("lpDesktop", wintypes.LPWSTR),
        ("lpTitle", wintypes.LPWSTR),
        ("dwX", wintypes.DWORD),
        ("dwY", wintypes.DWORD),
        ("dwXSize", wintypes.DWORD),
        ("dwYSize", wintypes.DWORD),
        ("dwXCountChars", wintypes.DWORD),
        ("dwYCountChars", wintypes.DWORD),
        ("dwFillAttribute", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("wShowWindow", wintypes.WORD),
        ("cbReserved2", wintypes.WORD),
        ("lpReserved2", ctypes.c_void_p),
        ("hStdInput", wintypes.HANDLE),
        ("hStdOutput", wintypes.HANDLE),
        ("hStdError", wintypes.HANDLE),
    ]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [
        ("hProcess", wintypes.HANDLE),
        ("hThread", wintypes.HANDLE),
        ("dwProcessId", wintypes.DWORD),
        ("dwThreadId", wintypes.DWORD),
    ]


def _handle_valid(handle: int | None) -> bool:
    """Non-NULL, non-INVALID_HANDLE_VALUE (c_void_p(-1) is all-ones)."""
    if not handle:
        return False
    return (handle & 0xFFFFFFFFFFFFFFFF) not in (0, 0xFFFFFFFFFFFFFFFF)


def _stdio_handle(stream, std_id: int) -> int:
    """HANDLE of `stream` (falls back to the process std handle), or 0."""
    try:
        if stream is not None:
            h = msvcrt.get_osfhandle(stream.fileno())
            if _handle_valid(h):
                return h
    except (OSError, ValueError, AttributeError):
        pass
    h = kernel32.GetStdHandle(std_id)
    return h if _handle_valid(h) else 0


def _inheritable_copy(handle: int) -> int | None:
    """Duplicate `handle` with inheritance enabled - STARTF_USESTDHANDLES
    only forwards INHERITABLE handles (at the same handle value) into the
    child, and the parent's std handles are not guaranteed to be."""
    if not _handle_valid(handle):
        return None
    dup = wintypes.HANDLE()
    if not kernel32.DuplicateHandle(kernel32.GetCurrentProcess(), handle,
                                    kernel32.GetCurrentProcess(),
                                    ctypes.byref(dup), 0, True,
                                    DUPLICATE_SAME_ACCESS):
        return None
    return dup.value


def spawn_gate_child(desktop: str) -> int | None:
    """Re-exec this script ONTO `desktop` (STARTUPINFOW.lpDesktop) with
    --on-hidden-desktop, forwarding this process' std handles so the child's
    output flows straight through our stdout/stderr. Returns the child's exit
    code, or None if the spawn itself failed (caller falls back to the
    interactive desktop)."""
    argv = [sys.executable, str(pathlib.Path(__file__).resolve()),
            *sys.argv[1:], "--on-hidden-desktop", desktop]
    si = STARTUPINFOW()
    si.cb = ctypes.sizeof(STARTUPINFOW)
    si.lpDesktop = desktop
    si.dwFlags = STARTF_USESTDHANDLES
    dups: list[int | None] = []
    ok = False
    pi = PROCESS_INFORMATION()
    try:
        for stream, std_id in ((sys.stdin, STD_INPUT_HANDLE),
                               (sys.stdout, STD_OUTPUT_HANDLE),
                               (sys.stderr, STD_ERROR_HANDLE)):
            dups.append(_inheritable_copy(_stdio_handle(stream, std_id)))
        if not _handle_valid(dups[1]):
            # no usable stdout: the child's verdict would be lost - refuse and
            # let the caller fall back instead of reporting an unknown result.
            return None
        si.hStdInput = dups[0] or 0
        si.hStdOutput = dups[1] or 0
        si.hStdError = dups[2] or 0
        buf = ctypes.create_unicode_buffer(subprocess.list2cmdline(argv))
        ok = kernel32.CreateProcessW(None, buf, None, None, True, 0, None,
                                     None, ctypes.byref(si), ctypes.byref(pi))
        if not ok:
            err = kernel32.GetLastError()
            print(f"WARNING: CreateProcessW(re-exec on {desktop!r}) failed "
                  f"with error {err}")
            return None
    finally:
        for d in dups:
            if d:
                kernel32.CloseHandle(d)
    kernel32.CloseHandle(pi.hThread)
    try:
        kernel32.WaitForSingleObject(pi.hProcess, INFINITE)
        code = wintypes.DWORD()
        if not kernel32.GetExitCodeProcess(pi.hProcess, ctypes.byref(code)):
            return 1
        return code.value
    finally:
        kernel32.CloseHandle(pi.hProcess)


class DesktopProcess:
    """Popen-shaped result of launching a process with an explicit
    lpDesktop. Only the members run_language uses exist: pid, poll(), kill(),
    wait(timeout)."""

    def __init__(self, handle, pid: int):
        self._handle = handle
        self.pid = pid
        self._exit: int | None = None

    def _close(self, exit_code: int) -> int:
        if self._handle is not None:
            kernel32.CloseHandle(self._handle)
            self._handle = None
        self._exit = exit_code
        return exit_code

    def poll(self) -> int | None:
        if self._handle is None:
            return self._exit
        code = wintypes.DWORD()
        if not kernel32.GetExitCodeProcess(self._handle, ctypes.byref(code)):
            return self._close(1)
        if code.value == STILL_ACTIVE:
            return None
        return self._close(code.value)

    def kill(self) -> None:
        if self._handle is not None:
            kernel32.TerminateProcess(self._handle, 1)

    def wait(self, timeout: float | None = None) -> int | None:
        if self._handle is not None:
            ms = INFINITE if timeout is None else max(0, int(timeout * 1000))
            kernel32.WaitForSingleObject(self._handle, ms)
        return self.poll()


def launch_probe(exe: pathlib.Path, lang: str, logf: pathlib.Path):
    """Launch the probe wizard for one language. On the hidden-desktop path
    the launch carries an EXPLICIT lpDesktop so the probe lands on the gate
    desktop even if desktop inheritance were ever to change; on the legacy
    interactive path it is the original plain Popen."""
    argv = [f"/LANG={lang}", f"/LOG={logf}"]
    if not PROBE_DESKTOP:
        return subprocess.Popen([str(exe), *argv])
    si = STARTUPINFOW()
    si.cb = ctypes.sizeof(STARTUPINFOW)
    si.lpDesktop = PROBE_DESKTOP
    pi = PROCESS_INFORMATION()
    buf = ctypes.create_unicode_buffer(subprocess.list2cmdline([str(exe), *argv]))
    ok = kernel32.CreateProcessW(None, buf, None, None, False, 0, None, None,
                                 ctypes.byref(si), ctypes.byref(pi))
    if not ok:
        err = kernel32.GetLastError()
        raise OSError(err, f"CreateProcessW(probe on desktop "
                           f"{PROBE_DESKTOP!r}) failed")
    kernel32.CloseHandle(pi.hThread)
    return DesktopProcess(pi.hProcess, pi.dwProcessId)


# ---------------------------------------------------------- one lang (R3-03)
# (launch FILETIME, owned pid -> creation FILETIME) per launched probe; the
# main() safety net reaps only these, never title-matching foreign windows.
RUN_OWNED_REGISTRY: list[tuple[int, dict[int, int]]] = []


def run_language(exe: pathlib.Path, lang: str, failures: list[str]) -> None:
    logf = exe.parent / f"dgate_{lang}.log"
    if logf.exists():
        logf.unlink()
    launch_ft = filetime_now()
    proc = launch_probe(exe, lang, logf)
    owned: dict[int, int] = {}
    RUN_OWNED_REGISTRY.append((launch_ft, owned))
    tmp_dirs: list[pathlib.Path] = []
    try:
        # wait for the wizard window (the extracted temp exe owns it; pid differs
        # from proc.pid) or an early process exit. Ownership is re-collected on
        # every poll so late children of the launched tree are adopted and a
        # foreign wizard is never selected.
        wnd = None
        deadline = time.time() + 25
        while time.time() < deadline and wnd is None:
            time.sleep(0.5)
            owned.update(collect_owned_pids(proc.pid, launch_ft))
            wins = owned_wizards(owned)
            if wins:
                wnd = wins[0][0]
            elif proc.poll() is not None:
                break
        if wnd is None:
            failures.append(f"{lang}: probe wizard never appeared")
            return
        # wait until all three memo viewers exist (InitializeWizard finished)
        viewers: list[str] = []
        deadline = time.time() + 15
        while time.time() < deadline and len(viewers) < 3:
            owned.update(collect_owned_pids(proc.pid, launch_ft))
            errs = error_dialogs(owned)
            if errs:
                msg = get_text(errs[0]) or "modal error dialog"
                failures.append(f"{lang}: setup engine raised an error: {msg[:120]}")
                return
            viewers = [v for v in memo_viewer_texts(wnd) if v.strip()]
            if len(viewers) < 3:
                time.sleep(0.5)

        print(f"--- {lang} --- ({len(viewers)} memo viewers)")
        if len(viewers) < 3:
            failures.append(
                f"{lang}: only {len(viewers)} populated memo viewer(s); all of "
                "About, SharedEngine and Guide pages must materialise")

        def assign(tokens: list[str]) -> str | None:
            for v in viewers:
                if all(t in v for t in tokens):
                    return v
            return None

        about_v = assign(EXPECTED_ABOUT[lang])
        shared_v = assign(EXPECTED_SHARED[lang])
        guide_v = assign(EXPECTED_GUIDE[lang])
        for page, toks, got in (("about", EXPECTED_ABOUT[lang], about_v),
                                ("shared", EXPECTED_SHARED[lang], shared_v),
                                ("guide", EXPECTED_GUIDE[lang], guide_v)):
            for tok in toks:
                # token must be in the viewer assigned to this page
                hit = got is not None and tok in got
                print(f"  [{'PASS' if hit else 'FAIL'}] {page} memo contains {tok!r}")
                if not hit:
                    failures.append(f"{lang}/{page}: missing token {tok!r}")
                    for i, v in enumerate(viewers):
                        print(f"        viewer[{i}][:120]={v[:120]!r}")
        blob = "\n".join(viewers)
        for mk in mojibake_markers(lang):
            if mk in blob:
                print(f"  [FAIL] mojibake marker {mk[:16]!r} present")
                failures.append(f"{lang}: mojibake marker {mk[:16]!r} present")
        for v in viewers:
            if "\\rtf1" in v or "\\par" in v or "\\u" in v.replace("\u005c", "X"):
                print("  [FAIL] raw RTF control words leaked into display text")
                failures.append(f"{lang}: raw RTF leaked into display")
                break
    finally:
        owned.update(collect_owned_pids(proc.pid, launch_ft))
        # R3-03: close/answer/kill THIS run's tree only (incl. the wizard's
        # "Exit Setup?" confirm), never a foreign title-matching window.
        close_owned_wizards(owned)
        if proc.poll() is None:
            proc.kill()
        proc.wait(timeout=10)
        # remove Inno extraction temp dirs this run logged
        if logf.exists():
            try:
                text = logf.read_text(encoding="utf-8", errors="replace")
                for m in re.finditer(
                        r"Created temporary directory: (.+\.tmp)", text):
                    tmp_dirs.append(pathlib.Path(m.group(1).strip()))
            except OSError:
                pass
        for d in tmp_dirs:
            shutil.rmtree(d, ignore_errors=True)


def run_gate(args: argparse.Namespace) -> int:
    """The gate proper: compile the probe, run every language, assert.
    Executes on the hidden gate desktop when invoked as the re-exec'd child
    (spawn_gate_child), and on the interactive desktop on the legacy path."""
    langs = [l.strip() for l in args.langs.split(",") if l.strip()]
    for lang in langs:
        if lang not in EXPECTED_ABOUT:
            print(f"ERROR: unknown lang {lang!r}; known: {', '.join(EXPECTED_ABOUT)}")
            return 2

    inno_dir = find_inno_dir(args.inno)
    if inno_dir is None:
        print("ERROR: Inno Setup 6 not found (use --inno). Gate cannot run.")
        return 2

    workdir = pathlib.Path(tempfile.mkdtemp(prefix="installer_display_gate_"))
    try:
        exe = build_probe(inno_dir, workdir)
        failures: list[str] = []
        for lang in langs:
            run_language(exe, lang, failures)
        print()
        if failures:
            print("DISPLAY GATE: FAIL")
            for f in failures:
                print("  -", f)
            return 1
        print("DISPLAY GATE: PASS - About+SharedEngine+Guide memo pages render "
              "clean text for all probed languages.")
        return 0
    finally:
        # R3-03 crash safety net: reap only the process trees this gate
        # launched and adopted. Title-matching windows are NEVER enumerated
        # here - a stale/concurrent probe or a user window is not this gate's
        # to close or kill.
        for reg_ft, reg_owned in RUN_OWNED_REGISTRY:
            close_owned_wizards(reg_owned)
        if not args.keep:
            shutil.rmtree(workdir, ignore_errors=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--langs", default=",".join(LANGS_DEFAULT))
    ap.add_argument("--inno", default=None, help="Inno Setup 6 install dir override")
    ap.add_argument("--keep", action="store_true", help="keep the probe build dir")
    ap.add_argument("--on-hidden-desktop", default=None, metavar="NAME",
                    help=argparse.SUPPRESS)
    args = ap.parse_args()

    global PROBE_DESKTOP
    if args.on_hidden_desktop:
        # Re-exec'd child: created WITH lpDesktop=<name>, so this whole
        # process - its EnumWindows/WM_GETTEXT/close sequence and every probe
        # it launches - lives on the gate desktop and can never surface a
        # window on the interactive desktop.
        PROBE_DESKTOP = args.on_hidden_desktop
        return run_gate(args)

    if os.environ.get(EMEGATE_INTERACTIVE_ENV) == "1":
        print(f"{EMEGATE_INTERACTIVE_ENV}=1: interactive-desktop mode (legacy); "
              "the probe wizard may become briefly visible.", flush=True)
        return run_gate(args)

    # Parent stays on the interactive desktop: create the gate desktop, spawn
    # ourselves onto it, wait, relay the exit code; CloseDesktop in finally.
    hdesk = None
    err: object = None
    try:
        hdesk = user32.CreateDesktopW(HIDDEN_DESKTOP_NAME, None, None, 0,
                                      DESKTOP_ACCESS, None)
    except (OSError, AttributeError, ValueError) as e:  # non-Windows/rights
        err = e
    if not _handle_valid(hdesk):
        detail = err if err is not None else kernel32.GetLastError()
        print(f"WARNING: CreateDesktopW({HIDDEN_DESKTOP_NAME!r}) failed "
              f"({detail}); falling back to the interactive desktop - the "
              "probe wizard may become briefly visible.", flush=True)
        return run_gate(args)

    print(f"DISPLAY GATE: hidden desktop {HIDDEN_DESKTOP_NAME!r} - the probe "
          "wizard runs off the interactive desktop.", flush=True)
    try:
        rc = spawn_gate_child(HIDDEN_DESKTOP_NAME)
        if rc is None:
            print("WARNING: could not re-exec onto the hidden desktop; "
                  "falling back to the interactive desktop - the probe wizard "
                  "may become briefly visible.", flush=True)
            return run_gate(args)
        return rc
    finally:
        user32.CloseDesktop(hdesk)


if __name__ == "__main__":
    sys.exit(main())
