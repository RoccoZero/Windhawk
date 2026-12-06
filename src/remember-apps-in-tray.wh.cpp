// ==WindhawkMod==
// @id                  remember-apps-in-tray
// @name                Remember Apps in Tray
// @description         Send windows to the tray with a right-click and remember rules for selected apps.
// @version             1.4.4
// @author              RoccoZero
// @github              https://github.com/RoccoZero
// @include             windhawk-mod-elevated.exe
// @include             windhawk.exe
// @compilerOptions     -ldwmapi -lshell32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Remember Apps in Tray

- **Right-click × (Close)** to save a rule and send the window to the tray.
  Windhawk 2.0 adds the rule to **Settings → Application rules**. Windhawk
  1.7.3 saves it in the mod's local storage.
  It saves the executable name. For Edge and Chrome, it also adds an exact
  title expression so browser apps with different titles stay separate.
- **Right-click — (Minimize)** to send just this window to the tray. You can
  disable this shortcut in Settings if you already use another mod for it.
  Ordinary minimize keeps its standard behavior. Enable **Send to tray on
  Minimize** to send matching windows to the tray when normally minimized.
- **Left-click a window's tray icon** to hide or restore it. By default,
  **Keep tray icons visible** shows an icon for each open window that matches
  a rule, even while the window is visible. Turn this setting off to show
  icons only for windows sent to the tray.
- **Right-click a window's tray icon** for Hide or Restore, Close, or
  Forget this rule. Close asks the application to close normally, so it
  can still prompt you to save.
- Edit or remove rules in **Windhawk Settings → Application rules**. If a rule
  was saved locally because Windhawk could not write to Settings, use **Forget
  this rule** in the hidden window's tray menu.

In Windhawk Settings, **Send to tray on Close** also sends remembered windows
to the tray when you left-click their title-bar Close button. This is on by
default. Keyboard shortcuts such as Alt+F4 still close the window normally.

### Application rules

In **Settings → Application rules**, add one entry per application or title.

- **notepad++.exe** matches all eligible Notepad++ windows.
- **thunderbird.exe Write** matches Thunderbird titles containing Write, ignoring case.
- **notepad++.exe regex:^Daily Notes** matches Notepad++ titles beginning with Daily Notes.
  Regular expressions use case-sensitive ECMAScript syntax.

Use the actual Windows window title. The **Send to tray on Close** and
**Send to tray on Minimize** settings apply only to matching windows.
Caption shortcuts work on Windows 10 and 11.

The mod supports Windhawk 1.7.3 and 2.0. Windhawk 2.0 uses its elevated tool
host when available, so the shortcuts also work on elevated applications.
A regular Windhawk installation can start the
elevated host for a user who can elevate. With portable Windhawk, run Windhawk
as administrator to use that host.

Unlike the catalog's [Minimize to tray](https://windhawk.net/mods/minimize-to-tray)
mod, which is designed for one-off hiding, the main feature here is remembering
applications and handling their future minimize events. Inspired by
[Trayy](https://github.com/alirezagsm/Trayy-Windows).

Windhawk restores hidden windows when the mod is disabled normally. If the
background process is forcibly terminated, enabling the mod again can recover
windows that were hidden before it exited.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- rightClickMinimize: true
  $name: Right-click Minimize to send a window to the tray
- minimizeToTray: false
  $name: Send to tray on Minimize
  $description: Send windows that match an application rule to the tray when minimized, including with a left-click on Minimize.
- closeToTray: true
  $name: Send to tray on Close
  $description: Left-clicking the title-bar Close button hides windows that match an application rule.
- keepIconsVisible: true
  $name: Keep tray icons visible
  $description: Show an icon for each open window that matches a rule. Click its icon to hide or restore the window.
- applicationRules: [""]
  $name: Application rules
  $description: >-
    One rule per row. Enter an executable (use quotes if its name has spaces),
    optionally followed by part of the window title or regex: and an ECMAScript title
    expression. Examples: notepad++.exe, thunderbird.exe Write,
    notepad++.exe regex:^Daily Notes.
    Right-clicking Close adds a rule for that window on Windhawk 2.0.
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <iomanip>
#include <iterator>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr wchar_t kControllerClass[] = L"WindhawkRememberAppsInTray";
constexpr wchar_t kHiddenProperty[] = L"Windhawk.RememberAppsInTray.Hidden";
constexpr wchar_t kIconProperty[] = L"Windhawk.RememberAppsInTray.Icon";
constexpr wchar_t kRulesValue[] = L"Rules";
constexpr size_t kMaxRuleChars = 16000;
constexpr size_t kMaxRules = 64;
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kGestureMessage = WM_APP + 2;
constexpr UINT kSettingsMessage = WM_APP + 3;
constexpr UINT kStopMessage = WM_APP + 4;
constexpr UINT_PTR kMaintenanceTimer = 1;

bool EqualIgnoringCase(std::wstring_view left, std::wstring_view right) {
    return left.size() == right.size() &&
           (left.empty() || CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
                                                 right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL);
}

struct Rule {
    std::wstring path;
    std::wstring windowClass;
    std::wstring title;

    bool Matches(const Rule& window) const {
        return EqualIgnoringCase(path, window.path) && EqualIgnoringCase(windowClass, window.windowClass) &&
               (title.empty() || title == window.title);
    }

    bool operator==(const Rule& other) const {
        return Matches(other) && title == other.title;
    }
};

struct ApplicationRule {
    std::wstring executable;
    std::wstring title;
    std::optional<std::wregex> expression;
    std::optional<Rule> captured;
};

enum class Action : WPARAM { Hide, Remember, CloseToTray, MinimizeToTray };

struct Gesture {
    HWND hwnd = nullptr;
    DWORD thread = 0;
    LRESULT hit = HTNOWHERE;
    Action action = Action::Hide;
};

struct TrayWindow {
    HWND hwnd;
    UINT id;
    std::wstring title;
    bool observedHidden = false;
    bool restoreRequested = false;
    bool iconAdded = false;
    bool iconVisible = false;
    bool keepIconVisible = false;
};

struct RuleSettingWrite {
    size_t index;
    std::wstring text;
};

struct PendingMinimize {
    HWND hwnd;
    DWORD thread;
    ULONGLONG deadline;
};

HWND g_controller;
HANDLE g_thread;
HANDLE g_started;
HHOOK g_mouseHook;
HWINEVENTHOOK g_minimizeHook;
UINT g_taskbarCreated;
bool g_rightClickMinimize;
bool g_minimizeToTray;
bool g_closeToTray;
bool g_keepIconsVisible;
ULONGLONG g_nextIconScan;
bool g_inMenu;
bool g_stopping;
UINT g_nextIconId = 1;
Gesture g_rightGesture;
Gesture g_leftGesture;
std::vector<Rule> g_rules;
std::vector<ApplicationRule> g_applicationRules;
std::array<std::wstring, kMaxRules> g_ruleSettings;
std::optional<RuleSettingWrite> g_legacyRewrite;
std::optional<RuleSettingWrite> g_pendingRuleSetting;
HANDLE g_settingsWriter;
std::optional<Rule> g_ruleBeingWritten;
bool g_publishRules;
std::vector<TrayWindow> g_windows;
std::vector<PendingMinimize> g_pendingMinimizes;

bool IsAppWindow(HWND hwnd) {
    if (!hwnd || hwnd == g_controller || !IsWindowVisible(hwnd) ||
        GetAncestor(hwnd, GA_ROOT) != hwnd || GetWindow(hwnd, GW_OWNER)) {
        return false;
    }

    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    DWORD cloaked = 0;
    DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return (style & WS_CAPTION) == WS_CAPTION && (style & WS_SYSMENU) &&
           !(exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) && !cloaked;
}

Rule GetWindowIdentity(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return {};
    }

    wchar_t path[1024];
    DWORD length = ARRAYSIZE(path);
    BOOL found = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);

    wchar_t windowClass[256];
    if (!found || !GetClassNameW(hwnd, windowClass, ARRAYSIZE(windowClass))) {
        return {};
    }

    wchar_t title[512]{};
    GetWindowTextW(hwnd, title, ARRAYSIZE(title));
    return {std::wstring(path, length), windowClass, title};
}

std::wstring_view ExecutableName(std::wstring_view path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring_view::npos ? path : path.substr(slash + 1);
}

auto FindSavedRule(const Rule& window) {
    return std::ranges::find_if(g_rules, [&](const Rule& rule) { return rule.Matches(window); });
}

bool MatchesApplicationRule(const ApplicationRule& rule, const Rule& window) {
    if (rule.captured) {
        return rule.captured->Matches(window);
    }

    if (!EqualIgnoringCase(rule.executable, ExecutableName(window.path))) {
        return false;
    }

    if (rule.expression) {
        try {
            return std::regex_search(window.title, *rule.expression);
        } catch (const std::regex_error&) {
            return false;
        }
    }

    if (rule.title.empty()) {
        return true;
    }

    return std::ranges::search(window.title, rule.title, [](wchar_t left, wchar_t right) {
        return EqualIgnoringCase({&left, 1}, {&right, 1});
    }).begin() != window.title.end();
}

bool HasRules() {
    return !g_rules.empty() || !g_applicationRules.empty();
}

bool IsRemembered(HWND hwnd) {
    if (!HasRules()) {
        return false;
    }

    Rule window = GetWindowIdentity(hwnd);
    return FindSavedRule(window) != g_rules.end() ||
           std::ranges::any_of(g_applicationRules, [&](const ApplicationRule& rule) { return MatchesApplicationRule(rule, window); });
}

std::wstring_view TrimRule(std::wstring_view text) {
    size_t start = text.find_first_not_of(L" \t");
    if (start == std::wstring_view::npos) {
        return {};
    }

    return text.substr(start, text.find_last_not_of(L" \t") - start + 1);
}

std::wstring FormatApplicationRule(const Rule& rule) {
    std::wstring_view executable = ExecutableName(rule.path);
    std::wstring text(executable);
    if (executable.find_first_of(L" \t") != std::wstring_view::npos) {
        text = L'"' + text + L'"';
    }
    if (rule.title.empty()) {
        return text;
    }

    text += L" regex:^";
    constexpr std::wstring_view operators = LR"(\.^$|()[]{}*+?)";
    constexpr wchar_t hex[] = L"0123456789abcdef";
    for (wchar_t character : rule.title) {
        if (character < L' ' || character == 0x7F) {
            text += {L'\\', L'x', hex[character >> 4], hex[character & 0xF]};
        } else {
            if (operators.find(character) != std::wstring_view::npos) {
                text += L'\\';
            }
            text += character;
        }
    }

    text += L'$';
    return text;
}

std::wstring DecodeTitle(std::wstring_view encoded);

void LoadApplicationRules() {
    g_applicationRules.clear();
    g_legacyRewrite.reset();
    for (int i = 0; i < static_cast<int>(kMaxRules); ++i) {
        PCWSTR setting = Wh_GetStringSetting(L"applicationRules[%d]", i);
        std::wstring text(TrimRule(setting));
        Wh_FreeStringSetting(setting);

        g_ruleSettings[i] = text;
        if (text.empty()) {
            continue;
        }

        if (text.starts_with(L"window: ")) {
            std::wistringstream fields(text.substr(8));
            Rule captured;
            if (!(fields >> std::quoted(captured.path) >> std::quoted(captured.windowClass) >> std::quoted(captured.title)) ||
                captured.path.empty() || captured.windowClass.empty() || !(fields >> std::ws).eof()) {
                Wh_Log(L"Invalid captured window rule %d", i + 1);
                continue;
            }

            captured.title = DecodeTitle(captured.title);
            if (!g_legacyRewrite) {
                g_legacyRewrite = RuleSettingWrite{static_cast<size_t>(i), FormatApplicationRule(captured)};
            }
            g_applicationRules.push_back({.captured = std::move(captured)});
            continue;
        }

        std::wstring_view row(text);
        size_t delimiter = row.find_first_of(L" \t");
        if (row.starts_with(L'"')) {
            row.remove_prefix(1);
            delimiter = row.find(L'"');
            if (delimiter == std::wstring_view::npos || (delimiter + 1 < row.size() && row[delimiter + 1] != L' ' &&
                                                          row[delimiter + 1] != L'\t')) {
                Wh_Log(L"Invalid executable name in application rule %d", i + 1);
                continue;
            }
        }

        ApplicationRule rule{.executable = std::wstring(row.substr(0, delimiter))};
        if (delimiter != std::wstring_view::npos) {
            std::wstring_view title = TrimRule(row.substr(delimiter + 1));
            if (title.starts_with(L"regex:")) {
                title.remove_prefix(6);
                if (title.empty() || title.size() > 2048) {
                    Wh_Log(L"Invalid title expression in application rule %d", i + 1);
                    continue;
                }

                try {
                    rule.expression.emplace(title.begin(), title.end(), std::regex::ECMAScript | std::regex::optimize);
                } catch (const std::regex_error&) {
                    Wh_Log(L"Invalid title expression in application rule %d", i + 1);
                    continue;
                }
            } else {
                rule.title = title;
            }
        }

        g_applicationRules.push_back(std::move(rule));
    }
}

std::wstring EncodeTitle(std::wstring_view title) {
    constexpr wchar_t hex[] = L"0123456789abcdef";
    std::wstring encoded;
    for (wchar_t character : title) {
        unsigned int value = character;
        if (character == L'%' || character == L'|' || character == L'>' || character < L' ') {
            encoded += {L'%', hex[value >> 4], hex[value & 0xF]};
        } else {
            encoded += character;
        }
    }

    return encoded;
}

std::wstring DecodeTitle(std::wstring_view encoded) {
    constexpr std::wstring_view hex = L"0123456789abcdef";
    std::wstring title;
    for (size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == L'%' && i + 2 < encoded.size()) {
            size_t high = hex.find(encoded[i + 1]);
            size_t low = hex.find(encoded[i + 2]);
            if (high < 16 && low < 16) {
                title += static_cast<wchar_t>(high * 16 + low);
                i += 2;
                continue;
            }
        }

        title += encoded[i];
    }

    return title;
}

void LoadRules() {
    std::array<wchar_t, kMaxRuleChars + 1> buffer{};
    size_t length = Wh_GetStringValue(kRulesValue, buffer.data(), buffer.size());
    std::wstring_view rules(buffer.data(), length);
    while (!rules.empty() && g_rules.size() < kMaxRules) {
        size_t end = rules.find(L'>');
        std::wstring_view line = rules.substr(0, end);
        size_t separator = line.find(L'|');
        if (separator != 0 && separator != std::wstring_view::npos && separator + 1 < line.size()) {
            auto classAndTitle = line.substr(separator + 1);
            size_t titleSeparator = classAndTitle.find(L'|');
            Rule rule{std::wstring(line.substr(0, separator)), std::wstring(classAndTitle.substr(0, titleSeparator))};
            if (titleSeparator != std::wstring_view::npos) {
                rule.title = DecodeTitle(classAndTitle.substr(titleSeparator + 1));
            }

            if (std::ranges::find(g_rules, rule) == g_rules.end()) {
                g_rules.push_back(std::move(rule));
            }
        }

        rules.remove_prefix(end == std::wstring_view::npos ? rules.size() : end + 1);
    }
}

bool SaveRules(std::vector<Rule> rules) {
    std::wstring value;
    for (const Rule& rule : rules) {
        value += rule.path + L'|' + rule.windowClass;
        if (!rule.title.empty()) {
            value += L'|' + EncodeTitle(rule.title);
        }

        value += L'>';
    }

    if (rules.size() > kMaxRules || value.size() > kMaxRuleChars ||
        !Wh_SetStringValue(kRulesValue, value.c_str())) {
        Wh_Log(L"Could not save tray rules");
        return false;
    }

    g_rules = std::move(rules);
    g_nextIconScan = 0;
    return true;
}

bool RuleIsInSettings(const Rule& rule) {
    return std::ranges::find(g_ruleSettings, FormatApplicationRule(rule)) != g_ruleSettings.end() ||
           std::ranges::any_of(g_applicationRules, [&](const ApplicationRule& application) {
               return application.captured && *application.captured == rule;
           });
}

// Quote one argument for Windows command-line parsing. The window title is
// data even when it contains quotes, backslashes, or command-line switches.
std::wstring QuoteArgument(std::wstring_view argument) {
    std::wstring result = L"\"";
    size_t backslashes = 0;
    for (wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }

        result.append(character == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        result += character;
        backslashes = 0;
    }

    result.append(backslashes * 2, L'\\');
    result += L'"';
    return result;
}

HANDLE StartSettingsWriter(const RuleSettingWrite& rule) {
    wchar_t path[MAX_PATH];
    DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length == ARRAYSIZE(path)) {
        return nullptr;
    }

    std::wstring cli(path, length);
    size_t slash = cli.find_last_of(L'\\');
    if (slash == std::wstring::npos) {
        return nullptr;
    }

    cli.replace(slash + 1, std::wstring::npos, L"windhawk-cli.exe");
    if (GetFileAttributesW(cli.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return nullptr;
    }

    std::wstring setting = L"applicationRules[" + std::to_wstring(rule.index) + L"]=" + rule.text;
    std::wstring command = QuoteArgument(cli) + L" mod settings set --quiet " + QuoteArgument(WH_MOD_ID) + L' ' +
                           QuoteArgument(setting);
    STARTUPINFOW startup{.cb = sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(cli.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process)) {
        Wh_Log(L"Could not start Windhawk settings writer");
        return nullptr;
    }

    CloseHandle(process.hThread);
    return process.hProcess;
}

void PublishRules() {
    if (g_settingsWriter) {
        if (WaitForSingleObject(g_settingsWriter, 0) == WAIT_TIMEOUT) {
            return;
        }

        DWORD code = 1;
        GetExitCodeProcess(g_settingsWriter, &code);
        CloseHandle(std::exchange(g_settingsWriter, nullptr));
        if (code != 0) {
            g_publishRules = false;
            g_ruleBeingWritten.reset();
            g_pendingRuleSetting.reset();
            Wh_Log(L"Windhawk could not write the captured rule to Settings (exit code %lu)", code);
            return;
        }
    }

    g_ruleBeingWritten.reset();
    auto written = std::exchange(g_pendingRuleSetting, std::nullopt);
    if (!std::exchange(g_publishRules, false)) {
        return;
    }

    // Keep a locally captured rule until the same row appears in Settings.
    LoadApplicationRules();
    if (written && g_ruleSettings[written->index] != written->text) {
        Wh_Log(L"The saved rule is not visible in Windhawk Settings yet");
        return;
    }

    auto pending = g_rules;
    std::erase_if(pending, RuleIsInSettings);
    if (pending.size() != g_rules.size() && !SaveRules(std::move(pending))) {
        return;
    }

    std::optional<RuleSettingWrite> next;
    bool publishesLocalRule = false;
    if (g_legacyRewrite) {
        next = g_legacyRewrite;
    } else if (!g_rules.empty()) {
        auto free = std::ranges::find_if(g_ruleSettings, [](const auto& row) { return row.empty(); });
        if (free != g_ruleSettings.end()) {
            next = RuleSettingWrite{static_cast<size_t>(free - g_ruleSettings.begin()), FormatApplicationRule(g_rules.front())};
            publishesLocalRule = true;
        }
    }

    if (next) {
        g_settingsWriter = StartSettingsWriter(*next);
        if (g_settingsWriter) {
            g_pendingRuleSetting = std::move(next);
            if (publishesLocalRule) {
                g_ruleBeingWritten = g_rules.front();
            }
            g_publishRules = true;
        }
    }
}

HICON CopyAppIcon(HWND hwnd) {
    DWORD_PTR result = 0;
    SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, &result);
    HICON icon = reinterpret_cast<HICON>(result ? result : GetClassLongPtrW(hwnd, GCLP_HICONSM));
    HICON copy = icon ? CopyIcon(icon) : nullptr;
    return copy ? copy : CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
}

bool AddIcon(UINT id, PCWSTR title, HWND app) {
    HICON icon = CopyAppIcon(app);
    if (!icon) {
        return false;
    }

    NOTIFYICONDATAW data{.cbSize = sizeof(data), .hWnd = g_controller, .uID = id,
                        .uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP,
                        .uCallbackMessage = kTrayMessage, .hIcon = icon};
    wcsncpy_s(data.szTip, title, _TRUNCATE);
    bool added = Shell_NotifyIconW(NIM_ADD, &data);
    DestroyIcon(icon);

    if (added) {
        data.uVersion = NOTIFYICON_VERSION_4;
        if (!Shell_NotifyIconW(NIM_SETVERSION, &data)) {
            Shell_NotifyIconW(NIM_DELETE, &data);
            return false;
        }
    }

    return added;
}

void DeleteIcon(UINT id) {
    NOTIFYICONDATAW data{.cbSize = sizeof(data), .hWnd = g_controller, .uID = id};
    Shell_NotifyIconW(NIM_DELETE, &data);
}

bool SetIconVisible(TrayWindow& window, bool visible) {
    if (window.iconAdded && window.iconVisible == visible) {
        return true;
    }

    if (window.iconAdded) {
        NOTIFYICONDATAW data{.cbSize = sizeof(data), .hWnd = g_controller, .uID = window.id,
                            .uFlags = NIF_STATE, .dwState = visible ? DWORD{0} : DWORD{NIS_HIDDEN},
                            .dwStateMask = NIS_HIDDEN};
        if (visible) {
            data.uFlags |= NIF_TIP | NIF_SHOWTIP;
            wcsncpy_s(data.szTip, window.title.c_str(), _TRUNCATE);
        }

        if (Shell_NotifyIconW(NIM_MODIFY, &data)) {
            window.iconVisible = visible;
            return true;
        }

        DeleteIcon(window.id);
        window.iconAdded = false;
        window.iconVisible = false;
    }

    if (!visible) {
        return true;
    }

    window.iconAdded = AddIcon(window.id, window.title.c_str(), window.hwnd);
    window.iconVisible = window.iconAdded;
    return window.iconAdded;
}

bool HasIconReservation(const TrayWindow& window) {
    return GetPropW(window.hwnd, kIconProperty) == reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(window.id));
}

bool IsTracked(HWND hwnd) {
    return GetPropW(hwnd, kHiddenProperty) != nullptr;
}

bool RestoreWindow(HWND hwnd) {
    return IsTracked(hwnd) && ShowWindowAsync(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
}

void RefreshIconTitle(TrayWindow& window) {
    wchar_t title[256]{};
    if (!GetWindowTextW(window.hwnd, title, ARRAYSIZE(title))) {
        wcscpy_s(title, L"Application window");
    }

    if (window.title == title) {
        return;
    }

    window.title = title;
    if (window.iconVisible) {
        NOTIFYICONDATAW data{.cbSize = sizeof(data), .hWnd = g_controller, .uID = window.id, .uFlags = NIF_TIP | NIF_SHOWTIP};
        wcsncpy_s(data.szTip, title, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }
}

TrayWindow* ReserveIcon(HWND hwnd) {
    auto window = std::ranges::find_if(g_windows, [hwnd](const TrayWindow& item) {
        return item.hwnd == hwnd && HasIconReservation(item);
    });
    if (window != g_windows.end()) {
        return &*window;
    }

    if (g_windows.size() >= 0xFFFF) {
        return nullptr;
    }

    UINT id;
    do {
        id = g_nextIconId++;
        if (g_nextIconId > 0xFFFF) {
            g_nextIconId = 1;
        }
    } while (std::ranges::find(g_windows, id, &TrayWindow::id) != g_windows.end());

    if (!SetPropW(hwnd, kIconProperty, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(id)))) {
        return nullptr;
    }

    g_windows.push_back({hwnd, id});
    RefreshIconTitle(g_windows.back());
    return &g_windows.back();
}

bool IsHiddenOrHiding(const TrayWindow& window) {
    return IsTracked(window.hwnd) &&
           (!IsWindowVisible(window.hwnd) || IsIconic(window.hwnd) || (!window.observedHidden && !window.restoreRequested));
}

bool HideWindow(HWND hwnd) {
    if (!IsAppWindow(hwnd)) {
        return false;
    }

    TrayWindow* window = ReserveIcon(hwnd);
    if (!window || (IsTracked(hwnd) && !window->observedHidden && !window->restoreRequested)) {
        return false;
    }

    RefreshIconTitle(*window);
    if (!SetIconVisible(*window, true)) {
        return false;
    }

    if (!SetPropW(hwnd, kHiddenProperty, reinterpret_cast<HANDLE>(1)) || !ShowWindowAsync(hwnd, SW_HIDE)) {
        RemovePropW(hwnd, kHiddenProperty);
        SetIconVisible(*window, window->keepIconVisible);
        return false;
    }

    window->observedHidden = false;
    window->restoreRequested = false;
    return true;
}

void ForgetRule(Rule rule) {
    if (g_ruleBeingWritten == rule) {
        return;
    }

    auto rules = g_rules;
    if (!std::erase(rules, rule) || !SaveRules(std::move(rules))) {
        return;
    }

    for (auto& window : g_windows) {
        if (IsTracked(window.hwnd) && rule.Matches(GetWindowIdentity(window.hwnd))) {
            window.restoreRequested = RestoreWindow(window.hwnd);
        }
    }

}

void HandleGesture(HWND hwnd, Action action) {
    if (!IsAppWindow(hwnd)) {
        return;
    }

    if (action == Action::Remember) {
        Rule rule = GetWindowIdentity(hwnd);
        if (rule.path.empty() || rule.windowClass.find_first_of(L"\r\n|>") != std::wstring::npos) {
            return;
        }

        std::wstring_view executable = ExecutableName(rule.path);
        if (!EqualIgnoringCase(executable, L"msedge.exe") && !EqualIgnoringCase(executable, L"chrome.exe")) {
            rule.title.clear();
        }

        if (std::ranges::find(g_rules, rule) == g_rules.end() && !RuleIsInSettings(rule)) {
            auto rules = g_rules;
            rules.push_back(std::move(rule));
            if (!SaveRules(std::move(rules))) {
                return;
            }

            g_publishRules = true;
        }
    }

    if (action == Action::MinimizeToTray) {
        if ((!g_minimizeToTray || !IsRemembered(hwnd) || !HideWindow(hwnd)) && !IsTracked(hwnd)) {
            ShowWindowAsync(hwnd, SW_MINIMIZE);
        }
        return;
    }

    if (action != Action::CloseToTray || (g_closeToTray && IsRemembered(hwnd))) {
        HideWindow(hwnd);
    }
}

bool IsNearCaptionButtons(HWND hwnd, POINT point) {
    RECT window{};
    if (!GetWindowRect(hwnd, &window) || !PtInRect(&window, point)) {
        return false;
    }

    point.x -= window.left;
    point.y -= window.top;
    RECT buttons{};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons))) &&
        PtInRect(&buttons, point)) {
        return true;
    }

    // The DWM button bounds can lag behind the window after a maximize/restore
    // transition. Let the window hit-test points in the native caption area.
    UINT dpi = GetDpiForWindow(hwnd);
    int frame = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    int height = GetSystemMetricsForDpi(SM_CYCAPTION, dpi) + frame;
    bool mirrored = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    LONG distanceFromEdge = mirrored ? point.x : window.right - window.left - 1 - point.x;
    return point.y < height && distanceFromEdge < MulDiv(180, dpi, 96);
}

bool ReadTitleBar(HWND hwnd, TITLEBARINFOEX& titlebar) {
    titlebar.cbSize = sizeof(titlebar);
    return SendMessageTimeoutW(hwnd, WM_GETTITLEBARINFOEX, 0, reinterpret_cast<LPARAM>(&titlebar),
                               SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 80, nullptr);
}

bool IsOverTitleBarButton(const TITLEBARINFOEX& titlebar, size_t button, POINT point) {
    constexpr DWORD unavailable = STATE_SYSTEM_UNAVAILABLE | STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN;
    return !(titlebar.rgstate[button] & unavailable) && PtInRect(&titlebar.rgrect[button], point);
}

LRESULT CaptionHit(HWND hwnd, POINT point) {
    constexpr size_t minimize = 2;
    constexpr size_t maximize = 3;
    constexpr size_t close = 5;
    wchar_t windowClass[16];
    if (GetClassNameW(hwnd, windowClass, ARRAYSIZE(windowClass)) && wcscmp(windowClass, L"Notepad++") == 0) {
        TITLEBARINFOEX titlebar{};
        if (ReadTitleBar(hwnd, titlebar) && !IsRectEmpty(&titlebar.rgrect[minimize]) &&
            !IsRectEmpty(&titlebar.rgrect[maximize]) && !IsRectEmpty(&titlebar.rgrect[close])) {
            // Cross-process WM_NCHITTEST can disagree with the individual
            // caption button rectangles on Notepad++ at non-default DPI.
            if (IsOverTitleBarButton(titlebar, minimize, point)) {
                return HTMINBUTTON;
            }
            if (IsOverTitleBarButton(titlebar, maximize, point)) {
                return HTMAXBUTTON;
            }
            return IsOverTitleBarButton(titlebar, close, point) ? HTCLOSE : HTNOWHERE;
        }
    }
    LPARAM coordinates = MAKELPARAM(point.x, point.y);
    DWORD_PTR hit = HTNOWHERE;
    if (SendMessageTimeoutW(hwnd, WM_NCHITTEST, 0, coordinates,
                            SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 80, &hit)) {
        return hit;
    }

    TITLEBARINFOEX titlebar{};
    if (ReadTitleBar(hwnd, titlebar) && !IsRectEmpty(&titlebar.rgrect[close])) {
        return IsOverTitleBarButton(titlebar, close, point) ? HTCLOSE : HTNOWHERE;
    }

    RECT window{};
    RECT buttons{};
    if (!GetWindowRect(hwnd, &window) ||
        FAILED(DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons)))) {
        return HTNOWHERE;
    }

    point.x -= window.left;
    point.y -= window.top;
    if (!PtInRect(&buttons, point)) {
        return HTNOWHERE;
    }

    // Stay inside the Close end of the native DWM button row when the
    // application's UI thread cannot answer either hit-test message.
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    int buttonCount = (style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) ? 3 : (exStyle & WS_EX_CONTEXTHELP) ? 2 : 1;
    LONG closeWidth = (buttons.right - buttons.left) / buttonCount;
    LONG offset = (exStyle & WS_EX_LAYOUTRTL) ? point.x - buttons.left : buttons.right - 1 - point.x;
    return offset < closeWidth ? HTCLOSE : HTNOWHERE;
}

LRESULT CALLBACK MouseHook(int code, WPARAM message, LPARAM data) {
    if (code != HC_ACTION || g_stopping ||
        (message != WM_RBUTTONDOWN && message != WM_RBUTTONUP &&
         message != WM_LBUTTONDOWN && message != WM_LBUTTONUP)) {
        return CallNextHookEx(nullptr, code, message, data);
    }

    bool right = message == WM_RBUTTONDOWN || message == WM_RBUTTONUP;
    Gesture& gesture = right ? g_rightGesture : g_leftGesture;
    POINT point = reinterpret_cast<const MSLLHOOKSTRUCT*>(data)->pt;
    if (message == WM_RBUTTONUP || message == WM_LBUTTONUP) {
        Gesture pressed = std::exchange(gesture, {});
        if (pressed.hwnd) {
            if (!g_inMenu && GetAncestor(WindowFromPoint(point), GA_ROOT) == pressed.hwnd &&
                GetWindowThreadProcessId(pressed.hwnd, nullptr) == pressed.thread &&
                IsNearCaptionButtons(pressed.hwnd, point) && CaptionHit(pressed.hwnd, point) == pressed.hit) {
                PostMessageW(g_controller, kGestureMessage, static_cast<WPARAM>(pressed.action),
                             reinterpret_cast<LPARAM>(pressed.hwnd));
            }

            return 1;
        }
    } else if (!g_inMenu && (right || ((g_minimizeToTray || g_closeToTray) && HasRules()))) {
        HWND hwnd = GetAncestor(WindowFromPoint(point), GA_ROOT);
        if (hwnd && IsNearCaptionButtons(hwnd, point) && IsAppWindow(hwnd)) {
            LRESULT hit = CaptionHit(hwnd, point);
            if (right && (hit == HTCLOSE || (hit == HTMINBUTTON && g_rightClickMinimize))) {
                Action action = hit == HTCLOSE ? Action::Remember : Action::Hide;
                gesture = {hwnd, GetWindowThreadProcessId(hwnd, nullptr), hit, action};
                return 1;
            }

            if (!right && ((hit == HTMINBUTTON && g_minimizeToTray) || (hit == HTCLOSE && g_closeToTray)) && IsRemembered(hwnd)) {
                Action action = hit == HTMINBUTTON ? Action::MinimizeToTray : Action::CloseToTray;
                gesture = {hwnd, GetWindowThreadProcessId(hwnd, nullptr), hit, action};
                return 1;
            }
        }
    }

    return CallNextHookEx(nullptr, code, message, data);
}

void CALLBACK OnMinimize(HWINEVENTHOOK, DWORD, HWND hwnd, LONG object, LONG child, DWORD, DWORD) {
    if (g_minimizeToTray && object == OBJID_WINDOW && child == CHILDID_SELF && !g_stopping &&
        IsAppWindow(hwnd) && !IsTracked(hwnd) && IsRemembered(hwnd) &&
        std::ranges::find(g_pendingMinimizes, hwnd, &PendingMinimize::hwnd) == g_pendingMinimizes.end()) {
        g_pendingMinimizes.push_back({hwnd, GetWindowThreadProcessId(hwnd, nullptr), GetTickCount64() + 1000});
    }
}

BOOL CALLBACK MarkMatchingWindow(HWND hwnd, LPARAM) {
    if ((IsTracked(hwnd) || IsAppWindow(hwnd)) && IsRemembered(hwnd)) {
        if (TrayWindow* window = ReserveIcon(hwnd)) {
            window->keepIconVisible = true;
            RefreshIconTitle(*window);
        }
    }

    return TRUE;
}

void RefreshPersistentIcons() {
    for (auto& window : g_windows) {
        window.keepIconVisible = false;
    }

    if (g_keepIconsVisible && HasRules()) {
        EnumWindows(MarkMatchingWindow, 0);
    }
}

void MaintainWindows() {
    PublishRules();
    ULONGLONG now = GetTickCount64();
    if (now >= g_nextIconScan) {
        RefreshPersistentIcons();
        g_nextIconScan = now + 1000;
    }

    std::erase_if(g_pendingMinimizes, [now](const PendingMinimize& pending) {
        if (pending.deadline < now || GetWindowThreadProcessId(pending.hwnd, nullptr) != pending.thread) {
            return true;
        }

        if (!IsIconic(pending.hwnd)) {
            return false;
        }

        if (IsRemembered(pending.hwnd)) {
            HideWindow(pending.hwnd);
        }

        return true;
    });

    std::erase_if(g_windows, [](TrayWindow& window) {
        if (!HasIconReservation(window)) {
            if (window.iconAdded) {
                DeleteIcon(window.id);
            }

            return true;
        }

        if (IsTracked(window.hwnd)) {
            window.observedHidden |= !IsWindowVisible(window.hwnd);
            if (IsHiddenOrHiding(window)) {
                SetIconVisible(window, true);
                return false;
            }

            RemovePropW(window.hwnd, kHiddenProperty);
        }

        // Keep the same notification-area entry between hide/restore cycles.
        SetIconVisible(window, window.keepIconVisible);
        return false;
    });
}


UINT ShowMenu(HMENU menu, POINT point) {
    if (point.x == -1 && point.y == -1) {
        GetCursorPos(&point);
    }

    SetForegroundWindow(g_controller);
    g_inMenu = true;
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                  point.x, point.y, 0, g_controller, nullptr);
    g_inMenu = false;
    PostMessageW(g_controller, WM_NULL, 0, 0);
    DestroyMenu(menu);
    return g_stopping ? 0 : command;
}

void OnTrayIcon(UINT id, UINT event, POINT point) {
    bool select = event == WM_LBUTTONUP || event == NIN_KEYSELECT;
    if ((event != WM_CONTEXTMENU && !select) || g_inMenu) {
        return;
    }

    if (event == WM_CONTEXTMENU) {
        NOTIFYICONIDENTIFIER icon{.cbSize = sizeof(icon), .hWnd = g_controller, .uID = id};
        RECT bounds{};
        if (SUCCEEDED(Shell_NotifyIconGetRect(&icon, &bounds))) {
            point = {bounds.left, bounds.top};
        } else {
            GetCursorPos(&point);
        }
    }

    auto item = std::ranges::find(g_windows, id, &TrayWindow::id);
    if (item == g_windows.end() || !item->iconVisible || !HasIconReservation(*item)) {
        return;
    }

    HWND hwnd = item->hwnd;
    UINT command = IsHiddenOrHiding(*item) ? 1 : 4;
    if (!select) {
        HMENU menu = CreatePopupMenu();
        if (!menu) {
            return;
        }

        AppendMenuW(menu, MF_STRING, command, command == 1 ? L"Restore" : L"Hide");
        AppendMenuW(menu, MF_STRING, 2, L"Close");
        if (FindSavedRule(GetWindowIdentity(hwnd)) != g_rules.end()) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 3, L"Forget this rule");
        }

        command = ShowMenu(menu, point);
    }

    item = std::ranges::find(g_windows, id, &TrayWindow::id);
    if (item == g_windows.end() || item->hwnd != hwnd || !item->iconVisible || !HasIconReservation(*item)) {
        return;
    }

    switch (command) {
        case 1:
            if (IsHiddenOrHiding(*item)) {
                item->restoreRequested = RestoreWindow(hwnd);
                if (item->restoreRequested) {
                    SetForegroundWindow(hwnd);
                }
            }
            break;
        case 2:
            // Restore first so a save prompt is usable if the app cancels closing.
            if (!IsTracked(hwnd) || (item->restoreRequested = RestoreWindow(hwnd))) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            break;
        case 3: {
            auto rule = FindSavedRule(GetWindowIdentity(hwnd));
            if (rule != g_rules.end()) {
                ForgetRule(*rule);
            }

            break;
        }
        case 4:
            if (g_keepIconsVisible && !IsHiddenOrHiding(*item) && IsRemembered(hwnd)) {
                HideWindow(hwnd);
            }
            break;
    }
}

LRESULT CALLBACK ControllerProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (g_taskbarCreated && message == g_taskbarCreated) {
        for (auto& window : g_windows) {
            window.iconAdded = false;
            window.iconVisible = false;
        }

        MaintainWindows();
        return 0;
    }

    switch (message) {
        case kTrayMessage:
            OnTrayIcon(HIWORD(lParam), LOWORD(lParam), {GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)});
            return 0;
        case kGestureMessage:
            if (!g_stopping) {
                HandleGesture(reinterpret_cast<HWND>(lParam), static_cast<Action>(wParam));
            }
            return 0;
        case kSettingsMessage:
            g_rightClickMinimize = Wh_GetIntSetting(L"rightClickMinimize");
            g_minimizeToTray = Wh_GetIntSetting(L"minimizeToTray");
            if (!g_minimizeToTray) {
                g_pendingMinimizes.clear();
            }

            g_closeToTray = Wh_GetIntSetting(L"closeToTray");
            g_keepIconsVisible = Wh_GetIntSetting(L"keepIconsVisible");
            LoadApplicationRules();
            g_publishRules |= g_legacyRewrite.has_value();
            g_nextIconScan = 0;
            return 0;
        case kStopMessage:
            g_stopping = true;
            if (g_inMenu) {
                EndMenu();
            }
            PostQuitMessage(0);
            return 0;
        case WM_TIMER:
            if (wParam == kMaintenanceTimer && !g_stopping) {
                MaintainWindows();
            }
            return 0;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

BOOL CALLBACK RecoverWindow(HWND hwnd, LPARAM) {
    if (RestoreWindow(hwnd)) {
        RemovePropW(hwnd, kHiddenProperty);
    }

    return TRUE;
}

DWORD WINAPI ControllerThread(void*) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW windowClass{.lpfnWndProc = ControllerProc, .hInstance = instance, .lpszClassName = kControllerClass};
    if (!RegisterClassW(&windowClass)) {
        SetEvent(g_started);
        return 1;
    }

    // A hidden top-level window receives the TaskbarCreated broadcast.
    g_controller = CreateWindowExW(WS_EX_TOOLWINDOW, kControllerClass, L"Remember Apps in Tray",
                                   WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    // Explorer may be at a lower integrity level than the tool host.
    if (g_controller && g_taskbarCreated &&
        ChangeWindowMessageFilterEx(g_controller, kTrayMessage, MSGFLT_ALLOW, nullptr) &&
        ChangeWindowMessageFilterEx(g_controller, g_taskbarCreated, MSGFLT_ALLOW, nullptr)) {
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHook, instance, 0);
        g_minimizeHook = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART,
                                       nullptr, OnMinimize, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }

    if (g_mouseHook && g_minimizeHook && SetTimer(g_controller, kMaintenanceTimer, 150, nullptr)) {
        SendMessageW(g_controller, kSettingsMessage, 0, 0);
        LoadRules();
        g_publishRules = !g_rules.empty() || g_legacyRewrite.has_value();
        EnumWindows(RecoverWindow, 0);

        SetEvent(g_started);
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            DispatchMessageW(&message);
        }
    } else {
        Wh_Log(L"Could not start the tray controller");
        if (g_controller) {
            DestroyWindow(std::exchange(g_controller, nullptr));
        }

        SetEvent(g_started);
    }

    if (g_settingsWriter) {
        CloseHandle(std::exchange(g_settingsWriter, nullptr));
    }

    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
    }

    if (g_minimizeHook) {
        UnhookWinEvent(g_minimizeHook);
    }

    if (g_controller) {
        for (const auto& window : g_windows) {
            if (HasIconReservation(window)) {
                if (RestoreWindow(window.hwnd)) {
                    RemovePropW(window.hwnd, kHiddenProperty);
                }

                RemovePropW(window.hwnd, kIconProperty);
            }

            if (window.iconAdded) {
                DeleteIcon(window.id);
            }
        }

        DestroyWindow(g_controller);
    }

    UnregisterClassW(kControllerClass, instance);
    return 0;
}

}  // namespace

BOOL WhTool_ModInit() {
    g_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_started) {
        return FALSE;
    }

    g_thread = CreateThread(nullptr, 0, ControllerThread, nullptr, 0, nullptr);
    if (g_thread) {
        WaitForSingleObject(g_started, INFINITE);
    }

    CloseHandle(g_started);
    return g_thread && g_controller;
}

void WhTool_ModSettingsChanged() {
    PostMessageW(g_controller, kSettingsMessage, 0, 0);
}

void WhTool_ModUninit() {
    PostMessageW(g_controller, kStopMessage, 0, 0);
    WaitForSingleObject(g_thread, INFINITE);
    CloseHandle(g_thread);
}

#if __has_include(<windhawk_tool_mod.h>)
#include <windhawk_tool_mod.h>
#else
////////////////////////////////////////////////////////////////////////////////
// Windhawk tool mod implementation for mods which don't need to inject to other
// processes or hook other functions. Context:
// https://github.com/ramensoftware/windhawk/wiki/Mods-as-tools:-Running-mods-in-a-dedicated-process
//
// The mod will load and run in a dedicated windhawk.exe process.
//
// Paste the code below as part of the mod code, and use these callbacks:
// * WhTool_ModInit
// * WhTool_ModSettingsChanged
// * WhTool_ModUninit
//
// Currently, other callbacks are not supported.

bool g_isToolModProcessLauncher;
HANDLE g_toolModProcessMutex;

void WINAPI EntryPoint_Hook() {
    Wh_Log(L">");
    ExitThread(0);
}

BOOL Wh_ModInit() {
    DWORD sessionId;
    if (ProcessIdToSessionId(GetCurrentProcessId(), &sessionId) &&
        sessionId == 0) {
        return FALSE;
    }

    bool isExcluded = false;
    bool isToolModProcess = false;
    bool isCurrentToolModProcess = false;
    int argc;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLine(), &argc);
    if (!argv) {
        Wh_Log(L"CommandLineToArgvW failed");
        return FALSE;
    }

    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"-service") == 0 ||
            wcscmp(argv[i], L"-service-start") == 0 ||
            wcscmp(argv[i], L"-service-stop") == 0) {
            isExcluded = true;
            break;
        }
    }

    for (int i = 1; i < argc - 1; i++) {
        if (wcscmp(argv[i], L"-tool-mod") == 0) {
            isToolModProcess = true;
            if (wcscmp(argv[i + 1], WH_MOD_ID) == 0) {
                isCurrentToolModProcess = true;
            }
            break;
        }
    }

    LocalFree(argv);

    if (isExcluded) {
        return FALSE;
    }

    if (isCurrentToolModProcess) {
        g_toolModProcessMutex =
            CreateMutex(nullptr, TRUE, L"windhawk-tool-mod_" WH_MOD_ID);
        if (!g_toolModProcessMutex) {
            Wh_Log(L"CreateMutex failed");
            ExitProcess(1);
        }

        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            Wh_Log(L"Tool mod already running (%s)", WH_MOD_ID);
            ExitProcess(1);
        }

        if (!WhTool_ModInit()) {
            ExitProcess(1);
        }

        IMAGE_DOS_HEADER* dosHeader =
            (IMAGE_DOS_HEADER*)GetModuleHandle(nullptr);
        IMAGE_NT_HEADERS* ntHeaders =
            (IMAGE_NT_HEADERS*)((BYTE*)dosHeader + dosHeader->e_lfanew);

        DWORD entryPointRVA = ntHeaders->OptionalHeader.AddressOfEntryPoint;
        void* entryPoint = (BYTE*)dosHeader + entryPointRVA;

        Wh_SetFunctionHook(entryPoint, (void*)EntryPoint_Hook, nullptr);
        return TRUE;
    }

    if (isToolModProcess) {
        return FALSE;
    }

    g_isToolModProcessLauncher = true;
    return TRUE;
}

void Wh_ModAfterInit() {
    if (!g_isToolModProcessLauncher) {
        return;
    }

    WCHAR currentProcessPath[MAX_PATH];
    switch (GetModuleFileName(nullptr, currentProcessPath,
                              ARRAYSIZE(currentProcessPath))) {
        case 0:
        case ARRAYSIZE(currentProcessPath):
            Wh_Log(L"GetModuleFileName failed");
            return;
    }

    WCHAR
    commandLine[MAX_PATH + 2 +
                (sizeof(L" -tool-mod \"" WH_MOD_ID "\"") / sizeof(WCHAR)) - 1];
    swprintf_s(commandLine, L"\"%s\" -tool-mod \"%s\"", currentProcessPath,
               WH_MOD_ID);

    HMODULE kernelModule = GetModuleHandle(L"kernelbase.dll");
    if (!kernelModule) {
        kernelModule = GetModuleHandle(L"kernel32.dll");
        if (!kernelModule) {
            Wh_Log(L"No kernelbase.dll/kernel32.dll");
            return;
        }
    }

    using CreateProcessInternalW_t = BOOL(WINAPI*)(
        HANDLE hUserToken, LPCWSTR lpApplicationName, LPWSTR lpCommandLine,
        LPSECURITY_ATTRIBUTES lpProcessAttributes,
        LPSECURITY_ATTRIBUTES lpThreadAttributes, WINBOOL bInheritHandles,
        DWORD dwCreationFlags, LPVOID lpEnvironment, LPCWSTR lpCurrentDirectory,
        LPSTARTUPINFOW lpStartupInfo,
        LPPROCESS_INFORMATION lpProcessInformation,
        PHANDLE hRestrictedUserToken);
    CreateProcessInternalW_t pCreateProcessInternalW =
        (CreateProcessInternalW_t)GetProcAddress(kernelModule,
                                                 "CreateProcessInternalW");
    if (!pCreateProcessInternalW) {
        Wh_Log(L"No CreateProcessInternalW");
        return;
    }

    STARTUPINFO si{
        .cb = sizeof(STARTUPINFO),
        .dwFlags = STARTF_FORCEOFFFEEDBACK,
    };
    PROCESS_INFORMATION pi;
    if (!pCreateProcessInternalW(nullptr, currentProcessPath, commandLine,
                                 nullptr, nullptr, FALSE, NORMAL_PRIORITY_CLASS,
                                 nullptr, nullptr, &si, &pi, nullptr)) {
        Wh_Log(L"CreateProcess failed");
        return;
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
}

void Wh_ModSettingsChanged() {
    if (g_isToolModProcessLauncher) {
        return;
    }

    WhTool_ModSettingsChanged();
}

void Wh_ModUninit() {
    if (g_isToolModProcessLauncher) {
        return;
    }

    WhTool_ModUninit();
    ExitProcess(0);
}
#endif
