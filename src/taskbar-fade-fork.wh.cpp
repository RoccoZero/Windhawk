// ==WindhawkMod==
// @id              taskbar-fade-fork
// @name            Taskbar Fade - Fork
// @description     Reduces visual clutter by automatically dimming or hiding the taskbar when idle. Ideal for focused workflows and preventing OLED burn-in.
// @version         2.2.1
// @author          Lukvbp
// @github          https://github.com/lukvbp
// @include         windhawk.exe
// @include         explorer.exe
// @compilerOptions -luser32 -lcomctl32 -lole32 -loleaut32 -lruntimeobject
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Taskbar Fade
Automatically dims or hides the taskbar when the computer is idle.

This mod is designed to prevent OLED burn-in and reduce visual distractions by lowering the taskbar's opacity when it is not in use.

### Features
* **Idle Dimming:** The taskbar fades to a lower transparency level (configurable) when the mouse is away.
* **Idle Hiding:** Optionally hides the taskbar completely after a set timeout.
* **Instant Wake:** Moving the mouse to the taskbar or the bottom of the screen restores full opacity immediately.
* **Hover Fade Delay:** (Optional) Waits a configurable amount of time after the cursor leaves the taskbar before starting the dim fade, so brief accidental exits don't trigger it.
* **Smart Idle:** (Optional) Only hide the taskbar if the desktop is focused. If windows are open, keep the taskbar dimmed instead.
* **Clean Desktop:** (Optional) Hide desktop icons when the taskbar hides for a completely black screen.
* **Customization:** Settings available for fade speed, transparency levels, and timeout duration.

### Configuration
* **Icons Transparency:** The transparency of icons and text when dimmed (0-100%).
* **Background Transparency:** The transparency of the existing background when dimmed (0-100%). Use 0 to preserve its blur and transparency.
* **Hover Fade Delay:** Milliseconds to wait after the cursor leaves the taskbar before the dim fade begins.
* **Enable Idle Hiding:** Check this to make the taskbar vanish completely after a timeout.
* **Smart Idle:** If checked, idle hiding is disabled when any window is open/focused.
* **Hide Desktop Icons:** If checked, desktop icons will also vanish when idle.
* **Idle Timeout:** Seconds of inactivity before the taskbar hides.
* **Fade Speed:** Duration of the fade animation in milliseconds.

*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- DimTransparency: 50
  $name: Icons Transparency (%)
  $description: How see-through the icons and text are when dimmed. (0=Unchanged, 100=Invisible).
- BackgroundDimTransparency: 0
  $name: Background Transparency (%)
  $description: How see-through the background is when dimmed. (0=Unchanged, 100=Invisible). Existing blur is preserved.
- HoverFadeDelay: 0
  $name: Hover Fade Delay
  $description: Time (milliseconds) to wait after leaving the taskbar before beginning the dim fade.
- EnableIdleFade: true
  $name: Enable Idle Hiding
  $description: If checked, the taskbar will vanish completely when you are away.
- SmartIdle: false
  $name: Smart Idle (Only hide on empty desktop)
  $description: Prevents the taskbar from fully hiding if you have a window (like a browser) open and focused.
- HideDesktopIcons: false
  $name: Hide Desktop Icons on Idle
  $description: When the taskbar fully hides, also hide desktop icons for a perfectly clean screen.
- IdleTimeout: 15
  $name: Idle Timeout (Seconds)
  $description: Time before the taskbar disappears (if Idle Hiding is enabled).
- FadeDuration: 250
  $name: Wake/Dim Speed (ms)
  $description: How fast it animates when you are using the PC.
- IdleFadeDuration: 2000
  $name: Idle Fade Speed (ms)
  $description: How fast it fades out when you walk away.
- TargetFPS: 60
  $name: Animation Smoothness (FPS)
  $description: Higher is smoother but uses more CPU. (Range 15 to 120).
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <atomic>
#include <thread>
#include <vector>
#include <cmath>
#include <mutex>
#include <memory>
#include <string_view>
#include <windhawk_utils.h>

#undef GetCurrentTime
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Composition.h>

// XAML layers must be updated inside Explorer on the taskbar window thread.
namespace TaskbarLayers {
using namespace winrt::Windows::UI::Xaml;
namespace Composition = winrt::Windows::UI::Composition;

const UINT updateMessage = RegisterWindowMessage(L"Windhawk_TaskbarLayers_" WH_MOD_ID);
constexpr WCHAR readyProperty[] = L"Windhawk_TaskbarLayers_" WH_MOD_ID;
bool isExplorer;
std::atomic<bool> stopping(false);
void* taskBandVtable;
void* secondaryTaskBandVtable;
void* frameHeight;
using GetHost_t = void*(WINAPI*)(void*, void**);
GetHost_t getHost;
GetHost_t getSecondaryHost;
using Decref_t = void(WINAPI*)(void*);
Decref_t decref;

struct Layer {
    winrt::weak_ref<UIElement> element;
    double originalOpacity;
    bool background;
};

struct SplitBranch {
    winrt::weak_ref<FrameworkElement> element;
    std::vector<winrt::weak_ref<DependencyObject>> children;
};

struct State {
    std::vector<Layer> layers;
    std::vector<SplitBranch> splitBranches;
    winrt::weak_ref<UIElement> content;
    winrt::weak_ref<FrameworkElement> startIcon;
    Composition::CompositionVisualSurface startSurface{nullptr};
    Composition::SpriteVisual startVisual{nullptr};
    int icons = 255;
    int background = 255;
};

UIElement GetContent(HWND hwnd) {
    HWND band = (HWND)GetProp(hwnd, L"TaskbandHWND");
    bool primary = band != nullptr;
    if (!primary) {
        band = FindWindowEx(hwnd, nullptr, L"WorkerW", nullptr);
    }
    if (!band) {
        return nullptr;
    }
    auto site = (void**)GetWindowLongPtr(band, 0);
    void* vtable = primary ? taskBandVtable : secondaryTaskBandVtable;
    for (int i = 0; site && *site != vtable; i++) {
        if (i == 20) {
            return nullptr;
        }
        site++;
    }
    if (!site) {
        return nullptr;
    }

    void* host[2]{};
    (primary ? getHost : getSecondaryHost)(site, host);
    std::unique_ptr<void, Decref_t> releaseHost(host[1], decref);
    if (!host[0] || !host[1]) {
        return nullptr;
    }
    const BYTE* code = (const BYTE*)frameHeight;
    if (code[0] != 0x48 || code[1] != 0x83 || code[2] != 0xEC || code[4] != 0x48 || code[5] != 0x83 || code[6] != 0xC1 || code[7] > 0x7F) {
        return nullptr;
    }
    auto unknown = *(IUnknown**)((BYTE*)host[0] + code[7]);
    FrameworkElement element = nullptr;
    if (unknown) {
        unknown->QueryInterface(winrt::guid_of<FrameworkElement>(), winrt::put_abi(element));
    }
    auto root = element ? element.XamlRoot() : nullptr;
    return root ? root.Content() : nullptr;
}

void FlattenStartIcon(FrameworkElement element, State& state, int depth = 0) {
    if (!element || depth > 8) {
        return;
    }
    if (winrt::get_class_name(element) == L"Microsoft.UI.Xaml.Controls.AnimatedVisualPlayer") {
        auto current = Hosting::ElementCompositionPreview::GetElementChildVisual(element);
        if (!current || current == state.startVisual) {
            return;
        }
        // Apply opacity after the animated logo's overlapping shapes are composited.
        auto compositor = current.Compositor();
        auto surface = compositor.CreateVisualSurface();
        surface.SourceVisual(current);
        surface.SourceSize(current.Size());
        auto visual = compositor.CreateSpriteVisual();
        visual.RelativeSizeAdjustment({1.0f, 1.0f});
        visual.Brush(compositor.CreateSurfaceBrush(surface));
        auto icon = winrt::make_weak(element);
        Hosting::ElementCompositionPreview::SetElementChildVisual(element, visual);
        state.startIcon = std::move(icon);
        state.startSurface = std::move(surface);
        state.startVisual = std::move(visual);
        return;
    }
    int count = Media::VisualTreeHelper::GetChildrenCount(element);
    for (int i = 0; i < count; i++) {
        FlattenStartIcon(Media::VisualTreeHelper::GetChild(element, i).try_as<FrameworkElement>(), state, depth + 1);
    }
}

bool CollectLayers(FrameworkElement element, State& state, bool& foundBackground, int depth = 0) {
    if (!element || depth > 32) {
        return true;
    }
    auto type = winrt::get_class_name(element);
    if (type == L"Taskbar.Gripper") {
        return true;
    }
    if (type == L"Taskbar.ExperienceToggleButton" && Automation::AutomationProperties::GetAutomationId(element) == L"StartButton") {
        FlattenStartIcon(element, state);
    }
    if (type == L"Taskbar.TaskbarBackground") {
        state.layers.push_back({winrt::make_weak(element.as<UIElement>()), element.Opacity(), true});
        foundBackground = true;
        return true;
    }
    if (std::wstring_view(type).find(L"Popup") != std::wstring_view::npos || std::wstring_view(type).find(L"Flyout") != std::wstring_view::npos) {
        return true;
    }

    size_t first = state.layers.size();
    bool split = false;
    int count = Media::VisualTreeHelper::GetChildrenCount(element);
    for (int i = 0; i < count; i++) {
        auto child = Media::VisualTreeHelper::GetChild(element, i).try_as<FrameworkElement>();
        split |= CollectLayers(child, state, foundBackground, depth + 1);
    }
    if (!split) {
        state.layers.resize(first);
        state.layers.push_back({winrt::make_weak(element.as<UIElement>()), element.Opacity(), false});
    } else {
        // Children of a split branch are not all covered by a shared opacity layer.
        SplitBranch branch{winrt::make_weak(element), {}};
        branch.children.reserve(count);
        for (int i = 0; i < count; i++) {
            branch.children.push_back(winrt::make_weak(Media::VisualTreeHelper::GetChild(element, i)));
        }
        state.splitBranches.push_back(std::move(branch));
    }
    return split;
}

bool SplitBranchesChanged(const State& state) {
    for (const auto& branch : state.splitBranches) {
        auto element = branch.element.get();
        if (!element) {
            return true;
        }
        int count = Media::VisualTreeHelper::GetChildrenCount(element);
        if (static_cast<size_t>(count) != branch.children.size()) {
            return true;
        }
        for (int i = 0; i < count; i++) {
            auto child = Media::VisualTreeHelper::GetChild(element, i);
            if (child != branch.children[i].get()) {
                return true;
            }
        }
    }
    return false;
}

void Restore(State& state) {
    for (const auto& layer : state.layers) {
        if (auto element = layer.element.get()) {
            element.Opacity(layer.originalOpacity);
        }
    }
    state.layers.clear();
    state.splitBranches.clear();
    if (auto icon = state.startIcon.get()) {
        if (Hosting::ElementCompositionPreview::GetElementChildVisual(icon) == state.startVisual) {
            Hosting::ElementCompositionPreview::SetElementChildVisual(icon, state.startSurface.SourceVisual());
        }
    }
    state.startIcon = {};
    state.startVisual = nullptr;
    state.startSurface = nullptr;
}

LRESULT CALLBACK SubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, DWORD_PTR refData) {
    auto state = (State*)refData;
    const UINT_PTR timerId = (UINT_PTR)SubclassProc;
    if (message == WM_NCDESTROY || (message == updateMessage && wParam == (WPARAM)-1)) {
        KillTimer(hwnd, timerId);
        RemoveProp(hwnd, readyProperty);
        try {
            Restore(*state);
        } catch (...) {
        }
        delete state;
        if (message != WM_NCDESTROY) {
            WindhawkUtils::RemoveWindowSubclassFromAnyThread(hwnd, SubclassProc);
        }
    } else if (message == updateMessage || (message == WM_TIMER && wParam == timerId)) {
        if (message == updateMessage) {
            state->icons = (int)wParam;
            state->background = (int)lParam;
        }
        try {
            auto content = GetContent(hwnd);
            if (content && (state->layers.empty() || state->content.get() != content ||
                            (message == WM_TIMER && SplitBranchesChanged(*state)))) {
                Restore(*state);
                state->content = winrt::make_weak(content);
                bool foundBackground = false;
                CollectLayers(content.as<FrameworkElement>(), *state, foundBackground);
                if (!foundBackground) {
                    state->layers.clear();
                }
            }
            if (message == WM_TIMER) {
                if (auto icon = state->startIcon.get()) {
                    FlattenStartIcon(icon, *state);
                }
            }
            for (const auto& layer : state->layers) {
                if (auto element = layer.element.get()) {
                    element.Opacity(layer.originalOpacity * (layer.background ? state->background : state->icons) / 255.0);
                }
            }
        } catch (...) {
            // The XAML tree may be unavailable while the taskbar is rebuilding.
        }
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

bool IsTaskbar(HWND hwnd) {
    WCHAR name[64];
    return GetClassName(hwnd, name, ARRAYSIZE(name)) &&
           (wcscmp(name, L"Shell_TrayWnd") == 0 || wcscmp(name, L"Shell_SecondaryTrayWnd") == 0);
}

void Attach(HWND hwnd) {
    if (!stopping && !GetProp(hwnd, readyProperty)) {
        auto state = new State;
        if (WindhawkUtils::SetWindowSubclassFromAnyThread(hwnd, SubclassProc, (DWORD_PTR)state)) {
            SetProp(hwnd, readyProperty, (HANDLE)1);
            SetTimer(hwnd, (UINT_PTR)SubclassProc, 1000, nullptr);
        } else {
            delete state;
        }
    }
}

decltype(&CreateWindowExW) createWindowOriginal;
HWND WINAPI CreateWindowHook(DWORD exStyle, LPCWSTR className, LPCWSTR name, DWORD style, int x, int y, int width, int height,
                             HWND parent, HMENU menu, HINSTANCE instance, LPVOID param) {
    HWND hwnd = createWindowOriginal(exStyle, className, name, style, x, y, width, height, parent, menu, instance, param);
    if (hwnd && IsTaskbar(hwnd)) {
        Attach(hwnd);
    }
    return hwnd;
}

BOOL Init() {
    HMODULE module = LoadLibraryEx(L"taskbar.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    WindhawkUtils::SYMBOL_HOOK symbols[] = {
        {{LR"(const CTaskBand::`vftable'{for `ITaskListWndSite'})"}, &taskBandVtable},
        {{LR"(const CSecondaryTaskBand::`vftable'{for `ITaskListWndSite'})"}, &secondaryTaskBandVtable},
        {{LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CTaskBand::GetTaskbarHost(void)const )"}, &getHost},
        {{LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CSecondaryTaskBand::GetTaskbarHost(void)const )"}, &getSecondaryHost},
        {{LR"(public: int __cdecl TaskbarHost::FrameHeight(void)const )"}, &frameHeight},
        {{LR"(public: void __cdecl std::_Ref_count_base::_Decref(void))"}, &decref},
    };
    if (!module || !WindhawkUtils::HookSymbols(module, symbols, ARRAYSIZE(symbols))) {
        return FALSE;
    }
    stopping = false;
    return Wh_SetFunctionHook((void*)CreateWindowExW, (void*)CreateWindowHook, (void**)&createWindowOriginal);
}

void UpdateTaskbars(bool restore) {
    EnumWindows([](HWND hwnd, LPARAM param) CALLBACK -> BOOL {
        DWORD processId;
        GetWindowThreadProcessId(hwnd, &processId);
        if (processId == GetCurrentProcessId() && IsTaskbar(hwnd)) {
            if (param) {
                if (GetProp(hwnd, readyProperty)) {
                    SendMessage(hwnd, updateMessage, (WPARAM)-1, 0);
                }
            } else {
                Attach(hwnd);
            }
        }
        return TRUE;
    }, restore);
}
}

// --- MOD LOGIC ---

// Global Coordination
std::atomic<bool> g_stopThread(false);
std::thread g_workerThread;
std::mutex g_settingsMutex;
std::atomic<bool> g_weHidIcons(false); // Tracks if we were the ones who hid the icons

// State Machine
enum class FadeState {
    Active, // Mouse is hovering
    Dimmed, // Mouse away, but not yet idle (or idle hiding disabled)
    Idle    // Idle timeout reached (Overrides hover)
};

// Runtime Settings Cache
struct {
    bool enableIdleFade;
    bool smartIdle;
    bool hideDesktopIcons;
    DWORD idleTimeoutMs;
    int fadeDuration;
    int idleFadeDuration;
    int frameTimeMs;
    double targetDimAlpha;
    double targetDimBackgroundAlpha;
    int hoverFadeDelayMs;
} g_cache;

// Window Tracking
struct TaskbarState {
    HWND hwnd;
    bool isLayered;     // CACHE
    bool isTransparent; // CACHE
    int lastAlpha;
    RECT rect;          // Cached geometry
    int lastIconAlpha = -1;
    int lastBackgroundAlpha = -1;
};

// --- SETTINGS ---
void LoadSettings() {
    std::lock_guard<std::mutex> lock(g_settingsMutex);

    bool enableIdle = Wh_GetIntSetting(L"EnableIdleFade") != 0;
    bool smartIdle = Wh_GetIntSetting(L"SmartIdle") != 0;
    bool hideIcons = Wh_GetIntSetting(L"HideDesktopIcons") != 0;

    int rawTimeout = Wh_GetIntSetting(L"IdleTimeout");
    int rawTransp = Wh_GetIntSetting(L"DimTransparency");
    int rawBackgroundTransp = Wh_GetIntSetting(L"BackgroundDimTransparency");
    int rawFade = Wh_GetIntSetting(L"FadeDuration");
    int rawIdleFade = Wh_GetIntSetting(L"IdleFadeDuration");
    int rawFPS = Wh_GetIntSetting(L"TargetFPS");

    int rawHoverDelay = Wh_GetIntSetting(L"HoverFadeDelay");

    if (rawTimeout < 1) {
        rawTimeout = 1;
    }
    if (rawTransp < 0) {
        rawTransp = 0;
    }
    if (rawTransp > 100) {
        rawTransp = 100;
    }
    if (rawBackgroundTransp < 0) {
        rawBackgroundTransp = 0;
    }
    if (rawBackgroundTransp > 100) {
        rawBackgroundTransp = 100;
    }

    // FPS Clamp: 15 to 120
    if (rawFPS < 15) {
        rawFPS = 15;
    }
    if (rawFPS > 120) {
        rawFPS = 120;
    }
    if (rawHoverDelay < 0) {
        rawHoverDelay = 0;
    }
    if (rawHoverDelay > 10000) {
        rawHoverDelay = 10000;
    }

    int calculatedFrameTime = 1000 / rawFPS;

    // Validate Durations
    if (rawFade < calculatedFrameTime) {
        rawFade = calculatedFrameTime;
    }
    if (rawIdleFade < calculatedFrameTime) {
        rawIdleFade = calculatedFrameTime;
    }

    g_cache.enableIdleFade = enableIdle;
    g_cache.smartIdle = smartIdle;
    g_cache.hideDesktopIcons = hideIcons;

    // (DWORD) cast prevents signed integer overflow during multiplication
    // if user enters a large duration (e.g. > 24 days)
    g_cache.idleTimeoutMs = (DWORD)rawTimeout * 1000;

    g_cache.fadeDuration = rawFade;
    g_cache.idleFadeDuration = rawIdleFade;
    g_cache.frameTimeMs = calculatedFrameTime;

    double opacityPercent = (100.0 - (double)rawTransp);
    g_cache.targetDimAlpha = (opacityPercent * 255.0) / 100.0;
    g_cache.targetDimBackgroundAlpha = (100.0 - rawBackgroundTransp) * 255.0 / 100.0;
    
    g_cache.hoverFadeDelayMs = rawHoverDelay;
}

void WhTool_ModSettingsChanged() {
    LoadSettings();
}

// --- WINDOW HELPERS ---

void RestoreTaskbarStyle(HWND hwnd) {
    if (!IsWindow(hwnd)) {
        return;
    }
    
    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if ((exStyle & WS_EX_LAYERED) || (exStyle & WS_EX_TRANSPARENT)) {
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle & ~(WS_EX_LAYERED | WS_EX_TRANSPARENT));
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

// Helper to find the Desktop Icons window (SysListView32)
// Handles both standard Progman and WorkerW (wallpaper engine / task view) cases
HWND GetDesktopListView() {
    HWND hProgman = FindWindowW(L"Progman", L"Program Manager");
    HWND hDefView = FindWindowExW(hProgman, NULL, L"SHELLDLL_DefView", NULL);

    if (!hDefView) {
        // Fallback: iterate WorkerW windows
        HWND hWorkerW = NULL;
        while ((hWorkerW = FindWindowExW(NULL, hWorkerW, L"WorkerW", NULL)) != NULL) {
            hDefView = FindWindowExW(hWorkerW, NULL, L"SHELLDLL_DefView", NULL);
            if (hDefView) {
                break;
            }
        }
    }

    if (hDefView) {
        return FindWindowExW(hDefView, NULL, L"SysListView32", L"FolderView");
    }
    return NULL;
}

// 5-Stage Pipeline: Safe Ordering for Style Changes
void UpdateBarOpacity(TaskbarState& bar, int iconAlpha, int backgroundAlpha) {
    if (!IsWindow(bar.hwnd)) {
        return;
    }

    if (bar.lastIconAlpha == iconAlpha && bar.lastBackgroundAlpha == backgroundAlpha) {
        return;
    }
    if (!GetProp(bar.hwnd, TaskbarLayers::readyProperty)) {
        return;
    }
    int alpha = iconAlpha > backgroundAlpha ? iconAlpha : backgroundAlpha;
    if (!PostMessage(bar.hwnd, TaskbarLayers::updateMessage, alpha ? iconAlpha * 255 / alpha : 255,
                     alpha ? backgroundAlpha * 255 / alpha : 255)) {
        return;
    }
    bar.lastIconAlpha = iconAlpha;
    bar.lastBackgroundAlpha = backgroundAlpha;

    // Early-Out if state is already correct
    if (bar.lastAlpha == alpha) {
        return;
    }

    bool needLayered = (alpha < 255);
    bool needTransparent = (alpha == 0);

    // 1. PRE-CLEANUP: Remove Transparent
    if (bar.isTransparent && !needTransparent) {
        LONG_PTR exStyle = GetWindowLongPtr(bar.hwnd, GWL_EXSTYLE);
        SetWindowLongPtr(bar.hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_TRANSPARENT);
        bar.isTransparent = false;
    }

    // 2. SETUP: Enable Layered
    if (!bar.isLayered && needLayered) {
        LONG_PTR exStyle = GetWindowLongPtr(bar.hwnd, GWL_EXSTYLE);
        SetWindowLongPtr(bar.hwnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED);
        bar.isLayered = true;
        // Force update on next step
        bar.lastAlpha = -1;
    }

    // 3. APPLY: Set Alpha
    if (needLayered) {
        if (SetLayeredWindowAttributes(bar.hwnd, 0, (BYTE)alpha, LWA_ALPHA)) {
            bar.lastAlpha = alpha;
        }
    }

    // 4. POST-POLISH: Enable Transparent
    if (!bar.isTransparent && needTransparent) {
        LONG_PTR exStyle = GetWindowLongPtr(bar.hwnd, GWL_EXSTYLE);
        SetWindowLongPtr(bar.hwnd, GWL_EXSTYLE, exStyle | WS_EX_TRANSPARENT);
        bar.isTransparent = true;
    }

    // 5. CLEANUP: Remove Layered
    if (bar.isLayered && !needLayered) {
        LONG_PTR exStyle = GetWindowLongPtr(bar.hwnd, GWL_EXSTYLE);
        SetWindowLongPtr(bar.hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED);
        bar.isLayered = false;
        SetWindowPos(bar.hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

// --- WORKER LOOP ---
void WorkerLoop() {
    std::vector<TaskbarState> taskbars;
    LASTINPUTINFO lii = { sizeof(LASTINPUTINFO) };

    // Animation State
    double currentAlpha = 255.0;
    double lastTarget = -1.0;
    double animStartAlpha = 255.0;
    double currentBackgroundAlpha = 255.0;
    double lastBackgroundTarget = -1.0;
    double animStartBackgroundAlpha = 255.0;
    FadeState lastState = FadeState::Dimmed;

    // Timing State
    ULONGLONG animStartTime = 0;
    ULONGLONG lastGeometryUpdate = 0;

    // Local snapshot variables
    bool enableIdleFade;
    bool smartIdle;
    bool hideDesktopIcons;
    bool isDesktopFocused = true; // Assumed true if smart idle is off
    DWORD idleTimeoutMs;
    int fadeDuration;
    int idleFadeDuration;
    int frameTimeMs;
    double targetDimAlpha;
    double targetDimBackgroundAlpha;
    int hoverFadeDelayMs;

    // Hover delay tracking (persists across iterations)
    ULONGLONG lastHoverTime = 0;

    while (!g_stopThread) {
        // 0. Settings Snapshot
        {
            std::lock_guard<std::mutex> lock(g_settingsMutex);
            enableIdleFade = g_cache.enableIdleFade;
            smartIdle = g_cache.smartIdle;
            hideDesktopIcons = g_cache.hideDesktopIcons;
            idleTimeoutMs = g_cache.idleTimeoutMs;
            fadeDuration = g_cache.fadeDuration;
            idleFadeDuration = g_cache.idleFadeDuration;
            frameTimeMs = g_cache.frameTimeMs;
            targetDimAlpha = g_cache.targetDimAlpha;
            targetDimBackgroundAlpha = g_cache.targetDimBackgroundAlpha;
            hoverFadeDelayMs = g_cache.hoverFadeDelayMs;
        }

        ULONGLONG now = GetTickCount64();

        // 1. Discovery & Recovery
        bool needsRefresh = taskbars.empty();
        if (!needsRefresh) {
            for (const auto& bar : taskbars) {
                if (!IsWindow(bar.hwnd)) {
                    needsRefresh = true;
                    break;
                }
            }
        }

        if (needsRefresh) {
            taskbars.clear();

            auto AddTaskbar = [&](HWND h) {
                if (h) {
                    RECT r = {0}; 
                    GetWindowRect(h, &r);

                    // Ignore empty rectangles (e.g. native auto-hide active)
                    if (!IsRectEmpty(&r)) {
                        LONG_PTR style = GetWindowLongPtr(h, GWL_EXSTYLE);
                        bool isLayered = (style & WS_EX_LAYERED) != 0;
                        bool isTrans = (style & WS_EX_TRANSPARENT) != 0;
                        taskbars.push_back({ h, isLayered, isTrans, -1, r });
                    }
                }
            };

            AddTaskbar(FindWindow(L"Shell_TrayWnd", NULL));
            HWND hSec = NULL;
            while ((hSec = FindWindowEx(NULL, hSec, L"Shell_SecondaryTrayWnd", NULL)) != NULL) {
                AddTaskbar(hSec);
            }

            if (taskbars.empty()) {
                // Prevent CPU spin if no taskbars found (e.g. Explorer restarting)
                Sleep(250);
                continue;
            }

            // Reset Animation State
            currentAlpha = 255.0;
            lastTarget = 255.0;
            animStartAlpha = 255.0;
            currentBackgroundAlpha = 255.0;
            lastBackgroundTarget = 255.0;
            animStartBackgroundAlpha = 255.0;
            animStartTime = now;
            lastGeometryUpdate = now;
            lastState = FadeState::Dimmed;
        }

        // 2. Geometry & Smart Idle Refresh (1Hz Timer)
        if (now - lastGeometryUpdate > 1000) {
            for (auto& bar : taskbars) {
                if (IsWindow(bar.hwnd)) {
                    RECT r = {0};
                    GetWindowRect(bar.hwnd, &r);
                    // Only update if geometry is valid
                    if (!IsRectEmpty(&r)) {
                        bar.rect = r;
                    }
                }
            }

            // Only check foreground window if Smart Idle is enabled
            if (smartIdle) {
                HWND hForeground = GetForegroundWindow();
                if (hForeground) {
                    WCHAR szClass[64];
                    if (GetClassNameW(hForeground, szClass, 64)) {
                        // Check if focused window is the Desktop or Taskbar itself
                        isDesktopFocused = (wcscmp(szClass, L"Progman") == 0 || 
                                            wcscmp(szClass, L"WorkerW") == 0 || 
                                            wcscmp(szClass, L"Shell_TrayWnd") == 0);
                    } else {
                        isDesktopFocused = true;
                    }
                } else {
                    isDesktopFocused = true;
                }
            } else {
                isDesktopFocused = true; // Always allow idle if smart check disabled
            }

            lastGeometryUpdate = now;
        }

        // 3. Logic: Determine State
        GetLastInputInfo(&lii);
        // 32-bit subtraction to handle rollover
        DWORD idleTime = (DWORD)now - lii.dwTime;

        POINT pt = {0};
        GetCursorPos(&pt);

        bool isHovering = false;
        for (const auto& bar : taskbars) {
            if (PtInRect(&bar.rect, pt)) { 
                isHovering = true; 
                break; 
            }
        }
        
        // Track the most recent time the cursor was over any taskbar
        if (isHovering) {
            lastHoverTime = now;
        }

        FadeState targetState = FadeState::Dimmed;

        // Condition: Enabled AND Timeout reached AND (Smart Idle check passed)
        // Idle ALWAYS takes priority and is never delayed
        if (enableIdleFade && idleTime > idleTimeoutMs && isDesktopFocused) {
            targetState = FadeState::Idle;
        } else if (isHovering) {
            targetState = FadeState::Active;
        } else if ((now - lastHoverTime) < (ULONGLONG)hoverFadeDelayMs) {
            // cursor recently left the taskbar - hold at active until the 
            // hover-fade state delay elapses, then fall through to Dimmed below.
            targetState = FadeState::Active;
        }

        // 4. Reactive Geometry & State Updates
        if (targetState != lastState) {
            // Hide Desktop Icons
            if (hideDesktopIcons) {
                HWND hIcons = GetDesktopListView();
                if (hIcons) {
                    if (targetState == FadeState::Idle) {
                        // Only hide them (and set the flag) if they are currently visible natively
                        if (IsWindowVisible(hIcons)) {
                            ShowWindow(hIcons, SW_HIDE);
                            g_weHidIcons = true;
                        } else {
                            g_weHidIcons = false;
                        }
                    } else if (lastState == FadeState::Idle) {
                        // Waking up: Only show them if we were the ones who hid them
                        if (g_weHidIcons) {
                            ShowWindow(hIcons, SW_SHOW);
                            g_weHidIcons = false;
                        }
                    }
                }
            }

            // Force geometry refresh on state change to ensure hover rects are accurate
            for (auto& bar : taskbars) {
                if (IsWindow(bar.hwnd)) {
                    RECT r = {0};
                    GetWindowRect(bar.hwnd, &r);
                    if (!IsRectEmpty(&r)) {
                        bar.rect = r;
                    }
                }
            }
            lastGeometryUpdate = now;
            lastState = targetState;
        }

        // 5. Target Alpha Calculation
        double target = 255.0;
        double backgroundTarget = 255.0;
        int duration = fadeDuration;

        switch (targetState) {
            case FadeState::Active: 
                target = 255.0; 
                duration = fadeDuration; 
                break;
            case FadeState::Idle:   
                target = 0.0;   
                backgroundTarget = 0.0;
                duration = idleFadeDuration; 
                break;
            case FadeState::Dimmed: 
                target = targetDimAlpha; 
                backgroundTarget = targetDimBackgroundAlpha;
                duration = fadeDuration; 
                break;
        }

        // 6. Animation (Stateful Cubic Ease-Out)
        bool isAnimating = false;

        // Exact float comparison (target only takes predefined values)
        if (target != lastTarget || backgroundTarget != lastBackgroundTarget) {
            lastTarget = target;
            lastBackgroundTarget = backgroundTarget;
            animStartAlpha = currentAlpha;
            animStartBackgroundAlpha = currentBackgroundAlpha;
            animStartTime = now;
        }

        double dist = std::abs(currentAlpha - target);
        double backgroundDist = std::abs(currentBackgroundAlpha - backgroundTarget);

        // SNAP THRESHOLD: 1.0 (Prevents sub-pixel CPU churn)
        if (dist >= 1.0 || backgroundDist >= 1.0) {
            isAnimating = true;

            ULONGLONG elapsed = now - animStartTime;

            if (elapsed >= (ULONGLONG)duration) {
                currentAlpha = target;
                currentBackgroundAlpha = backgroundTarget;
            } else {
                double t = (double)elapsed / (double)duration;
                if (t < 0.0) {
                    t = 0.0;
                }
                if (t > 1.0) {
                    t = 1.0;
                }

                double invT = 1.0 - t;
                double ease = 1.0 - (invT * invT * invT);

                currentAlpha = animStartAlpha + ((target - animStartAlpha) * ease);
                currentBackgroundAlpha = animStartBackgroundAlpha + ((backgroundTarget - animStartBackgroundAlpha) * ease);
            }

            int applyAlpha = (int)currentAlpha;
            if (applyAlpha < 0) {
                applyAlpha = 0;
            }
            if (applyAlpha > 255) {
                applyAlpha = 255;
            }

            for (auto& bar : taskbars) {
                UpdateBarOpacity(bar, applyAlpha, (int)currentBackgroundAlpha);
            }
        } else {
            // Snap to exact target
            if (currentAlpha != target || currentBackgroundAlpha != backgroundTarget) {
                currentAlpha = target;
                currentBackgroundAlpha = backgroundTarget;
            }
            for (auto& bar : taskbars) {
                UpdateBarOpacity(bar, (int)currentAlpha, (int)currentBackgroundAlpha);
            }
        }

        // 7. Dynamic Sleep
        if (isAnimating) {
            std::this_thread::sleep_for(std::chrono::milliseconds(frameTimeMs));
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(66));
        }
    }
}

// --- ENTRY POINTS ---

BOOL WhTool_ModInit() {
    LoadSettings();
    g_stopThread = false;
    g_workerThread = std::thread(WorkerLoop);
    return TRUE;
}

void WhTool_ModUninit() {
    g_stopThread = true;
    if (g_workerThread.joinable()) {
        g_workerThread.join();
    }

    RestoreTaskbarStyle(FindWindow(L"Shell_TrayWnd", NULL));
    HWND hSec = NULL;
    while ((hSec = FindWindowEx(NULL, hSec, L"Shell_SecondaryTrayWnd", NULL)) != NULL) {
        RestoreTaskbarStyle(hSec);
    }

    // Ensure desktop icons are visible when mod unloads,
    // but only if we were the ones who hid them!
    if (g_weHidIcons) {
        HWND hIcons = GetDesktopListView();
        if (hIcons && !IsWindowVisible(hIcons)) {
            ShowWindow(hIcons, SW_SHOW);
        }
    }
}

// --- WINDHAWK TOOL BOILERPLATE (DO NOT EDIT) ---

bool g_isToolModProcessLauncher;
HANDLE g_toolModProcessMutex;

void WINAPI EntryPoint_Hook() {
    Wh_Log(L">");
    ExitThread(0);
}

BOOL Wh_ModInit() {
    WCHAR processPath[MAX_PATH]{};
    GetModuleFileName(nullptr, processPath, ARRAYSIZE(processPath));
    const WCHAR* processName = wcsrchr(processPath, L'\\');
    TaskbarLayers::isExplorer = processName && _wcsicmp(processName + 1, L"explorer.exe") == 0;
    if (TaskbarLayers::isExplorer) {
        return TaskbarLayers::Init();
    }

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
    if (TaskbarLayers::isExplorer) {
        TaskbarLayers::UpdateTaskbars(false);
        return;
    }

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
    if (TaskbarLayers::isExplorer) {
        return;
    }

    if (g_isToolModProcessLauncher) {
        return;
    }

    WhTool_ModSettingsChanged();
}

void Wh_ModUninit() {
    if (TaskbarLayers::isExplorer) {
        TaskbarLayers::stopping = true;
        TaskbarLayers::UpdateTaskbars(true);
        return;
    }

    if (g_isToolModProcessLauncher) {
        return;
    }

    WhTool_ModUninit();
    ExitProcess(0);
}
