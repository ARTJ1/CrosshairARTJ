// main.cpp - Crosshair Overlay (PNG + shapes, profiles, hotkeys, settings UI)
#include <windows.h>
#include <windowsx.h>
#include <winreg.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <commdlg.h>
#include <strsafe.h>
#include <vector>
#include <string>
#include <fstream>
#include <map>
#include <cmath>
#include <initializer_list>
#include <algorithm>
#include <uxtheme.h>
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "Comctl32.lib")
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

#ifndef DWMWA_MICA_EFFECT
#define DWMWA_MICA_EFFECT 38
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif
#ifndef DWMWCP_ROUND_SMALL
#define DWMWCP_ROUND_SMALL 3
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_NONE
#define DWMSBT_NONE 1
#endif
#ifndef DWMSBT_MAINWINDOW
#define DWMSBT_MAINWINDOW 2
#endif
#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

#include "resource.h"

// Live palette — dark navy dashboard / light warm SaaS (refs)
struct UiPalette {
    COLORREF bg, sidebar, surface, surface2, border;
    COLORREF text, muted, sideText, sideMuted;
    COLORREF accent, accentDim, accentHot, onPrimary, focus;
    COLORREF previewBg, previewCell, danger, track, trackFill, thumb;
    COLORREF navHover, ghostHot;
};
static UiPalette P = {};
static bool g_uiThemeDark = true;
static bool g_snapThemeDark = true;

#define kColBg        (P.bg)
#define kColSidebar   (P.sidebar)
#define kColSurface   (P.surface)
#define kColSurface2  (P.surface2)
#define kColBorder    (P.border)
#define kColText      (P.text)
#define kColMuted     (P.muted)
#define kColAccent    (P.accent)
#define kColAccentDim (P.accentDim)
#define kColAccentHot (P.accentHot)
#define kColOnPrimary (P.onPrimary)
#define kColFocus     (P.focus)
#define kColPreviewBg (P.previewBg)
#define kColDanger    (P.danger)
#define kColTrack     (P.track)
#define kColTrackFill (P.trackFill)
#define kColThumb     (P.thumb)

// Must match resources.rc: nav column width AND content host left edge
static const int kSidebarDlgU = 156;

// Design pixels at 96 DPI → runtime via Ui() (DPI × auto/fit scale).
static int g_uiDpi = 96;
static int g_uiFit1000 = 1000;          // logical UI scale (fonts / Ui())
static int g_uiAppliedFit1000 = 1000;   // scale currently applied from design rects
static int g_uiDesignOuterW = 0;        // outer size at fit 1.0 (template × DPI)
static int g_uiDesignOuterH = 0;
static int g_uiDesignClientW = 0;       // client size at fit 1.0
static int g_uiDesignClientH = 0;
static bool g_uiScaling = false;
static bool g_uiFillMode = false;
static int g_uiFillSideW = 0;

struct UiDesignRect {
    HWND hwnd = nullptr;
    HWND parent = nullptr;
    int x = 0, y = 0, w = 0, h = 0; // parent-client coords at fit 1.0
};
static std::vector<UiDesignRect> g_uiDesignRects;

static int Ui(int designPx);
static void InitSettingsUiScale(HWND dlg);
static void ScaleDialogToCurrentUiFit(HWND dlg);
static void ResetUiFitScale();
static void ScaleChildrenRecursive(HWND parent, float s);
static void CaptureDesignSubtree(HWND parent, bool positionsAreDesign);
static void ForgetDesignSubtree(HWND root);
static void ApplyDesignLayout(int fit1000, bool noRedraw = false);
static void RefreshSettingsUiAfterScale(HWND dlg);
static void FitSettingsToClient(HWND dlg);
static void FinalizeSettingsScaleFonts(HWND dlg);
static void ApplyAdaptiveSettingsLayout(HWND dlg);
static const UiDesignRect* FindDesignRect(HWND hwnd);
static void StretchTabChildrenToWidth(HWND tab, int fit, int designTabW, int tabW);

enum class Mode { PNG, SHAPE };
enum class ShapeType { DOT = 0, CROSS = 1, CIRCLE = 2, RING = 3, SMALL_CROSS = 4, TSHAPE = 5, TSTYLE = 6 };
static const ShapeType kLastShape = ShapeType::TSTYLE;

struct Settings {
    Mode mode;
    int pngIndex;
    ShapeType shape;
    COLORREF color;
    int size;
    int thickness;
    int gap;
    int opacity;
    bool showOnStart;
    bool followMonitor;
    bool editMode;
    bool rightHide;
    int rmbHideDelay;
    bool outlineEnabled;
    COLORREF outlineColor;
    int outlineThickness;
    int offsetX;
    int offsetY;

    // Extra layers drawn together with the shape (outline width/color are shared)
    bool dotEnabled = false;
    int dotSize = 4;            // diameter, px
    bool dotOutline = true;
    bool circleEnabled = false;
    int circleRadius = 20;
    int circleThickness = 2;
    bool circleOutline = true;

    // File name inside the "images" folder; empty = built-in image (pngIndex)
    std::wstring customPng;
};

static bool AnyOutline(const Settings& s)
{
    // PNG images are drawn as they are
    return s.mode == Mode::SHAPE && (s.outlineEnabled ||
        (s.dotEnabled && s.dotOutline) || (s.circleEnabled && s.circleOutline));
}

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Comdlg32.lib")
#pragma comment(lib, "Advapi32.lib")

// --- Dark mode support (undocumented UxTheme) ---
enum class PreferredAppMode {
    Default = 0,
    AllowDark = 1,
    ForceDark = 2,
    ForceLight = 3,
    Max = 4
};

using FnSetPreferredAppMode = PreferredAppMode(WINAPI*)(PreferredAppMode appMode);
using FnAllowDarkModeForWindow = BOOL(WINAPI*)(HWND hwnd, BOOL allow);

static FnSetPreferredAppMode SetPreferredAppMode = nullptr;
static FnAllowDarkModeForWindow AllowDarkModeForWindow = nullptr;

static bool IsWindowsAppsLightMode()
{
    DWORD val = 1;
    DWORD cb = sizeof(val);
    LONG e = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &val,
        &cb);
    if (e != ERROR_SUCCESS)
        return false;
    return val != 0;
}

static void InitDarkMode()
{
    HMODULE hUxTheme = LoadLibraryW(L"uxtheme.dll");
    if (hUxTheme) {
        SetPreferredAppMode = reinterpret_cast<FnSetPreferredAppMode>(
            GetProcAddress(hUxTheme, MAKEINTRESOURCEA(135)));
        AllowDarkModeForWindow = reinterpret_cast<FnAllowDarkModeForWindow>(
            GetProcAddress(hUxTheme, MAKEINTRESOURCEA(133)));
    }
}

using namespace Gdiplus;

static void ApplyWindowStyles();
static void PaintPreviewControl(HWND hPreview, HDC hdc,
    bool isPng, int idx, COLORREF color, int size, int thickness, int gap, int opacity);
static WNDPROC g_PreviewOrigProc;
static LRESULT CALLBACK PreviewProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static void SwitchTab(HWND hParent, int tabIndex);
static void RegisterOverlayHotkeys();
static void UnregisterOverlayHotkeys();
static void CreateHotkeyHost(HINSTANCE hi);
static LRESULT CALLBACK HotkeyHostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
static void GetProfileNameFromCombo(HWND hDlg, wchar_t* name, int cch);
static unsigned ReadUIntFromIni(const wchar_t* section, const wchar_t* key, unsigned def);
static std::wstring FormatHotkeyString(UINT mod, UINT vk);
static void ApplySettingsWindowChrome(HWND hwnd, bool useDark);
static void TryEnableWin11Styling(HWND hwnd, bool useDark);
static void EnsureUiBrushes();
static void ApplyUiTheme(bool dark);
static bool IsOwnCheckId(int id);
static bool GetOwnCheck(HWND h);
static void SetOwnCheck(HWND h, bool on);
static void RefreshOpenUiChrome();
static void RestoreSettingsDialogSnapshot();
static void UpdateHotkeyLabels(HWND hProfilesDlg);
static void DestroyBehaviorTooltip();
static void CycleCrosshairStyle();
static void CycleProfile();
static void RefreshOpenSettingsTab();
static Bitmap* LoadBitmapFromFile(const std::wstring& path);
static INT_PTR CALLBACK HotkeyCapDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam);
static INT_PTR CALLBACK ColorPickerDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam);
static bool PickColorModern(HWND owner, COLORREF* inout);
static void RenderOverlay();
static void SaveSettingsToConfig();
static void RefreshSettingsPreview(HWND hTabDlg);
static void UpdateAppearanceControlEnable(HWND hDlg);
static void PersistSettingsIfAllowed();
static void ThemeControlTree(HWND root);
static void UpdateNavSelection(HWND dlg, int index);
static void LayoutSquarePresets(HWND hDlg);
static void LayoutOffsetEdits(HWND hDlg);
static void StyleSectionLabels(HWND hDlg);
static void UpdateColorRailVisibility(HWND settings);
static void ApplyScaledComboMetrics(HWND hDlg);
static void PositionTabPage(HWND parent, HWND page);
static void DrawOwnerButton(DRAWITEMSTRUCT* dis);
static void DrawOwnerCombo(DRAWITEMSTRUCT* dis);
static bool TryRegisterHotkey(HWND hwnd, int id, UINT mod, UINT vk);
static void EnsureSettingsTabs(HWND parent);
static void RecreateSettingsTab(HWND parent, int index);
static void PaintSettingsChrome(HWND dlg, HDC hdc);
static void PaintTabDecor(HWND hDlg, HDC hdc);
static int DlguToPxX(int dlgUnits);
static int DlguToPxY(int dlgUnits);
static void AttachPremiumControls(HWND root);
static void FillRoundRectGdi(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border);

// ---------- Globals ----------
HINSTANCE g_hInst = NULL;
HWND g_hOverlay = NULL;
HWND g_hHotkeyHost = NULL;
HHOOK g_mouseHook = NULL;
HWND g_hCurrentTab = NULL;
static const int kTabCount = 4; // 0 Appearance, 1 Behavior, 2 Profiles, 3 Layers
static HWND g_hSettingsTabs[kTabCount] = {};
static HWND g_hSettingsDlg = NULL;
ULONG_PTR g_gdiToken = 0;
bool g_visible = true;

static HWND g_hBehaviorTooltip = NULL;
static UINT g_capture_mod = 0, g_capture_vk = 0;
static HHOOK g_hotkeyCapHook = NULL;
static HWND g_hotkeyCapDlg = NULL;
static bool g_settingsDialogOpen = false;
static int g_settingsNav = 0;

static bool g_draggingOverlay = false;
static POINT g_dragStartPt = {};
static int g_dragStartOffX = 0, g_dragStartOffY = 0;

static HBRUSH g_brPanelDark = NULL;
static HBRUSH g_brPanelLight = NULL;
static HBRUSH g_brEditDark = NULL;
static HBRUSH g_brEditLight = NULL;
static HBRUSH g_brPreviewBg = NULL;
static HBRUSH g_brSidebar = NULL;
static HBRUSH g_brAccent = NULL;
static HFONT g_fontUi = NULL;
static HFONT g_fontUiBold = NULL;
static HFONT g_fontUiSmall = NULL;
static HFONT g_fontHeading = NULL;

struct BtnAnimState {
    float hover = 0.f;
    float hoverTarget = 0.f;
    bool tracking = false;
    WNDPROC oldProc = nullptr;
};
static std::map<HWND, BtnAnimState> g_btnAnim;

struct SliderState {
    int minv = 0, maxv = 100, pos = 0;
    int wheel = 0;
    bool dragging = false;
    bool hover = false;
    float hoverAnim = 0.f;
    WNDPROC oldProc = nullptr;
};
static std::map<HWND, SliderState> g_sliders;

static DWORD g_lastLivePreviewMs = 0;
static bool g_livePreviewPending = false;
static const UINT_PTR kLivePreviewTimer = 9101;
static const UINT WM_APP_REFRESH_TAB = WM_APP + 10; // settings dialog: rebuild the current page

static Settings g_settingsSnapshot;
static UINT g_snapToggleMod = 0, g_snapToggleVk = 0, g_snapCycleMod = 0, g_snapCycleVk = 0;
static UINT g_snapProfileMod = 0, g_snapProfileVk = 0;
static std::wstring g_snapActiveProfile;

static Settings g_set;

// One row per slider: its number box, range, and the setting behind it
struct SliderDef {
    int slider, edit, lo, hi;
    int (*get)(const Settings&);
    void (*set)(Settings&, int);
};
static const SliderDef kSliders[] = {
    { IDC_SIZE_SLIDER, IDC_SIZE_LABEL, 1, 256,
        [](const Settings& s) { return s.size; }, [](Settings& s, int v) { s.size = v; } },
    { IDC_THICK_SLIDER, IDC_THICK_LABEL, 1, 20,
        [](const Settings& s) { return s.thickness; }, [](Settings& s, int v) { s.thickness = v; } },
    { IDC_GAP_SLIDER, IDC_GAP_LABEL, 0, 50,
        [](const Settings& s) { return s.gap; }, [](Settings& s, int v) { s.gap = v; } },
    // Shown as percent, stored as 0-255
    { IDC_OPACITY_SLIDER, IDC_OPACITY_LABEL, 0, 100,
        [](const Settings& s) { return (s.opacity * 100 + 127) / 255; },
        [](Settings& s, int v) { s.opacity = (v * 255 + 50) / 100; } },
    { IDC_OUTLINE_SLIDER, IDC_OUTLINE_LABEL, 1, 20,
        [](const Settings& s) { return s.outlineThickness; }, [](Settings& s, int v) { s.outlineThickness = v; } },
    { IDC_DOT_SIZE_SLIDER, IDC_DOT_SIZE_LABEL, 1, 64,
        [](const Settings& s) { return s.dotSize; }, [](Settings& s, int v) { s.dotSize = v; } },
    { IDC_CIRCLE_RADIUS_SLIDER, IDC_CIRCLE_RADIUS_LABEL, 1, 128,
        [](const Settings& s) { return s.circleRadius; }, [](Settings& s, int v) { s.circleRadius = v; } },
    { IDC_CIRCLE_THICK_SLIDER, IDC_CIRCLE_THICK_LABEL, 1, 20,
        [](const Settings& s) { return s.circleThickness; }, [](Settings& s, int v) { s.circleThickness = v; } },
    { IDC_RMB_DELAY_SLIDER, IDC_RMB_DELAY_LABEL, 0, 2000,
        [](const Settings& s) { return s.rmbHideDelay; }, [](Settings& s, int v) { s.rmbHideDelay = v; } },
};

static const SliderDef* FindSliderDef(int id) // by slider or number box id
{
    for (const auto& d : kSliders)
        if (d.slider == id || d.edit == id) return &d;
    return nullptr;
}

static bool ShapeUsesThickness(ShapeType s) { return s != ShapeType::DOT; }
static bool ShapeUsesGap(ShapeType s)
{
    return s == ShapeType::CROSS || s == ShapeType::SMALL_CROSS || s == ShapeType::TSTYLE;
}

// Preview options (view only, not part of the crosshair)
static bool g_previewFit = false;   // false = real pixels
static bool g_previewLight = false;
static bool g_autostart = false;    // pending checkbox state; applied on Save

// ---------- Interface language ----------
static bool g_langRu = false, g_snapLangRu = false;

static const struct { const wchar_t* en; const wchar_t* ru; } kStrings[] = {
    { L"Appearance", L"Внешний вид" },
    { L"Layers", L"Слои" },
    { L"Behavior", L"Поведение" },
    { L"Profiles", L"Профили" },
    { L"PREVIEW", L"ПРОСМОТР" },
    { L"Fit", L"Весь" },
    { L"Bright", L"Светлый" },
    { L"Color", L"Цвет" },
    { L"Outline color", L"Цвет обводки" },
    { L"Changes apply live. Save to keep them. Fine steps: mouse wheel or arrow keys.", L"Изменения видны сразу. Нажмите «Сохранить», чтобы оставить их. Точно: колесо мыши или стрелки." },
    { L"Save", L"Сохранить" },
    { L"Cancel", L"Отмена" },
    { L"Shape, size and color of your crosshair.", L"Форма, размер и цвет прицела." },
    { L"Shape", L"Форма" },
    { L"Mode", L"Режим" },
    { L"Style", L"Вид" },
    { L"Dimensions", L"Размеры" },
    { L"Size", L"Размер" },
    { L"Thickness", L"Толщина" },
    { L"Gap", L"Зазор" },
    { L"Opacity, %", L"Непрозрачность, %" },
    { L"Position", L"Положение" },
    { L"Outline", L"Обводка" },
    { L"On", L"Вкл" },
    { L"Width", L"Ширина" },
    { L"Load your own PNG...", L"Загрузить свой PNG..." },
    { L"Copied into the images folder next to the app.", L"Копируется в папку images рядом с программой." },
    { L"Combine any shape with a center dot and a circle.", L"Добавьте к любой форме точку в центре и круг." },
    { L"Center dot", L"Точка в центре" },
    { L"Show center dot", L"Показывать точку" },
    { L"Circle", L"Круг" },
    { L"Show circle", L"Показывать круг" },
    { L"Radius", L"Радиус" },
    { L"Layers share the crosshair's color, opacity, outline color and outline width.", L"Цвет, непрозрачность, цвет и ширина обводки у слоёв общие с прицелом." },
    { L"Startup, monitors, edit mode and hide rules.", L"Запуск, мониторы, перемещение и скрытие." },
    { L"Theme", L"Тема" },
    { L"Dark", L"Тёмная" },
    { L"Light", L"Светлая" },
    { L"Language", L"Язык" },
    { L"Options", L"Параметры" },
    { L"Start with Windows", L"Запускать вместе с Windows" },
    { L"Show overlay when the app starts", L"Показывать прицел при запуске программы" },
    { L"Follow the active monitor", L"Следовать за активным монитором" },
    { L"Edit mode (drag overlay to move)", L"Режим перемещения (тащите прицел мышью)" },
    { L"Hide while right mouse button is held", L"Скрывать, пока зажата правая кнопка мыши" },
    { L"RMB hide delay (ms)", L"Задержка скрытия (мс)" },
    { L"Reset all settings", L"Сбросить все настройки" },
    { L"Profiles && hotkeys", L"Профили и горячие клавиши" },
    { L"Save looks and bind global shortcuts.", L"Сохраняйте прицелы и назначайте клавиши." },
    { L"Profile", L"Профиль" },
    { L"Delete", L"Удалить" },
    { L"Save as new", L"Сохранить как новый" },
    { L"Toggle visibility", L"Показать / скрыть" },
    { L"Cycle style", L"Сменить вид" },
    { L"Next profile", L"Следующий профиль" },
    { L"Set", L"Задать" },
    { L"Clear", L"Сброс" },
    { L"Share", L"Поделиться" },
    { L"Copy code", L"Копировать код" },
    { L"Paste code", L"Вставить код" },
    { L"Codes hold the shape, colors and layers, not the position.", L"Код хранит форму, цвета и слои, но не положение." },
    { L"Defaults: Ctrl+Shift+H toggle · Ctrl+Shift+C cycle", L"По умолчанию: Ctrl+Shift+H показать / скрыть, Ctrl+Shift+C сменить вид" },
    { L"Assign hotkey", L"Горячая клавиша" },
    { L"Press F1-F12, Insert or a numpad key, or any key with Ctrl / Alt / Shift / Win.", L"Нажмите F1-F12, Insert, клавишу цифрового блока или любую клавишу с Ctrl / Alt / Shift / Win." },
    { L"Esc cancels.", L"Esc — отмена." },
    { L"Pick color", L"Выбор цвета" },
    { L"New", L"Новый" },
    { L"Current", L"Текущий" },
    { L"Drag the ring for hue, square for tone.", L"Кольцо — оттенок, квадрат — тон." },
    { L"Dot", L"Точка" },
    { L"Cross", L"Крест" },
    { L"Ring", L"Кольцо из дуг" },
    { L"Small Cross", L"Малый крест" },
    { L"Letter T", L"Буква T" },
    { L"T-style cross (no top arm)", L"T-образный крест (без верхней линии)" },
    { L"dot", L"точка" },
    { L"cross", L"крест" },
    { L"circle", L"круг" },
    { L"ring", L"кольцо" },
    { L"small_cross", L"малый крест" },
    { L"Choose a profile", L"Выберите профиль" },
    { L"Choose a crosshair image", L"Выберите изображение прицела" },
    { L"Load image", L"Загрузка изображения" },
    { L"This file can't be used. Choose a PNG no larger than 4096 x 4096 pixels and 16 MB.", L"Этот файл не подходит. Выберите PNG не больше 4096 x 4096 пикселей и 16 МБ." },
    { L"The images folder is full. Delete some files from it first.", L"Папка images заполнена. Сначала удалите из неё часть файлов." },
    { L"Couldn't copy the image into the app's \"images\" folder. Is the folder read-only?", L"Не удалось скопировать изображение в папку images. Возможно, запись в неё запрещена." },
    { L"Could not start hotkey capture.", L"Не удалось начать назначение клавиши." },
    { L"Hotkey", L"Горячая клавиша" },
    { L"This key needs Ctrl, Alt, Shift or Win. F1-F12, Insert, Home, End, Page Up, Page Down, Pause and the numpad also work on their own.", L"Эту клавишу можно назначить только вместе с Ctrl, Alt, Shift или Win. Без них работают F1-F12, Insert, Home, End, Page Up, Page Down, Pause и цифровой блок." },
    { L"PNG Image", L"Изображение PNG" },
    { L"Programmatic Shape", L"Фигура" },
    { L"Launch the app when you sign in. Applied when you press Save.", L"Запускать программу при входе в Windows. Применяется после нажатия «Сохранить»." },
    { L"Show the crosshair when the app starts.", L"Показывать прицел сразу после запуска программы." },
    { L"Move the overlay to the monitor that contains the active window.", L"Переносить прицел на монитор с активным окном." },
    { L"Turn off click-through so you can drag the overlay.", L"Прицел перестаёт пропускать клики, и его можно перетащить." },
    { L"Hide the crosshair while the right mouse button is held.", L"Скрывать прицел, пока зажата правая кнопка мыши." },
    { L"Delay in milliseconds before hiding after RMB press.", L"Через сколько миллисекунд после нажатия скрывать прицел." },
    { L"Layers are drawn with shapes only. To see them, set Mode to Programmatic Shape on the Appearance page.", L"Слои рисуются только с фигурами. Чтобы увидеть их, выберите режим «Фигура» на странице «Внешний вид»." },
    { L"New profile name", L"Имя нового профиля" },
    { L"Choose a profile to overwrite, or type a name below and press \"Save as new\".", L"Выберите профиль для перезаписи или введите имя ниже и нажмите «Сохранить как новый»." },
    { L"Save profile", L"Сохранение профиля" },
    { L"Type a name for the new profile first.", L"Сначала введите имя нового профиля." },
    { L"Profile names can't contain [ or ].", L"В имени профиля нельзя использовать [ и ]." },
    { L"Profile \"", L"Профиль \"" },
    { L"\" already exists. Overwrite it?", L"\" уже есть. Перезаписать?" },
    { L"Delete profile \"", L"Удалить профиль \"" },
    { L"\"?\n\nThis can't be undone.", L"\"?\n\nОтменить это нельзя." },
    { L"Delete profile", L"Удаление профиля" },
    { L"PNG crosshairs can't be shared as a code.", L"PNG-прицелом нельзя поделиться с помощью кода." },
    { L"Copied: ", L"Скопировано: " },
    { L"Couldn't access the clipboard. Try again.", L"Буфер обмена недоступен. Попробуйте ещё раз." },
    { L"Crosshair applied. Press Save to keep it.", L"Прицел применён. Нажмите «Сохранить», чтобы оставить его." },
    { L"No valid crosshair code in the clipboard.", L"В буфере обмена нет правильного кода прицела." },
    { L"That shortcut is already used for \"", L"Это сочетание уже назначено: \"" },
    { L" is already taken by another application, so it won't work.\n\nPick a different shortcut.", L" уже занято другой программой и работать не будет.\n\nВыберите другое сочетание." },
    { L"Reset the crosshair, behavior and hotkeys to defaults?\n\nPress Save to keep the reset, or Cancel to undo it.", L"Сбросить прицел, поведение и горячие клавиши?\n\nНажмите «Сохранить», чтобы оставить сброс, или «Отмена», чтобы вернуть всё назад." },
    { L"Reset to defaults", L"Сброс настроек" },
    { L"Couldn't change the \"Start with Windows\" setting.", L"Не удалось изменить автозапуск вместе с Windows." },
    { L"(not set)", L"(не задано)" },
    { L"  (in use)", L"  (занято)" },
    { L"Hide Overlay", L"Скрыть прицел" },
    { L"Show Overlay", L"Показать прицел" },
    { L"Settings", L"Настройки" },
    { L"Exit", L"Выход" },
    { L"Crosshair", L"Прицел" },
};

// English text -> current language. Unknown text is returned unchanged.
static const wchar_t* Tr(const wchar_t* en)
{
    if (g_langRu)
        for (const auto& s : kStrings)
            if (wcscmp(s.en, en) == 0) return s.ru;
    return en;
}

// Translates a dialog's title, labels and buttons in place, from either language.
static void TranslateTree(HWND root)
{
    auto one = [](HWND h, LPARAM) -> BOOL {
        wchar_t cls[32] = {}, text[256] = {};
        GetClassNameW(h, cls, 32);
        if (_wcsicmp(cls, L"Static") && _wcsicmp(cls, L"Button") && wcscmp(cls, L"#32770")) return TRUE;
        if (!GetWindowTextW(h, text, 256)) return TRUE;
        for (const auto& s : kStrings) {
            if (wcscmp(s.en, text) && wcscmp(s.ru, text)) continue;
            if (wcscmp(g_langRu ? s.ru : s.en, text)) SetWindowTextW(h, g_langRu ? s.ru : s.en);
            break;
        }
        return TRUE;
    };
    one(root, 0);
    EnumChildWindows(root, one, 0);
}

// built images loaded from resources
static std::vector<Bitmap*> g_images;
static std::vector<std::wstring> g_imageNames = { L"dot", L"cross", L"circle", L"ring", L"small_cross" };
// SHAPE mode
static std::vector<std::wstring> g_shapeNames = {
    L"Dot", L"Cross", L"Circle", L"Ring", L"Small Cross", L"Letter T", L"T-style cross (no top arm)"
};

// profiles (name -> Settings)
static std::vector<std::wstring> g_profileNames;

// hotkeys: store as UINT modifiers + UINT vk in config; runtime RegisterHotKey IDs
static const int HK_TOGGLE = 7001;
static const int HK_CYCLE = 7002;
static UINT g_toggle_mod = 0, g_toggle_vk = 0;
static const int HK_PROFILE = 7003;
static UINT g_cycle_mod = 0, g_cycle_vk = 0;
static UINT g_profile_mod = 0, g_profile_vk = 0; // next profile; unset by default
static std::wstring g_activeProfile;
static bool g_toggleRegOk = true, g_cycleRegOk = true, g_profileRegOk = true; // false = combo taken by another app

static COLORREF LerpColor(COLORREF a, COLORREF b, float t)
{
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    auto L = [&](int x, int y) { return (int)(x + (y - x) * t); };
    return RGB(L(GetRValue(a), GetRValue(b)), L(GetGValue(a), GetGValue(b)), L(GetBValue(a), GetBValue(b)));
}

static void FillRoundRectCrisp(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border)
{
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 1 || h <= 1) return;
    int rad = min(radius * 2, min(w, h));
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

// Soft AA roundrect — mem DC already cleared with parent color
static void FillRoundRectGdi(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border)
{
    FillRoundRectCrisp(hdc, rc, radius, fill, border);
}

static COLORREF ButtonClearColor(HWND hwnd, int id)
{
    if (id == IDC_NAV_APPEARANCE || id == IDC_NAV_LAYERS || id == IDC_NAV_BEHAVIOR || id == IDC_NAV_PROFILES)
        return kColSidebar;
    if (id == IDC_COLOR_BUTTON || id == IDC_OUTLINE_COLOR ||
        (id >= IDC_PRESET_COLOR0 && id <= IDC_PRESET_COLOR5))
        return kColSurface;
    if (id == IDC_PREVIEW_ACTUAL || id == IDC_PREVIEW_FIT || id == IDC_PREVIEW_BG)
        return kColBg;
    HWND p = hwnd ? GetParent(hwnd) : NULL;
    for (int i = 0; i < kTabCount; ++i) {
        if (p && p == g_hSettingsTabs[i])
            return kColSurface;
    }
    // Settings shell Save/Cancel sit on window bg; modals use surface fill
    if (p == g_hSettingsDlg && (id == IDOK || id == IDCANCEL))
        return kColBg;
    return kColSurface;
}

static void HideComboDropButton(HWND hCombo);
static LRESULT CALLBACK ComboChromeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

static void ApplyWindowRoundRgn(HWND hwnd, int radius)
{
    if (!hwnd) return;
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    const int w = wr.right - wr.left;
    const int h = wr.bottom - wr.top;
    if (w <= 1 || h <= 1) return;
    int rad = min(radius * 2, min(w, h));
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, rad, rad);
    SetWindowRgn(hwnd, rgn, TRUE);
}

static void ApplyWindowEllipseRgn(HWND hwnd)
{
    if (!hwnd) return;
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    const int w = wr.right - wr.left;
    const int h = wr.bottom - wr.top;
    if (w <= 1 || h <= 1) return;
    HRGN rgn = CreateEllipticRgn(0, 0, w + 1, h + 1);
    SetWindowRgn(hwnd, rgn, TRUE);
}

static void SuppressComboChromeChrome(HWND hCombo)
{
    if (!hCombo) return;
    SetWindowTheme(hCombo, L"", L"");
    LONG style = GetWindowLongW(hCombo, GWL_STYLE);
    style &= ~(WS_BORDER | WS_DLGFRAME);
    SetWindowLongW(hCombo, GWL_STYLE, style);
    LONG_PTR ex = GetWindowLongPtrW(hCombo, GWL_EXSTYLE);
    if (ex & (WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE)) {
        SetWindowLongPtrW(hCombo, GWL_EXSTYLE,
            ex & ~(WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE));
    }
    EnumChildWindows(hCombo, [](HWND child, LPARAM) -> BOOL {
        ShowWindow(child, SW_HIDE);
        MoveWindow(child, 0, 0, 0, 0, FALSE);
        return TRUE;
    }, 0);
    ApplyWindowRoundRgn(hCombo, Ui(12));
    SetWindowPos(hCombo, NULL, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

static void HideComboDropButton(HWND hCombo)
{
    if (!hCombo) return;
    SuppressComboChromeChrome(hCombo);
    if (GetPropW(hCombo, L"ComboChrome")) return;
    WNDPROC prev = (WNDPROC)SetWindowLongPtrW(hCombo, GWLP_WNDPROC, (LONG_PTR)ComboChromeProc);
    SetPropW(hCombo, L"ComboOldProc", (HANDLE)prev);
    SetPropW(hCombo, L"ComboChrome", (HANDLE)1);
}

// Closed combo = one continuous rounded field; arrow inside; no system frame
static LRESULT CALLBACK ComboChromeProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    WNDPROC old = (WNDPROC)GetPropW(hwnd, L"ComboOldProc");
    auto paintFieldChrome = [&](HDC hdc) {
        EnsureUiBrushes();
        RECT rc; GetClientRect(hwnd, &rc);
        const bool dropped = SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0) != 0;

        // Parent tab surface under rounded field (no rectangular frame)
        HBRUSH erase = CreateSolidBrush(kColSurface);
        FillRect(hdc, &rc, erase);
        DeleteObject(erase);

        // Single continuous rounded body — chevron lives inside (also while list is open)
        FillRoundRectCrisp(hdc, rc, Ui(12), kColSurface2, kColSurface2);

        wchar_t text[256] = {};
        int sel = (int)SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
        if (sel >= 0)
            SendMessageW(hwnd, CB_GETLBTEXT, sel, (LPARAM)text);
        else
            GetWindowTextW(hwnd, text, 256);
        const bool hint = !text[0] && GetDlgCtrlID(hwnd) == IDC_PROFILE_COMBO;
        if (hint) StringCchCopyW(text, 256, Tr(L"Choose a profile"));

        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, IsWindowEnabled(hwnd) && !hint ? kColText : kColMuted);
        HFONT oldF = (HFONT)SelectObject(hdc, g_fontUi ? g_fontUi : GetStockObject(DEFAULT_GUI_FONT));
        RECT tr = rc;
        tr.left += Ui(12);
        tr.right -= Ui(28);
        DrawTextW(hdc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, oldF);

        const int cx = rc.right - Ui(14);
        const int cy = (rc.top + rc.bottom) / 2;
        HPEN ap = CreatePen(PS_SOLID, max(1, Ui(2)), kColMuted);
        HGDIOBJ oap = SelectObject(hdc, ap);
        if (dropped) {
            MoveToEx(hdc, cx - Ui(4), cy + Ui(2), NULL);
            LineTo(hdc, cx, cy - Ui(2));
            LineTo(hdc, cx + Ui(4), cy + Ui(2));
        }
        else {
            MoveToEx(hdc, cx - Ui(4), cy - Ui(2), NULL);
            LineTo(hdc, cx, cy + Ui(2));
            LineTo(hdc, cx + Ui(4), cy - Ui(2));
        }
        SelectObject(hdc, oap);
        DeleteObject(ap);
    };
    switch (msg) {
    case WM_PAINT:
    {
        // Never let system paint the field — list popup is a separate HWND
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paintFieldChrome(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_NCPAINT:
        return 0;
    case WM_NCCALCSIZE:
        if (wParam) return 0; // client == window, no system border band
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_KEYDOWN:
    case WM_KEYUP:
    {
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam)
                         : DefWindowProcW(hwnd, msg, wParam, lParam);
        EnumChildWindows(hwnd, [](HWND child, LPARAM) -> BOOL {
            ShowWindow(child, SW_HIDE);
            MoveWindow(child, 0, 0, 0, 0, FALSE);
            return TRUE;
        }, 0);
        InvalidateRect(hwnd, NULL, FALSE);
        return lr;
    }
    case WM_SIZE:
    case WM_WINDOWPOSCHANGED:
    {
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam)
                         : DefWindowProcW(hwnd, msg, wParam, lParam);
        EnumChildWindows(hwnd, [](HWND child, LPARAM) -> BOOL {
            ShowWindow(child, SW_HIDE);
            MoveWindow(child, 0, 0, 0, 0, FALSE);
            return TRUE;
        }, 0);
        ApplyWindowRoundRgn(hwnd, 12);
        InvalidateRect(hwnd, NULL, FALSE);
        return lr;
    }
    case WM_PRINTCLIENT:
        paintFieldChrome((HDC)wParam);
        return 0;
    case WM_NCDESTROY:
        RemovePropW(hwnd, L"ComboOldProc");
        RemovePropW(hwnd, L"ComboChrome");
        break;
    default:
        break;
    }
    return old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HANDLE g_fontMem[3] = {};

static void LoadBundledFonts()
{
    auto load = [](int resId) -> HANDLE {
        HRSRC hrs = FindResourceW(g_hInst, MAKEINTRESOURCEW(resId), RT_RCDATA);
        if (!hrs) return NULL;
        HGLOBAL hg = LoadResource(g_hInst, hrs);
        if (!hg) return NULL;
        void* p = LockResource(hg);
        DWORD n = SizeofResource(g_hInst, hrs);
        if (!p || !n) return NULL;
        DWORD installed = 0;
        return AddFontMemResourceEx(p, n, 0, &installed);
    };
    g_fontMem[0] = load(IDR_FONT_INTER_REG);
    g_fontMem[1] = load(IDR_FONT_INTER_MED);
    g_fontMem[2] = load(IDR_FONT_INTER_SB);
}

static bool IsOwnCheckId(int id)
{
    return id == IDC_SHOWONSTART || id == IDC_FOLLOW || id == IDC_EDITMODE ||
        id == IDC_RIGHTHIDE || id == IDC_OUTLINE_CHECK || id == IDC_AUTOSTART ||
        id == IDC_DOT_CHECK || id == IDC_DOT_OUTLINE || id == IDC_CIRCLE_CHECK || id == IDC_CIRCLE_OUTLINE;
}

static bool IsSectionId(int id)
{
    return (id >= IDC_SEC_SHAPE && id <= IDC_SEC_HOTKEY2) ||
        (id >= IDC_SEC_DOT && id <= IDC_SEC_LANG);
}

static bool IsValueLabelId(int id)
{
    return id == IDC_SIZE_LABEL || id == IDC_THICK_LABEL || id == IDC_GAP_LABEL ||
        id == IDC_OPACITY_LABEL || id == IDC_OUTLINE_LABEL || id == IDC_RMB_DELAY_LABEL ||
        id == IDC_HOTKEY_TOGGLE_DISP || id == IDC_HOTKEY_CYCLE_DISP || id == IDC_HOTKEY_PROFILE_DISP ||
        id == IDC_DOT_SIZE_LABEL || id == IDC_CIRCLE_RADIUS_LABEL || id == IDC_CIRCLE_THICK_LABEL;
}

static bool GetOwnCheck(HWND h)
{
    return h && GetWindowLongPtrW(h, GWLP_USERDATA) != 0;
}

static void SetOwnCheck(HWND h, bool on)
{
    if (!h) return;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)(on ? 1 : 0));
    InvalidateRect(h, NULL, FALSE);
}

static void ApplyUiTheme(bool dark)
{
    g_uiThemeDark = dark;
    // SaaS charcoal + coral — depth via tone shift, not strokes; not teal/purple/brown
    const COLORREF accent = RGB(232, 93, 76);      // #E85D4C
    const COLORREF accentDim = RGB(201, 74, 59);   // #C94A3B
    const COLORREF accentHot = RGB(255, 122, 106); // #FF7A6A
    if (dark) {
        P.bg          = RGB(20, 20, 24);   // #141418
        P.sidebar     = RGB(16, 16, 20);   // #101014
        P.surface     = RGB(30, 30, 36);   // #1E1E24
        P.surface2    = RGB(42, 42, 50);   // #2A2A32
        P.border      = RGB(46, 46, 54);   // #2E2E36 — near-invisible
        P.text        = RGB(244, 244, 245);
        P.muted       = RGB(154, 154, 163);
        P.sideText    = RGB(244, 244, 245);
        P.sideMuted   = RGB(130, 130, 140);
        P.accent      = accent;
        P.accentDim   = accentDim;
        P.accentHot   = accentHot;
        P.onPrimary   = RGB(255, 255, 255);
        P.focus       = accent;
        // Preview always dark for readable crosshair
        P.previewBg   = RGB(16, 16, 20);
        P.previewCell = RGB(42, 42, 50);
        P.danger      = RGB(248, 113, 113);
        P.track       = RGB(42, 42, 50);
        P.trackFill   = accent;
        P.thumb       = RGB(255, 255, 255);
        P.navHover    = RGB(26, 26, 32);
        P.ghostHot    = RGB(90, 90, 100);
    }
    else {
        P.bg          = RGB(244, 244, 246); // #F4F4F6
        P.sidebar     = RGB(16, 16, 20);    // dark brand column
        P.surface     = RGB(255, 255, 255);
        P.surface2    = RGB(238, 238, 241); // #EEEEF1
        P.border      = RGB(226, 226, 232);
        P.text        = RGB(28, 28, 32);
        P.muted       = RGB(110, 110, 120);
        P.sideText    = RGB(244, 244, 245);
        P.sideMuted   = RGB(154, 154, 163);
        P.accent      = accent;
        P.accentDim   = accentDim;
        P.accentHot   = accentHot;
        P.onPrimary   = RGB(255, 255, 255);
        P.focus       = accent;
        P.previewBg   = RGB(16, 16, 20);
        P.previewCell = RGB(42, 42, 50);
        P.danger      = RGB(220, 38, 38);
        P.track       = RGB(226, 226, 232);
        P.trackFill   = accent;
        P.thumb       = RGB(255, 255, 255);
        P.navHover    = RGB(26, 26, 32);
        P.ghostHot    = RGB(160, 160, 168);
    }

    auto kill = [](HBRUSH& b) { if (b) { DeleteObject(b); b = NULL; } };
    kill(g_brPanelDark);
    kill(g_brPanelLight);
    kill(g_brEditDark);
    kill(g_brEditLight);
    kill(g_brPreviewBg);
    kill(g_brSidebar);
    kill(g_brAccent);

    g_brPanelDark = CreateSolidBrush(P.bg);
    g_brPanelLight = CreateSolidBrush(P.surface);
    g_brEditDark = CreateSolidBrush(P.surface2);
    g_brEditLight = CreateSolidBrush(P.surface2);
    g_brPreviewBg = CreateSolidBrush(P.previewBg);
    g_brSidebar = CreateSolidBrush(P.sidebar);
    g_brAccent = CreateSolidBrush(P.accent);

    if (SetPreferredAppMode) {
        SetPreferredAppMode(dark ? PreferredAppMode::ForceDark : PreferredAppMode::ForceLight);
    }
}

static void RefreshOpenUiChrome()
{
    if (!g_hSettingsDlg || !IsWindow(g_hSettingsDlg)) return;
    ApplySettingsWindowChrome(g_hSettingsDlg, g_uiThemeDark);
    ThemeControlTree(g_hSettingsDlg);
    for (int i = 0; i < kTabCount; ++i) {
        if (g_hSettingsTabs[i] && IsWindow(g_hSettingsTabs[i])) {
            TryEnableWin11Styling(g_hSettingsTabs[i], g_uiThemeDark);
            ThemeControlTree(g_hSettingsTabs[i]);
            InvalidateRect(GetDlgItem(g_hSettingsTabs[i], IDC_THEME_DARK), NULL, FALSE);
            InvalidateRect(GetDlgItem(g_hSettingsTabs[i], IDC_THEME_LIGHT), NULL, FALSE);
            // Font/theme can reset edit formatting — re-center + re-square
            LayoutOffsetEdits(g_hSettingsTabs[i]);
            StyleSectionLabels(g_hSettingsTabs[i]);
        }
    }
    if (g_hSettingsDlg) {
        LayoutSquarePresets(g_hSettingsDlg);
        UpdateColorRailVisibility(g_hSettingsDlg);
    }
    RedrawWindow(g_hSettingsDlg, NULL, NULL,
        RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static int Ui(int designPx)
{
    return MulDiv(designPx, MulDiv(g_uiDpi, g_uiFit1000, 1000), 96);
}

static int GetWindowDpiSafe(HWND hwnd)
{
    using Fn = UINT(WINAPI*)(HWND);
    static Fn pGetDpiForWindow = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE u = GetModuleHandleW(L"user32.dll");
        if (u) pGetDpiForWindow = (Fn)GetProcAddress(u, "GetDpiForWindow");
    }
    if (hwnd && pGetDpiForWindow) {
        UINT d = pGetDpiForWindow(hwnd);
        if (d) return (int)d;
    }
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

static void ReleaseUiFonts()
{
    if (g_fontUi) { DeleteObject(g_fontUi); g_fontUi = NULL; }
    if (g_fontUiBold) { DeleteObject(g_fontUiBold); g_fontUiBold = NULL; }
    if (g_fontUiSmall) { DeleteObject(g_fontUiSmall); g_fontUiSmall = NULL; }
    if (g_fontHeading) { DeleteObject(g_fontHeading); g_fontHeading = NULL; }
}

static void ScaleChildrenRecursive(HWND parent, float s)
{
    if (!parent || fabsf(s - 1.f) < 0.01f) return;
    std::vector<HWND> children;
    for (HWND c = GetWindow(parent, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
        children.push_back(c);
    for (HWND child : children) {
        wchar_t cls[64] = {};
        GetClassNameW(child, cls, 64);
        // Never touch ComboBox internals — scaling them breaks the field chrome
        if (_wcsicmp(cls, L"ComboBox") != 0)
            ScaleChildrenRecursive(child, s);
        RECT r{};
        GetWindowRect(child, &r);
        MapWindowPoints(nullptr, parent, (LPPOINT)&r, 2);
        const int x = (int)lroundf(r.left * s);
        const int y = (int)lroundf(r.top * s);
        const int w = max(1, (int)lroundf((r.right - r.left) * s));
        const int h = max(1, (int)lroundf((r.bottom - r.top) * s));
        SetWindowPos(child, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static bool UiSkipLayoutHwnd(HWND hwnd)
{
    if (!hwnd) return true;
    HWND parent = GetParent(hwnd);
    if (!parent) return false;
    wchar_t pc[64] = {};
    GetClassNameW(parent, pc, 64);
    // ComboBox / ComboBoxEx own edit+button children — leave them alone
    if (_wcsicmp(pc, L"ComboBox") == 0 || _wcsicmp(pc, L"ComboBoxEx32") == 0)
        return true;
    return false;
}

static void UpsertDesignRect(HWND hwnd, HWND parent, int x, int y, int w, int h)
{
    for (auto& e : g_uiDesignRects) {
        if (e.hwnd == hwnd) {
            e.parent = parent;
            e.x = x; e.y = y; e.w = w; e.h = h;
            return;
        }
    }
    g_uiDesignRects.push_back({ hwnd, parent, x, y, w, h });
}

static void CaptureDesignSubtree(HWND parent, bool positionsAreDesign)
{
    if (!parent) return;
    const int inv = positionsAreDesign ? 1000 : max(1, g_uiAppliedFit1000);
    for (HWND c = GetWindow(parent, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (UiSkipLayoutHwnd(c)) continue;
        RECT r{};
        GetWindowRect(c, &r);
        MapWindowPoints(nullptr, parent, (LPPOINT)&r, 2);
        const int x = MulDiv(r.left, 1000, inv);
        const int y = MulDiv(r.top, 1000, inv);
        const int w = MulDiv(max(1, r.right - r.left), 1000, inv);
        const int h = MulDiv(max(1, r.bottom - r.top), 1000, inv);
        UpsertDesignRect(c, parent, x, y, w, h);

        wchar_t cls[64] = {};
        GetClassNameW(c, cls, 64);
        if (_wcsicmp(cls, L"ComboBox") == 0 || _wcsicmp(cls, L"ComboBoxEx32") == 0)
            continue;
        CaptureDesignSubtree(c, positionsAreDesign);
    }
}

static void ForgetDesignSubtree(HWND root)
{
    if (!root) return;
    std::vector<HWND> kill;
    kill.push_back(root);
    if (IsWindow(root)) {
        for (size_t i = 0; i < kill.size(); ++i) {
            for (HWND c = GetWindow(kill[i], GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
                kill.push_back(c);
        }
    }
    g_uiDesignRects.erase(
        std::remove_if(g_uiDesignRects.begin(), g_uiDesignRects.end(),
            [&](const UiDesignRect& e) {
                for (HWND k : kill) if (e.hwnd == k) return true;
                return !e.hwnd || !IsWindow(e.hwnd);
            }),
        g_uiDesignRects.end());
}

// Always layout from design×scale — no cumulative relative rescale drift.
static void ApplyDesignLayout(int fit1000, bool noRedraw)
{
    if (fit1000 < 550) fit1000 = 550;
    if (fit1000 > 2000) fit1000 = 2000;
    g_uiFit1000 = fit1000;
    g_uiAppliedFit1000 = fit1000;
    if (g_uiDesignRects.empty()) return;

    g_uiScaling = true;
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (noRedraw ? SWP_NOREDRAW : 0);
    HDWP hdwp = BeginDeferWindowPos((int)g_uiDesignRects.size());
    if (hdwp) {
        for (const auto& e : g_uiDesignRects) {
            if (!e.hwnd || !e.parent || !IsWindow(e.hwnd) || !IsWindow(e.parent))
                continue;
            HDWP next = DeferWindowPos(hdwp, e.hwnd, nullptr,
                MulDiv(e.x, fit1000, 1000),
                MulDiv(e.y, fit1000, 1000),
                max(1, MulDiv(e.w, fit1000, 1000)),
                max(1, MulDiv(e.h, fit1000, 1000)),
                flags);
            if (next) hdwp = next;
        }
        EndDeferWindowPos(hdwp);
    }
    else {
        for (const auto& e : g_uiDesignRects) {
            if (!e.hwnd || !e.parent || !IsWindow(e.hwnd) || !IsWindow(e.parent))
                continue;
            SetWindowPos(e.hwnd, nullptr,
                MulDiv(e.x, fit1000, 1000),
                MulDiv(e.y, fit1000, 1000),
                max(1, MulDiv(e.w, fit1000, 1000)),
                max(1, MulDiv(e.h, fit1000, 1000)),
                flags);
        }
    }
    g_uiScaling = false;
}

static void GetMonitorWorkArea(HWND hwnd, RECT* out)
{
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (mon && GetMonitorInfoW(mon, &mi))
        *out = mi.rcWork;
    else
        SystemParametersInfoW(SPI_GETWORKAREA, 0, out, 0);
}

static void CenterWindowOnWorkArea(HWND dlg)
{
    RECT wa{}, rc{};
    GetMonitorWorkArea(dlg, &wa);
    GetWindowRect(dlg, &rc);
    const int ww = rc.right - rc.left;
    const int hh = rc.bottom - rc.top;
    const int x = wa.left + (wa.right - wa.left - ww) / 2;
    const int y = wa.top + (wa.bottom - wa.top - hh) / 2;
    SetWindowPos(dlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

static void EnableSettingsChromeButtons(HWND dlg)
{
    if (!dlg) return;
    LONG style = GetWindowLongW(dlg, GWL_STYLE);
    style &= ~WS_THICKFRAME;          // not user-resizable
    style |= WS_MAXIMIZEBOX | WS_SYSMENU | WS_CAPTION;
    SetWindowLongW(dlg, GWL_STYLE, style);
    SetWindowPos(dlg, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

static void RefreshSettingsUiAfterScale(HWND dlg)
{
    if (!dlg) return;
    ThemeControlTree(dlg);
    if (g_fontUiSmall) {
        SendDlgItemMessageW(dlg, IDC_PREVIEW_TITLE, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
        SendDlgItemMessageW(dlg, IDC_FOOTER_HINT, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
        SendDlgItemMessageW(dlg, IDC_OUTLINE_COLOR_LBL, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
    }
    if (g_fontUiBold)
        SendDlgItemMessageW(dlg, IDC_COLOR_TITLE, WM_SETFONT, (WPARAM)g_fontUiBold, TRUE);

    if (HWND prev = GetDlgItem(dlg, IDC_PREVIEW))
        ShowWindow(prev, SW_SHOW);
    if (HWND pt = GetDlgItem(dlg, IDC_PREVIEW_TITLE))
        ShowWindow(pt, SW_SHOW);

    if (g_hCurrentTab) {
        // Keep adaptive placement — do NOT PositionTabPage (it fights fill layout)
        HWND host = GetDlgItem(dlg, IDC_CONTENT_HOST);
        if (host) {
            RECT hr{};
            GetWindowRect(host, &hr);
            MapWindowPoints(nullptr, dlg, (LPPOINT)&hr, 2);
            SetWindowPos(g_hCurrentTab, HWND_TOP,
                hr.left, hr.top, max(1, hr.right - hr.left), max(1, hr.bottom - hr.top),
                SWP_NOACTIVATE);
            const UiDesignRect* hostDr = FindDesignRect(host);
            const int designW = hostDr ? hostDr->w : 380;
            StretchTabChildrenToWidth(g_hCurrentTab, g_uiFit1000, designW, max(1, hr.right - hr.left));
        }
        ApplyScaledComboMetrics(g_hCurrentTab);
        LayoutOffsetEdits(g_hCurrentTab);
        StyleSectionLabels(g_hCurrentTab);
        ThemeControlTree(g_hCurrentTab);
    }
    LayoutSquarePresets(dlg);
    UpdateColorRailVisibility(dlg);
    RedrawWindow(dlg, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void ApplySettingsContentScale(HWND dlg, int newFit1000, bool resizeShell)
{
    if (!dlg) return;
    if (newFit1000 < 550) newFit1000 = 550;
    if (newFit1000 > 2000) newFit1000 = 2000;

    ApplyDesignLayout(newFit1000, false);

    if (resizeShell && g_uiDesignOuterW > 0 && g_uiDesignOuterH > 0) {
        g_uiScaling = true;
        SetWindowPos(dlg, nullptr, 0, 0,
            MulDiv(g_uiDesignOuterW, newFit1000, 1000),
            MulDiv(g_uiDesignOuterH, newFit1000, 1000),
            SWP_NOMOVE | SWP_NOZORDER);
        g_uiScaling = false;
    }
}

static const UiDesignRect* FindDesignRect(HWND hwnd)
{
    for (const auto& e : g_uiDesignRects) {
        if (e.hwnd == hwnd) return &e;
    }
    return nullptr;
}

static bool SettingsFillMode(HWND dlg)
{
    if (!dlg) return false;
    if (IsZoomed(dlg)) return true;
    RECT wa{}, crc{};
    GetMonitorWorkArea(dlg, &wa);
    GetClientRect(dlg, &crc);
    const int ww = max(1, wa.right - wa.left);
    const int wh = max(1, wa.bottom - wa.top);
    const int cw = max(1, crc.right - crc.left);
    const int ch = max(1, crc.bottom - crc.top);
    // Popup maximize sometimes won't set ZOOMED — treat near-fullscreen client as fill
    return (cw >= MulDiv(ww, 82, 100) && ch >= MulDiv(wh, 75, 100));
}

static void PlaceHwnd(HWND hwnd, int x, int y, int w, int h)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    SetWindowPos(hwnd, nullptr, x, y, max(1, w), max(1, h), SWP_NOZORDER | SWP_NOACTIVATE);
}

static void StretchTabChildrenToWidth(HWND tab, int fit, int designTabW, int tabW)
{
    if (!tab) return;
    const int scaledTabW = max(1, MulDiv(designTabW, fit, 1000));
    const int margin = MulDiv(16, fit, 1000);
    const int oldInner = max(1, scaledTabW - 2 * margin);
    // Very wide windows: keep rows readable instead of stretching them across the screen
    const int newInner = min(max(1, tabW - 2 * margin), MulDiv(oldInner, 17, 10));
    for (const auto& e : g_uiDesignRects) {
        if (!e.hwnd || e.parent != tab) continue;
        int x = MulDiv(e.x, fit, 1000);
        int y = MulDiv(e.y, fit, 1000);
        int w = max(1, MulDiv(e.w, fit, 1000));
        int h = max(1, MulDiv(e.h, fit, 1000));
        if (newInner != oldInner) {
            auto mapX = [&](int v) { return v >= margin ? margin + MulDiv(v - margin, newInner, oldInner) : v; };
            const SliderDef* def = FindSliderDef(GetDlgCtrlID(e.hwnd));
            if (def && def->edit == GetDlgCtrlID(e.hwnd)) {
                x = mapX(x + w) - w; // number boxes stay over the right end of their slider
            }
            else {
                x = mapX(x);
                if (e.w >= designTabW * 40 / 100)
                    w = max(1, MulDiv(e.w, newInner, max(1, designTabW - 32)));
            }
        }
        PlaceHwnd(e.hwnd, x, y, w, h);
    }
}

// Windowed: uniform scale (centered if client is larger).
// Fill/maximize: real 3-column layout — sidebar | expanding content | preview rail.
static void ApplyAdaptiveSettingsLayout(HWND dlg)
{
    if (!dlg || g_uiDesignClientW <= 0 || g_uiDesignClientH <= 0) return;
    if (g_uiDesignRects.empty()) return;

    RECT crc{};
    GetClientRect(dlg, &crc);
    const int cw = max(1, crc.right - crc.left);
    const int ch = max(1, crc.bottom - crc.top);
    g_uiFillMode = SettingsFillMode(dlg);

    HWND hHost = GetDlgItem(dlg, IDC_CONTENT_HOST);
    HWND hPreview = GetDlgItem(dlg, IDC_PREVIEW);
    HWND hPrevTitle = GetDlgItem(dlg, IDC_PREVIEW_TITLE);
    HWND hFooter = GetDlgItem(dlg, IDC_FOOTER_HINT);
    HWND hOk = GetDlgItem(dlg, IDOK);
    HWND hCancel = GetDlgItem(dlg, IDCANCEL);
    const UiDesignRect* hostDr = FindDesignRect(hHost);
    const UiDesignRect* prevDr = FindDesignRect(hPreview);
    const int hostDesignX = hostDr ? hostDr->x : 168;
    const int hostDesignW = hostDr ? hostDr->w : 380;
    const int hostDesignY = hostDr ? hostDr->y : 20;
    const int hostDesignH = hostDr ? hostDr->h : 420;
    const int prevDesignW = prevDr ? prevDr->w : 200;
    const int prevDesignH = prevDr ? prevDr->h : 200;

    g_uiScaling = true;

    if (!g_uiFillMode) {
        int fit = min(MulDiv(cw, 1000, g_uiDesignClientW), MulDiv(ch, 1000, g_uiDesignClientH));
        if (fit < 550) fit = 550;
        if (fit > 2000) fit = 2000;
        g_uiFit1000 = fit;
        g_uiAppliedFit1000 = fit;
        g_uiFillSideW = MulDiv(hostDesignX, fit, 1000);
        const int contentW = MulDiv(g_uiDesignClientW, fit, 1000);
        const int contentH = MulDiv(g_uiDesignClientH, fit, 1000);
        const int ox = max(0, (cw - contentW) / 2);
        const int oy = max(0, (ch - contentH) / 2);
        for (const auto& e : g_uiDesignRects) {
            if (!e.hwnd || e.parent != dlg) continue;
            PlaceHwnd(e.hwnd,
                MulDiv(e.x, fit, 1000) + ox,
                MulDiv(e.y, fit, 1000) + oy,
                MulDiv(e.w, fit, 1000),
                MulDiv(e.h, fit, 1000));
        }
        if (g_hCurrentTab) {
            PlaceHwnd(g_hCurrentTab,
                MulDiv(hostDesignX, fit, 1000) + ox,
                MulDiv(hostDesignY, fit, 1000) + oy,
                MulDiv(hostDesignW, fit, 1000),
                MulDiv(hostDesignH, fit, 1000));
            StretchTabChildrenToWidth(g_hCurrentTab, fit, hostDesignW, MulDiv(hostDesignW, fit, 1000));
        }
        g_uiScaling = false;
        return;
    }

    // ---- FILL / MAXIMIZE: use the whole client ----
    int fit = MulDiv(ch, 900, g_uiDesignClientH); // ~90% of height scale — readable
    if (fit < 700) fit = 700;
    if (fit > 1350) fit = 1350;
    // Keep a usable content column on narrow-ish maximizes
    int sideW = MulDiv(hostDesignX, fit, 1000);
    int pad = MulDiv(20, fit, 1000);
    int prevCol = MulDiv(prevDesignW + 40, fit, 1000);
    if (prevCol < MulDiv(220, fit, 1000)) prevCol = MulDiv(220, fit, 1000);
    if (prevCol > cw * 34 / 100) prevCol = max(MulDiv(200, fit, 1000), cw * 28 / 100);
    int hostW = cw - sideW - prevCol - pad;
    if (hostW < MulDiv(300, fit, 1000)) {
        // Reduce preview column so content stays usable
        prevCol = max(MulDiv(200, fit, 1000), cw - sideW - MulDiv(320, fit, 1000) - pad);
        hostW = cw - sideW - prevCol - pad;
    }
    g_uiFit1000 = fit;
    g_uiAppliedFit1000 = fit;
    g_uiFillSideW = sideW;

    const int top = pad;
    const int bot = MulDiv(52, fit, 1000);
    const int hostH = max(MulDiv(200, fit, 1000), ch - top - bot);
    const int hostX = sideW;
    const int hostY = top;
    const int prevX = cw - prevCol + pad / 2;
    const int prevInnerW = max(MulDiv(160, fit, 1000), prevCol - pad);
    int prevSize = min(prevInnerW, MulDiv(prevDesignH, fit, 1000));
    // Grow preview on tall screens, but keep room for color rail + buttons
    const int prevMax = hostH * 55 / 100;
    if (prevSize < prevMax) prevSize = min(prevInnerW, prevMax);

    // Sidebar nav — keep design-relative positions inside sidebar strip
    const int navIds[] = { IDC_NAV_APPEARANCE, IDC_NAV_LAYERS, IDC_NAV_BEHAVIOR, IDC_NAV_PROFILES };
    for (int id : navIds) {
        HWND h = GetDlgItem(dlg, id);
        const UiDesignRect* dr = FindDesignRect(h);
        if (!dr) continue;
        PlaceHwnd(h,
            MulDiv(dr->x, fit, 1000),
            MulDiv(dr->y, fit, 1000),
            min(sideW - MulDiv(24, fit, 1000), MulDiv(dr->w, fit, 1000)),
            MulDiv(dr->h, fit, 1000));
    }

    // Content host + tab
    PlaceHwnd(hHost, hostX, hostY, hostW, hostH);
    if (g_hCurrentTab) {
        PlaceHwnd(g_hCurrentTab, hostX, hostY, hostW, hostH);
        StretchTabChildrenToWidth(g_hCurrentTab, fit, hostDesignW, hostW);
    }

    // Preview column
    int prevTop = hostY + MulDiv(22, fit, 1000);
    int bx = prevX + prevSize;
    for (int id : { IDC_PREVIEW_BG, IDC_PREVIEW_FIT, IDC_PREVIEW_ACTUAL }) {
        HWND b = GetDlgItem(dlg, id);
        const UiDesignRect* dr = FindDesignRect(b);
        if (!dr) continue;
        const int bw = MulDiv(dr->w, fit, 1000), bh = MulDiv(dr->h, fit, 1000);
        bx -= bw;
        PlaceHwnd(b, bx, hostY, bw, bh);
        bx -= MulDiv(6, fit, 1000);
        prevTop = max(prevTop, hostY + bh + MulDiv(8, fit, 1000));
    }
    PlaceHwnd(hPrevTitle, prevX, hostY + MulDiv(6, fit, 1000), max(1, bx - prevX), MulDiv(16, fit, 1000));
    PlaceHwnd(hPreview, prevX, prevTop, prevSize, prevSize);

    // Footer under content card
    PlaceHwnd(hFooter, hostX + MulDiv(10, fit, 1000), ch - bot + MulDiv(22, fit, 1000),
        max(1, hostW - MulDiv(20, fit, 1000)), MulDiv(16, fit, 1000));

    // Save / Cancel — bottom-right of the window
    const UiDesignRect* okDr = FindDesignRect(hOk);
    const int btnW = MulDiv(okDr ? okDr->w : 120, fit, 1000);
    const int btnH = MulDiv(36, fit, 1000);
    const int btnY = ch - bot + MulDiv(8, fit, 1000);
    PlaceHwnd(hCancel, cw - pad - btnW, btnY, btnW, btnH);
    PlaceHwnd(hOk, cw - pad - btnW * 2 - MulDiv(10, fit, 1000), btnY, btnW, btnH);

    // Color / outline controls — LayoutColorRail will park them under preview
    // Give them a temporary place in the preview column so they aren't left at (0,0)
    const int colorIds[] = {
        IDC_COLOR_TITLE, IDC_COLOR_BUTTON,
        IDC_PRESET_COLOR0, IDC_PRESET_COLOR1, IDC_PRESET_COLOR2,
        IDC_PRESET_COLOR3, IDC_PRESET_COLOR4, IDC_PRESET_COLOR5,
        IDC_OUTLINE_COLOR_LBL, IDC_OUTLINE_COLOR
    };
    for (int id : colorIds) {
        HWND h = GetDlgItem(dlg, id);
        if (!h) continue;
        PlaceHwnd(h, prevX, hostY + prevSize + MulDiv(30, fit, 1000), MulDiv(24, fit, 1000), MulDiv(24, fit, 1000));
    }

    g_uiScaling = false;
}

// Scale / reflow UI to the current client (windowed or maximized).
static void FitSettingsToClient(HWND dlg)
{
    if (!dlg || g_uiDesignClientW <= 0 || g_uiDesignClientH <= 0) return;
    ApplyAdaptiveSettingsLayout(dlg);
    FinalizeSettingsScaleFonts(dlg);
}

static void FinalizeSettingsScaleFonts(HWND dlg)
{
    ReleaseUiFonts();
    EnsureUiBrushes();
    RefreshSettingsUiAfterScale(dlg);
}

// Auto-fit to monitor so the full layout (incl. preview) stays readable and on-screen.
static void InitSettingsUiScale(HWND dlg)
{
    if (!dlg) return;
    g_uiDpi = GetWindowDpiSafe(dlg);
    g_uiDesignRects.clear();

    EnableSettingsChromeButtons(dlg);

    RECT rc{}, crc{};
    GetWindowRect(dlg, &rc);
    GetClientRect(dlg, &crc);
    g_uiDesignOuterW = max(1, rc.right - rc.left);
    g_uiDesignOuterH = max(1, rc.bottom - rc.top);
    g_uiDesignClientW = max(1, crc.right - crc.left);
    g_uiDesignClientH = max(1, crc.bottom - crc.top);
    g_uiAppliedFit1000 = 1000;
    g_uiFit1000 = 1000;

    CaptureDesignSubtree(dlg, true);

    RECT wa{};
    GetMonitorWorkArea(dlg, &wa);
    // Leave margin so nothing clips under taskbar / edges
    const int maxW = MulDiv(max(1, wa.right - wa.left), 88, 100);
    const int maxH = MulDiv(max(1, wa.bottom - wa.top), 88, 100);
    float s = min((float)maxW / (float)g_uiDesignOuterW, (float)maxH / (float)g_uiDesignOuterH);
    if (s > 1.f) s = 1.f;          // never upscale past design in windowed mode
    if (s < 0.62f) s = 0.62f;      // keep text readable on small screens

    const int fit = (int)lroundf(s * 1000.f);
    ApplySettingsContentScale(dlg, fit, true);
    FinalizeSettingsScaleFonts(dlg);
    CenterWindowOnWorkArea(dlg);
}

// Modal children (color picker / hotkey) — one-shot scale to match settings UI.
static void ScaleDialogToCurrentUiFit(HWND dlg)
{
    if (!dlg) return;
    g_uiDpi = GetWindowDpiSafe(dlg);
    ReleaseUiFonts();
    EnsureUiBrushes();

    const float s = g_uiFit1000 / 1000.f;
    if (fabsf(s - 1.f) >= 0.01f) {
        ScaleChildrenRecursive(dlg, s);
        RECT rc{};
        GetWindowRect(dlg, &rc);
        SetWindowPos(dlg, nullptr, 0, 0,
            max(1, (int)lroundf((rc.right - rc.left) * s)),
            max(1, (int)lroundf((rc.bottom - rc.top) * s)),
            SWP_NOMOVE | SWP_NOZORDER);
    }
    CenterWindowOnWorkArea(dlg);
}

static void ResetUiFitScale()
{
    g_uiFit1000 = 1000;
    g_uiAppliedFit1000 = 1000;
    g_uiDesignOuterW = 0;
    g_uiDesignOuterH = 0;
    g_uiDesignClientW = 0;
    g_uiDesignClientH = 0;
    g_uiScaling = false;
    g_uiFillMode = false;
    g_uiFillSideW = 0;
    g_uiDesignRects.clear();
    ReleaseUiFonts();
}

static void EnsureUiBrushes()
{
    if (!g_brPanelDark)
        ApplyUiTheme(g_uiThemeDark);

    auto makeFont = [](int px, int weight, const wchar_t* face) -> HFONT {
        HFONT hf = CreateFontW(px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS, face);
        if (!hf) return NULL;
        LOGFONTW lf{};
        if (GetObjectW(hf, sizeof(lf), &lf) == sizeof(lf)) {
            if (_wcsicmp(lf.lfFaceName, face) != 0) {
                if (_wcsnicmp(lf.lfFaceName, L"Inter", 5) != 0) {
                    DeleteObject(hf);
                    return NULL;
                }
            }
        }
        return hf;
    };
    const int bodyPx = -max(8, Ui(13));
    const int smallPx = -max(7, Ui(11));
    const int headPx = -max(12, Ui(22));
    if (!g_fontUi) {
        g_fontUi = makeFont(bodyPx, 500, L"Inter");
        if (!g_fontUi) g_fontUi = makeFont(bodyPx, FW_NORMAL, L"Inter Medium");
        if (!g_fontUi) g_fontUi = makeFont(bodyPx, FW_NORMAL, L"Segoe UI");
    }
    if (!g_fontUiBold) {
        g_fontUiBold = makeFont(bodyPx, 600, L"Inter");
        if (!g_fontUiBold) g_fontUiBold = makeFont(bodyPx, FW_NORMAL, L"Inter SemiBold");
        if (!g_fontUiBold) g_fontUiBold = makeFont(bodyPx, FW_SEMIBOLD, L"Segoe UI Semibold");
    }
    if (!g_fontUiSmall) {
        g_fontUiSmall = makeFont(smallPx, 400, L"Inter");
        if (!g_fontUiSmall) g_fontUiSmall = makeFont(smallPx, FW_NORMAL, L"Segoe UI");
    }
    if (!g_fontHeading) {
        g_fontHeading = makeFont(headPx, 600, L"Inter");
        if (!g_fontHeading) g_fontHeading = makeFont(headPx, FW_NORMAL, L"Inter SemiBold");
        if (!g_fontHeading) g_fontHeading = makeFont(headPx, FW_SEMIBOLD, L"Segoe UI Semibold");
    }
}

// CRITICAL: dialog units must use MapDialogRect (dialog font), NOT GetDialogBaseUnits.
// Wrong conversion made the painted sidebar wider/narrower than controls → footer cutout.
static void MapDlgU(HWND dlg, RECT* rc)
{
    if (dlg) MapDialogRect(dlg, rc);
    else {
        rc->left = MulDiv(rc->left, LOWORD(GetDialogBaseUnits()), 4);
        rc->right = MulDiv(rc->right, LOWORD(GetDialogBaseUnits()), 4);
        rc->top = MulDiv(rc->top, HIWORD(GetDialogBaseUnits()), 8);
        rc->bottom = MulDiv(rc->bottom, HIWORD(GetDialogBaseUnits()), 8);
    }
    // Apply work-area fit so DLU-mapped chrome stays aligned with scaled controls
    if (g_uiFit1000 != 1000) {
        rc->left = MulDiv(rc->left, g_uiFit1000, 1000);
        rc->right = MulDiv(rc->right, g_uiFit1000, 1000);
        rc->top = MulDiv(rc->top, g_uiFit1000, 1000);
        rc->bottom = MulDiv(rc->bottom, g_uiFit1000, 1000);
    }
}

static int SidebarWidthPx(HWND dlg)
{
    if (g_uiFillMode && g_uiFillSideW > 0)
        return g_uiFillSideW;
    RECT u = { 0, 0, kSidebarDlgU, 1 };
    MapDlgU(dlg, &u);
    return u.right;
}

static int DlguToPxX(int dlgUnits)
{
    // Legacy fallback only — prefer MapDlgU / SidebarWidthPx with a dialog HWND
    return MulDiv(dlgUnits, LOWORD(GetDialogBaseUnits()), 4);
}
static int DlguToPxY(int dlgUnits)
{
    return MulDiv(dlgUnits, HIWORD(GetDialogBaseUnits()), 8);
}

static LRESULT CALLBACK AnimButtonProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto it = g_btnAnim.find(hwnd);
    if (it == g_btnAnim.end())
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    BtnAnimState& st = it->second;

    switch (msg) {
    case WM_ERASEBKGND: {
        EnsureUiBrushes();
        RECT rc; GetClientRect(hwnd, &rc);
        HBRUSH br = CreateSolidBrush(ButtonClearColor(hwnd, GetDlgCtrlID(hwnd)));
        FillRect((HDC)wParam, &rc, br);
        DeleteObject(br);
        return TRUE;
    }
    case WM_MOUSEMOVE:
        if (!st.tracking) {
            TRACKMOUSEEVENT tme = { sizeof(tme) };
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            st.tracking = true;
        }
        if (st.hover < 1.f) {
            st.hover = 1.f;
            st.hoverTarget = 1.f;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        st.tracking = false;
        st.hover = 0.f;
        st.hoverTarget = 0.f;
        InvalidateRect(hwnd, NULL, FALSE);
        break;
    case WM_TIMER:
        KillTimer(hwnd, wParam);
        return 0;
    case WM_NCDESTROY:
        KillTimer(hwnd, 77);
        {
            WNDPROC old = st.oldProc;
            g_btnAnim.erase(it);
            if (old) return CallWindowProcW(old, hwnd, msg, wParam, lParam);
        }
        return 0;
    default:
        break;
    }
    return CallWindowProcW(st.oldProc, hwnd, msg, wParam, lParam);
}

static void PaintCustomSlider(HWND hwnd, SliderState& st)
{
    RECT rc; GetClientRect(hwnd, &rc);
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, max(1, rc.right), max(1, rc.bottom));
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(kColSurface);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);

    const int trackH = max(3, Ui(5));
    const int cy = (rc.top + rc.bottom) / 2;
    const int inset = Ui(10);
    RECT track = { rc.left + inset, cy - trackH / 2, rc.right - inset, cy + trackH / 2 };
    FillRoundRectCrisp(mem, track, max(2, Ui(3)), kColTrack, kColTrack);

    float t = 0.f;
    if (st.maxv > st.minv)
        t = (float)(st.pos - st.minv) / (float)(st.maxv - st.minv);
    int fillR = track.left + (int)((track.right - track.left) * t + 0.5f);
    if (st.pos > st.minv) {
        RECT fill = track;
        fill.right = max(fill.left + Ui(6), fillR);
        FillRoundRectCrisp(mem, fill, max(2, Ui(3)), kColTrackFill, kColTrackFill);
    }

    const int thumbR = (st.dragging || st.hover) ? Ui(8) : Ui(7);
    int tx = track.left + (int)((track.right - track.left) * t + 0.5f);
    if (tx < track.left) tx = track.left;
    if (tx > track.right) tx = track.right;

    if (GetFocus() == hwnd) {
        // Keyboard focus halo
        const int r = thumbR + max(2, Ui(2));
        HBRUSH hb = CreateSolidBrush(LerpColor(kColSurface, kColAccent, 0.4f));
        HGDIOBJ ob = SelectObject(mem, hb);
        HGDIOBJ op = SelectObject(mem, GetStockObject(NULL_PEN));
        Ellipse(mem, tx - r, cy - r, tx + r + 1, cy + r + 1);
        SelectObject(mem, ob);
        SelectObject(mem, op);
        DeleteObject(hb);
    }

    // Pure GDI ellipse — no GDI+ alloc per paint (keeps drag snappy)
    HBRUSH thumbBr = CreateSolidBrush(kColThumb);
    HPEN ring = CreatePen(PS_SOLID, max(1, Ui(2)), kColAccent);
    HGDIOBJ oldBr = SelectObject(mem, thumbBr);
    HGDIOBJ oldPen = SelectObject(mem, ring);
    Ellipse(mem, tx - thumbR, cy - thumbR, tx + thumbR, cy + thumbR);
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(thumbBr);
    DeleteObject(ring);

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static int SliderPosFromX(HWND hwnd, SliderState& st, int x)
{
    RECT rc; GetClientRect(hwnd, &rc);
    int left = rc.left + Ui(10), right = rc.right - Ui(10);
    float t = (float)(x - left) / (float)max(1, right - left);
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    return st.minv + (int)((st.maxv - st.minv) * t + 0.5f);
}

static LRESULT CALLBACK CustomSliderProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto it = g_sliders.find(hwnd);
    if (it == g_sliders.end())
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    SliderState& st = it->second;

    switch (msg) {
    case TBM_SETRANGE:
        st.minv = (int)LOWORD(lParam);
        st.maxv = (int)HIWORD(lParam);
        if (st.pos < st.minv) st.pos = st.minv;
        if (st.pos > st.maxv) st.pos = st.maxv;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case TBM_SETPOS:
        st.pos = (int)lParam;
        if (st.pos < st.minv) st.pos = st.minv;
        if (st.pos > st.maxv) st.pos = st.maxv;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case TBM_GETPOS:
        return st.pos;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        PaintCustomSlider(hwnd, st);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        SetCapture(hwnd);
        st.dragging = true;
        st.hover = true;
        st.pos = SliderPosFromX(hwnd, st, GET_X_LPARAM(lParam));
        InvalidateRect(hwnd, NULL, FALSE);
        SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, st.pos), (LPARAM)hwnd);
        return 0;
    case WM_MOUSEMOVE: {
        if (!st.hover && !st.dragging) {
            TRACKMOUSEEVENT tme = { sizeof(tme) };
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            st.hover = true;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        // Safety: button released while captured but UP missed (lost focus / leave)
        if (st.dragging && (wParam & MK_LBUTTON) == 0) {
            st.dragging = false;
            st.hover = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, st.pos), (LPARAM)hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (st.dragging) {
            st.pos = SliderPosFromX(hwnd, st, GET_X_LPARAM(lParam));
            InvalidateRect(hwnd, NULL, FALSE);
            SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, st.pos), (LPARAM)hwnd);
        }
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        if (st.dragging || GetCapture() == hwnd) {
            st.dragging = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, st.pos), (LPARAM)hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
    case WM_MOUSEWHEEL: {
        const int step = max(1, (st.maxv - st.minv) / 200); // 1 for everything except the ms delay
        int d = 0;
        if (msg == WM_MOUSEWHEEL) {
            // Precision touchpads send fractions of a notch
            st.wheel += GET_WHEEL_DELTA_WPARAM(wParam);
            d = st.wheel / WHEEL_DELTA * step;
            st.wheel %= WHEEL_DELTA;
            if (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) d *= 10;
        }
        else switch (wParam) {
            case VK_RIGHT: case VK_UP: d = step; break;
            case VK_LEFT: case VK_DOWN: d = -step; break;
            case VK_PRIOR: d = step * 10; break;
            case VK_NEXT: d = -step * 10; break;
            case VK_HOME: d = st.minv - st.pos; break;
            case VK_END: d = st.maxv - st.pos; break;
            default: return CallWindowProcW(st.oldProc, hwnd, msg, wParam, lParam);
        }
        const int pos = max(st.minv, min(st.maxv, st.pos + d));
        if (pos != st.pos && !st.dragging) {
            st.pos = pos;
            InvalidateRect(hwnd, NULL, FALSE);
            SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, pos), (LPARAM)hwnd);
        }
        return 0;
    }
    case WM_SETFOCUS:
        InvalidateRect(hwnd, NULL, FALSE);
        break;
    case WM_CAPTURECHANGED:
        if (st.dragging) {
            st.dragging = false;
            SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, st.pos), (LPARAM)hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (!st.dragging) {
            st.hover = false;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_KILLFOCUS:
        if (st.dragging) {
            st.dragging = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            SendMessageW(GetParent(hwnd), WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, st.pos), (LPARAM)hwnd);
        }
        InvalidateRect(hwnd, NULL, FALSE);
        break;
    case WM_TIMER:
        KillTimer(hwnd, wParam);
        return 0;
    case WM_NCDESTROY:
        if (GetCapture() == hwnd) ReleaseCapture();
        KillTimer(hwnd, 78);
        {
            WNDPROC old = st.oldProc;
            g_sliders.erase(it);
            if (old) return CallWindowProcW(old, hwnd, msg, wParam, lParam);
        }
        return 0;
    default:
        break;
    }
    if (msg == WM_PRINTCLIENT || msg == WM_NCPAINT)
        return 0;
    return CallWindowProcW(st.oldProc, hwnd, msg, wParam, lParam);
}

static void AttachPremiumControls(HWND root)
{
    if (!root) return;
    EnumChildWindows(root, [](HWND h, LPARAM) -> BOOL {
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        LONG style = GetWindowLongW(h, GWL_STYLE);

        if (_wcsicmp(cls, L"msctls_trackbar32") == 0) {
            if (g_sliders.find(h) == g_sliders.end()) {
                SliderState st;
                st.oldProc = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)CustomSliderProc);
                st.minv = 0; st.maxv = 100; st.pos = 0;
                g_sliders[h] = st;
                SetWindowTheme(h, L"", L"");
                InvalidateRect(h, NULL, TRUE);
            }
        }
        else if (_wcsicmp(cls, L"Button") == 0 && (style & BS_TYPEMASK) == BS_OWNERDRAW) {
            if (g_btnAnim.find(h) == g_btnAnim.end()) {
                BtnAnimState st;
                st.oldProc = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)AnimButtonProc);
                g_btnAnim[h] = st;
            }
            const int id = GetDlgCtrlID(h);
            const bool colorSwatch = (id == IDC_COLOR_BUTTON || id == IDC_OUTLINE_COLOR ||
                (id >= IDC_PRESET_COLOR0 && id <= IDC_PRESET_COLOR5));
            const bool isNav = (id == IDC_NAV_APPEARANCE || id == IDC_NAV_LAYERS || id == IDC_NAV_BEHAVIOR || id == IDC_NAV_PROFILES);
            const bool isCheck = IsOwnCheckId(id);
            if (colorSwatch)
                ApplyWindowEllipseRgn(h);
            else if (!isNav && !isCheck)
                ApplyWindowRoundRgn(h, 8);
        }
        return TRUE;
    }, 0);
}

static void ThemeControlTree(HWND root)
{
    if (!root) return;
    EnumChildWindows(root, [](HWND h, LPARAM) -> BOOL {
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        // Empty theme on Edit/Combo — system DarkMode_CFD paints muddy gray that breaks our palette
        if (_wcsicmp(cls, L"Edit") == 0 || _wcsicmp(cls, L"ComboBox") == 0) {
            SetWindowTheme(h, L"", L"");
            LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
            if (ex & WS_EX_CLIENTEDGE) {
                SetWindowLongPtrW(h, GWL_EXSTYLE, ex & ~WS_EX_CLIENTEDGE);
                SetWindowPos(h, NULL, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
            }
            if (_wcsicmp(cls, L"ComboBox") == 0)
                HideComboDropButton(h);
        }
        else if (_wcsicmp(cls, L"msctls_trackbar32") != 0) {
            SetWindowTheme(h, g_uiThemeDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        }

        if (g_fontUi) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontUi, TRUE);
        return TRUE;
    }, 0);
    AttachPremiumControls(root);
}

static void CenterOffsetFormatRect(HWND h)
{
    if (!h) return;
    EnsureUiBrushes();
    TEXTMETRICW tm = {};
    HDC hdc = GetDC(h);
    HFONT old = (HFONT)SelectObject(hdc, g_fontUi ? g_fontUi : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(hdc, &tm);
    SelectObject(hdc, old);
    ReleaseDC(h, hdc);
    RECT fr{};
    GetClientRect(h, &fr);
    // Full width so ES_CENTER actually centers; pad vertically
    int padY = max(0, (fr.bottom - fr.top - tm.tmHeight) / 2);
    fr.top += padY;
    fr.bottom = fr.top + tm.tmHeight;
    SendMessageW(h, EM_SETRECT, 0, (LPARAM)&fr);
}

static LRESULT CALLBACK OffsetEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    WNDPROC old = (WNDPROC)GetPropW(hwnd, L"OffsetOldProc");
    switch (msg) {
    case WM_PAINT:
    {
        // Custom paint when unfocused OR hex field (hex must stay centered even while selected)
        if (GetDlgCtrlID(hwnd) == IDC_COLOR_HEX || GetFocus() != hwnd) {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc; GetClientRect(hwnd, &rc);
            HBRUSH bg = CreateSolidBrush(kColSurface2);
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);
            HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
            HGDIOBJ op = SelectObject(hdc, pen);
            HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(hdc, op);
            SelectObject(hdc, ob);
            DeleteObject(pen);
            wchar_t buf[64] = {};
            GetWindowTextW(hwnd, buf, 64);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, kColText);
            HFONT useF = (GetDlgCtrlID(hwnd) == IDC_COLOR_HEX && g_fontUiBold) ? g_fontUiBold
                : (g_fontUi ? g_fontUi : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            HFONT oldF = (HFONT)SelectObject(hdc, useF);
            DrawTextW(hdc, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, oldF);
            EndPaint(hwnd, &ps);
            return 0;
        }
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
        HDC hdc = GetDC(hwnd);
        RECT rc; GetClientRect(hwnd, &rc);
        HPEN pen = CreatePen(PS_SOLID, 1, kColAccent); // focused
        HGDIOBJ op = SelectObject(hdc, pen);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(hdc, op);
        SelectObject(hdc, ob);
        DeleteObject(pen);
        ReleaseDC(hwnd, hdc);
        return lr;
    }
    case WM_KEYDOWN:
    case WM_MOUSEWHEEL:
    {
        const int id = GetDlgCtrlID(hwnd);
        if (id == IDC_COLOR_HEX) break;
        if (msg == WM_KEYDOWN && wParam != VK_UP && wParam != VK_DOWN) break;
        if (const SliderDef* def = FindSliderDef(id)) {
            SendDlgItemMessageW(GetParent(hwnd), def->slider, msg, wParam, lParam);
        }
        else {
            const bool up = msg == WM_KEYDOWN ? wParam == VK_UP : GET_WHEEL_DELTA_WPARAM(wParam) > 0;
            const int v = (int)GetDlgItemInt(GetParent(hwnd), id, NULL, TRUE) + (up ? 1 : -1);
            SetDlgItemInt(GetParent(hwnd), id, (UINT)v, TRUE);
        }
        SendMessageW(hwnd, EM_SETSEL, 0, -1);
        return 0;
    }
    case WM_SETFOCUS:
    {
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
        CenterOffsetFormatRect(hwnd);
        InvalidateRect(hwnd, NULL, TRUE);
        return lr;
    }
    case WM_KILLFOCUS:
    {
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
        InvalidateRect(hwnd, NULL, TRUE);
        return lr;
    }
    case WM_SETTEXT:
    case WM_SETFONT:
    {
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : 0;
        CenterOffsetFormatRect(hwnd);
        InvalidateRect(hwnd, NULL, TRUE);
        return lr;
    }
    case WM_SIZE:
    {
        LRESULT lr = old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
        CenterOffsetFormatRect(hwnd);
        return lr;
    }
    case WM_NCDESTROY:
        RemovePropW(hwnd, L"OffsetOldProc");
        break;
    default:
        break;
    }
    return old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

static RECT g_colorRailCard = {};

static void LayoutColorRail(HWND settings)
{
    if (!settings) return;
    HWND prev = GetDlgItem(settings, IDC_PREVIEW);
    if (!prev) return;

    RECT pr{};
    GetWindowRect(prev, &pr);
    MapWindowPoints(NULL, settings, (LPPOINT)&pr, 2);

    const int padX = Ui(16);
    const int padTop = Ui(14);
    const int padBot = Ui(16);
    const int sw = Ui(24);
    const int gap = Ui(8);
    const bool shapeMode = (g_set.mode == Mode::SHAPE);
    const bool outlineOn = AnyOutline(g_set);

    if (!shapeMode) {
        g_colorRailCard = {}; // images keep their own colors: no card at all
        return;
    }

    const int cardL = pr.left;
    const int cardR = pr.right;
    const int cardT = pr.bottom + Ui(14);
    const int x0 = cardL + padX;
    int y = cardT + padTop;
    int contentBottom = y;

    auto place = [&](int id, int x, int yy, int w, int h) {
        HWND hwnd = GetDlgItem(settings, id);
        if (!hwnd) return;
        SetWindowPos(hwnd, NULL, x, yy, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        contentBottom = max(contentBottom, yy + h);
    };

    place(IDC_COLOR_TITLE, x0, y, cardR - cardL - 2 * padX, Ui(18));
    y += Ui(22);

    if (shapeMode) {
        place(IDC_COLOR_BUTTON, x0, y, sw, sw);
        ApplyWindowEllipseRgn(GetDlgItem(settings, IDC_COLOR_BUTTON));
        int px = x0 + sw + Ui(10);
        const int ids[6] = {
            IDC_PRESET_COLOR0, IDC_PRESET_COLOR1, IDC_PRESET_COLOR2,
            IDC_PRESET_COLOR3, IDC_PRESET_COLOR4, IDC_PRESET_COLOR5
        };
        for (int i = 0; i < 6; ++i) {
            place(ids[i], px, y, sw, sw);
            ApplyWindowEllipseRgn(GetDlgItem(settings, ids[i]));
            px += sw + gap;
        }
        y += sw + Ui(12);
    }

    if (outlineOn) {
        place(IDC_OUTLINE_COLOR_LBL, x0, y, cardR - cardL - 2 * padX, Ui(16));
        y += Ui(20);
        place(IDC_OUTLINE_COLOR, x0, y, sw, sw);
        ApplyWindowEllipseRgn(GetDlgItem(settings, IDC_OUTLINE_COLOR));
        y += sw + Ui(4);
    }

    g_colorRailCard = { cardL, cardT, cardR, max(y, contentBottom) + padBot };
    InvalidateRect(settings, &g_colorRailCard, FALSE);
}

static void LayoutSquarePresets(HWND hDlg)
{
    HWND shell = hDlg;
    if (hDlg && GetParent(hDlg) == g_hSettingsDlg)
        shell = g_hSettingsDlg;
    if (!shell) shell = hDlg;
    if (shell == g_hSettingsDlg || (shell && GetDlgItem(shell, IDC_PREVIEW)))
        LayoutColorRail(shell);
}

static void UpdateColorRailVisibility(HWND settings)
{
    if (!settings) return;
    const bool shapeMode = (g_set.mode == Mode::SHAPE);
    const bool outlineOn = AnyOutline(g_set);

    RECT oldCard = g_colorRailCard;

    auto show = [&](int id, bool vis) {
        HWND h = GetDlgItem(settings, id);
        if (h) ShowWindow(h, vis ? SW_SHOW : SW_HIDE);
    };
    show(IDC_COLOR_TITLE, shapeMode);
    show(IDC_COLOR_BUTTON, shapeMode);
    for (int i = 0; i < 6; ++i)
        show(IDC_PRESET_COLOR0 + i, shapeMode);
    EnableWindow(GetDlgItem(settings, IDC_COLOR_BUTTON), shapeMode ? TRUE : FALSE);

    show(IDC_OUTLINE_COLOR_LBL, outlineOn);
    show(IDC_OUTLINE_COLOR, outlineOn);

    LayoutColorRail(settings);
    if (oldCard.right > oldCard.left)
        InvalidateRect(settings, &oldCard, FALSE);
    InvalidateRect(settings, &g_colorRailCard, FALSE);
    InvalidateRect(settings, NULL, FALSE);
}

static void LayoutOffsetEdits(HWND hDlg)
{
    if (!hDlg) return;
    EnsureUiBrushes();
    TEXTMETRICW tm = {};
    HDC hdc = GetDC(hDlg);
    HFONT old = (HFONT)SelectObject(hdc, g_fontUi ? g_fontUi : GetStockObject(DEFAULT_GUI_FONT));
    GetTextMetricsW(hdc, &tm);
    SelectObject(hdc, old);
    ReleaseDC(hDlg, hdc);
    // Tight height ≈ font — single-line EDIT top-aligns in tall boxes
    const int hEdit = tm.tmHeight + Ui(8);

    auto fix = [&](int id) {
        HWND h = GetDlgItem(hDlg, id);
        if (!h) return;
        SetWindowTheme(h, L"", L"");
        LONG style = GetWindowLongW(h, GWL_STYLE);
        style |= ES_CENTER;
        style &= ~WS_BORDER;
        SetWindowLongW(h, GWL_STYLE, style);
        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if (ex & WS_EX_CLIENTEDGE)
            SetWindowLongPtrW(h, GWL_EXSTYLE, ex & ~WS_EX_CLIENTEDGE);

        RECT r; GetWindowRect(h, &r);
        MapWindowPoints(NULL, hDlg, (LPPOINT)&r, 2);
        int cy = (r.top + r.bottom) / 2;
        int w = FindSliderDef(id) ? r.right - r.left : max(Ui(52), r.right - r.left);
        SetWindowPos(h, NULL, r.left, cy - hEdit / 2, w, hEdit,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
        CenterOffsetFormatRect(h);

        if (!GetPropW(h, L"OffsetOldProc")) {
            WNDPROC prev = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)OffsetEditProc);
            SetPropW(h, L"OffsetOldProc", (HANDLE)prev);
        }
        InvalidateRect(h, NULL, TRUE);
    };
    fix(IDC_OFFSETX_EDIT);
    fix(IDC_OFFSETY_EDIT);
    for (const auto& d : kSliders) fix(d.edit);
}

static void StyleSectionLabels(HWND hDlg)
{
    if (!hDlg) return;
    if (HWND h = GetDlgItem(hDlg, IDC_PAGE_TITLE)) {
        if (g_fontHeading) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontHeading, TRUE);
        else if (g_fontUiBold) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontUiBold, TRUE);
    }
    if (HWND h = GetDlgItem(hDlg, IDC_PAGE_SUBTITLE)) {
        if (g_fontUiSmall) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
    }
    const int secs[] = {
        IDC_SEC_SHAPE, IDC_SEC_DIMS, IDC_SEC_POS, IDC_SEC_OUTLINE,
        IDC_SEC_THEME, IDC_SEC_OPTS, IDC_SEC_PROFILE, IDC_SEC_HOTKEY1, IDC_SEC_HOTKEY2,
        IDC_SEC_DOT, IDC_SEC_CIRCLE, IDC_SEC_HOTKEY3, IDC_SEC_SHARE, IDC_SEC_LANG
    };
    for (int id : secs) {
        HWND h = GetDlgItem(hDlg, id);
        if (!h) continue;
        if (g_fontUiBold) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontUiBold, TRUE);
    }
    // Field labels (Mode, Size, …) — small muted caps-feel
    EnumChildWindows(hDlg, [](HWND h, LPARAM) -> BOOL {
        wchar_t cls[32] = {};
        GetClassNameW(h, cls, 32);
        if (_wcsicmp(cls, L"Static") != 0) return TRUE;
        int id = GetDlgCtrlID(h);
        if (id == IDC_PAGE_TITLE || id == IDC_PAGE_SUBTITLE) return TRUE;
        if (IsSectionId(id)) return TRUE;
        if (IsValueLabelId(id)) return TRUE;
        if (g_fontUiSmall) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
        return TRUE;
    }, 0);
}

static void UpdateNavSelection(HWND dlg, int index)
{
    g_settingsNav = index;
    InvalidateRect(GetDlgItem(dlg, IDC_NAV_APPEARANCE), NULL, FALSE);
    InvalidateRect(GetDlgItem(dlg, IDC_NAV_LAYERS), NULL, FALSE);
    InvalidateRect(GetDlgItem(dlg, IDC_NAV_BEHAVIOR), NULL, FALSE);
    InvalidateRect(GetDlgItem(dlg, IDC_NAV_PROFILES), NULL, FALSE);
}

static void PaintTabDecor(HWND hDlg, HDC hdc)
{
    // Opaque fill + subtle section hairlines (block rhythm like SaaS refs)
    if (!hDlg || !hdc) return;
    EnsureUiBrushes();
    RECT rc; GetClientRect(hDlg, &rc);
    FillRect(hdc, &rc, g_brPanelLight);

    auto hair = [&](int yU) {
        RECT u = { 16, yU, 364, yU + 1 };
        MapDlgU(hDlg, &u);
        if (HWND full = GetDlgItem(hDlg, IDC_PAGE_SUBTITLE)) {
            RECT r; GetWindowRect(full, &r); // a full-width row: follows the stretched layout
            MapWindowPoints(NULL, hDlg, (LPPOINT)&r, 2);
            u.left = r.left;
            u.right = r.right;
        }
        HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
        HGDIOBJ op = SelectObject(hdc, pen);
        MoveToEx(hdc, u.left, u.top, NULL);
        LineTo(hdc, u.right, u.top);
        SelectObject(hdc, op);
        DeleteObject(pen);
    };
    // Appearance section breaks (match resources.rc Y of section titles)
    if (GetDlgItem(hDlg, IDC_SEC_DIMS)) {
        hair(158);
        hair(268);
    }
    else if (GetDlgItem(hDlg, IDC_SEC_OPTS)) {
        hair(112);
    }
    else if (GetDlgItem(hDlg, IDC_SEC_HOTKEY1)) {
        hair(144);
        hair(288);
    }
    else if (GetDlgItem(hDlg, IDC_SEC_CIRCLE)) {
        hair(150);
        hair(262);
    }
}

static void PaintSettingsChrome(HWND dlg, HDC hdc)
{
    EnsureUiBrushes();
    RECT rc; GetClientRect(dlg, &rc);
    FillRect(hdc, &rc, g_brPanelDark);

    const int sideW = SidebarWidthPx(dlg);
    RECT side = rc;
    side.right = sideW;
    FillRect(hdc, &side, g_brSidebar);

    HWND host = GetDlgItem(dlg, IDC_CONTENT_HOST);
    if (host) {
        RECT hr; GetWindowRect(host, &hr);
        MapWindowPoints(NULL, dlg, (LPPOINT)&hr, 2);
        InflateRect(&hr, Ui(14), Ui(14));
        FillRoundRectGdi(hdc, hr, Ui(16), kColSurface, kColSurface);
    }

    // Color rail card — sized by LayoutColorRail so all swatches sit inside
    if (g_colorRailCard.right > g_colorRailCard.left && g_colorRailCard.bottom > g_colorRailCard.top) {
        // No border frame — solid rounded block only
        FillRoundRectGdi(hdc, g_colorRailCard, Ui(16), kColSurface, kColSurface);
    }

    // Soft rounded brand tile
    RECT logo = { Ui(22), Ui(24), Ui(52), Ui(54) };
    FillRoundRectGdi(hdc, logo, Ui(12), kColAccent, kColAccent);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColOnPrimary);
    HFONT oldF = (HFONT)SelectObject(hdc, g_fontUiBold ? g_fontUiBold : GetStockObject(DEFAULT_GUI_FONT));
    DrawTextW(hdc, L"C", -1, &logo, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SetTextColor(hdc, P.sideText);
    RECT brc = { Ui(62), Ui(24), sideW - Ui(12), Ui(54) };
    if (g_fontHeading) SelectObject(hdc, g_fontHeading);
    DrawTextW(hdc, L"Crosshair", -1, &brc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);
}

static void DrawOwnerCombo(DRAWITEMSTRUCT* dis)
{
    if (!dis || !dis->hwndItem) return;
    EnsureUiBrushes();
    const int bw = dis->rcItem.right - dis->rcItem.left;
    const int bh = dis->rcItem.bottom - dis->rcItem.top;
    if (bw <= 0 || bh <= 0) return;

    const bool selected = (dis->itemState & ODS_SELECTED) != 0;
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool isEdit = (dis->itemState & ODS_COMBOBOXEDIT) != 0 || dis->itemID == (UINT)-1;

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, bw, bh);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);
    RECT local = { 0, 0, bw, bh };

    COLORREF bg = kColSurface2;
    COLORREF fg = disabled ? kColMuted : kColText;
    if (selected && !isEdit) {
        bg = kColAccent;
        fg = kColOnPrimary;
    }
    else if (selected && isEdit) {
        // Focused closed field — soft accent wash, not Windows blue
        bg = LerpColor(kColSurface2, kColAccent, 0.22f);
    }

    HBRUSH br = CreateSolidBrush(bg);
    FillRect(mem, &local, br);
    DeleteObject(br);
    // Closed-field chrome (rounded + chevron) is painted by ComboChromeProc

    wchar_t text[256] = {};
    if (isEdit) {
        // Text also drawn by ComboChrome when closed; keep list-item path below
        int sel = (int)SendMessageW(dis->hwndItem, CB_GETCURSEL, 0, 0);
        if (sel >= 0)
            SendMessageW(dis->hwndItem, CB_GETLBTEXT, sel, (LPARAM)text);
        else
            GetWindowTextW(dis->hwndItem, text, 256);
    }
    else if (dis->itemID != (UINT)-1) {
        SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID, (LPARAM)text);
    }

    if (!isEdit) {
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, fg);
        HFONT oldF = (HFONT)SelectObject(mem, g_fontUi ? g_fontUi : GetStockObject(DEFAULT_GUI_FONT));
        RECT tr = local;
        tr.left += Ui(12);
        tr.right -= Ui(10);
        DrawTextW(mem, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mem, oldF);
    }

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, bw, bh, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void DrawOwnerButton(DRAWITEMSTRUCT* dis)
{
    if (!dis) return;
    EnsureUiBrushes();
    const int id = (int)dis->CtlID;
    const bool isNav = (id == IDC_NAV_APPEARANCE || id == IDC_NAV_LAYERS || id == IDC_NAV_BEHAVIOR || id == IDC_NAV_PROFILES);
    const bool selected =
        (id == IDC_NAV_APPEARANCE && g_settingsNav == 0) ||
        (id == IDC_NAV_BEHAVIOR && g_settingsNav == 1) ||
        (id == IDC_NAV_PROFILES && g_settingsNav == 2) ||
        (id == IDC_NAV_LAYERS && g_settingsNav == 3);
    const bool themeDarkBtn = (id == IDC_THEME_DARK);
    const bool themeLightBtn = (id == IDC_THEME_LIGHT);
    const bool themeSelected =
        (themeDarkBtn && g_uiThemeDark) || (themeLightBtn && !g_uiThemeDark) ||
        (id == IDC_LANG_EN && !g_langRu) || (id == IDC_LANG_RU && g_langRu) ||
        (id == IDC_PREVIEW_ACTUAL && !g_previewFit) || (id == IDC_PREVIEW_FIT && g_previewFit) ||
        (id == IDC_PREVIEW_BG && g_previewLight);
    const bool primary = (id == IDOK) || themeSelected;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool danger = (id == IDC_RESET_DEFAULTS || id == IDC_PROFILE_DELETE ||
        id == IDC_HOTKEY_TOGGLE_CLEAR || id == IDC_HOTKEY_CYCLE_CLEAR || id == IDC_HOTKEY_PROFILE_CLEAR);
    const bool colorSwatch = (id == IDC_COLOR_BUTTON || id == IDC_OUTLINE_COLOR ||
        (id >= IDC_PRESET_COLOR0 && id <= IDC_PRESET_COLOR5));

    float hover = 0.f;
    auto it = g_btnAnim.find(dis->hwndItem);
    if (it != g_btnAnim.end()) hover = it->second.hover;

    const int bw = dis->rcItem.right - dis->rcItem.left;
    const int bh = dis->rcItem.bottom - dis->rcItem.top;
    if (bw <= 0 || bh <= 0) return;

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, bw, bh);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);
    RECT local = { 0, 0, bw, bh };

    const bool isCheck = IsOwnCheckId(id);

    COLORREF clearCol = isCheck ? kColSurface : ButtonClearColor(dis->hwndItem, id);
    HBRUSH clearBr = CreateSolidBrush(clearCol);
    FillRect(mem, &local, clearBr);
    DeleteObject(clearBr);

    if (isCheck) {
        const bool checked = GetOwnCheck(dis->hwndItem);

        // Outline: pill switch — must not look like the color swatch
        if (id == IDC_OUTLINE_CHECK) {
            const int sw = min(bw - 2, Ui(42));
            const int sh = min(bh - 2, Ui(22));
            const int x = 1;
            const int y = (bh - sh) / 2;
            RECT trackRc = { x, y, x + sw, y + sh };
            COLORREF trackCol = checked ? kColAccent
                : (g_uiThemeDark ? kColSurface2 : RGB(210, 210, 216));
            if (hover > 0.3f && !checked) trackCol = kColBorder;
            FillRoundRectGdi(mem, trackRc, sh / 2, trackCol, trackCol);
            const int knob = sh - Ui(6);
            const int kx = checked ? (x + sw - knob - Ui(3)) : (x + Ui(3));
            const int ky = y + Ui(3);
            HBRUSH kb = CreateSolidBrush(RGB(255, 255, 255));
            HPEN kp = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
            HGDIOBJ ob = SelectObject(mem, kb);
            HGDIOBJ op = SelectObject(mem, kp);
            Ellipse(mem, kx, ky, kx + knob, ky + knob);
            SelectObject(mem, ob);
            SelectObject(mem, op);
            DeleteObject(kb);
            DeleteObject(kp);
            BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, bw, bh, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldBmp); DeleteObject(bmp); DeleteDC(mem);
            return;
        }

        const int box = Ui(18);
        const int y = (bh - box) / 2;
        const int x = Ui(2);
        RECT boxRc = { x, y, x + box, y + box };
        COLORREF fill = checked ? kColAccent : (g_uiThemeDark ? kColSurface2 : RGB(255, 255, 255));
        COLORREF bd = checked ? kColAccent : kColBorder;
        if (hover > 0.3f) bd = kColAccent;
        FillRoundRectGdi(mem, boxRc, Ui(4), fill, bd);
        if (checked) {
            HPEN pen = CreatePen(PS_SOLID, max(1, Ui(2)), kColOnPrimary);
            HGDIOBJ oldP = SelectObject(mem, pen);
            MoveToEx(mem, x + Ui(4), y + box / 2, NULL);
            LineTo(mem, x + box / 2 - 1, y + box - Ui(5));
            LineTo(mem, x + box - Ui(4), y + Ui(5));
            SelectObject(mem, oldP);
            DeleteObject(pen);
        }
        wchar_t text[128] = {};
        GetWindowTextW(dis->hwndItem, text, 128);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, kColText);
        HFONT oldF = (HFONT)SelectObject(mem, g_fontUi);
        RECT tr = { x + box + Ui(10), 0, bw, bh };
        DrawTextW(mem, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem, oldF);
        BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, bw, bh, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp); DeleteObject(bmp); DeleteDC(mem);
        return;
    }

    if (colorSwatch) {
        static const COLORREF kPresets[6] = {
            RGB(255, 255, 255), RGB(0, 255, 128), RGB(0, 200, 255),
            RGB(255, 60, 60), RGB(255, 200, 0), RGB(180, 100, 255)
        };
        COLORREF c = g_set.color;
        if (id == IDC_OUTLINE_COLOR) c = g_set.outlineColor;
        else if (id >= IDC_PRESET_COLOR0 && id <= IDC_PRESET_COLOR5)
            c = kPresets[id - IDC_PRESET_COLOR0];

        const bool isPreset = (id >= IDC_PRESET_COLOR0 && id <= IDC_PRESET_COLOR5);
        const bool selectedPreset = isPreset && (c == g_set.color);
        const bool isMain = (id == IDC_COLOR_BUTTON);
        const bool isOutlineSwatch = (id == IDC_OUTLINE_COLOR);

        COLORREF bd = kColBorder;
        if (selectedPreset || ((isMain || isOutlineSwatch) && hover > 0.3f)) bd = kColAccent;
        else if (hover > 0.3f) bd = kColSurface2;
        if (pressed) bd = kColAccent;

        if (isPreset || isOutlineSwatch || isMain) {
            // Window is already elliptical — fill full client with the color
            HBRUSH fillBr = CreateSolidBrush(c);
            HPEN pen = CreatePen(PS_SOLID, (selectedPreset || pressed || (isMain && hover > 0.3f)) ? 2 : 1,
                (selectedPreset || pressed) ? kColAccent : bd);
            HGDIOBJ ob = SelectObject(mem, fillBr);
            HGDIOBJ op = SelectObject(mem, pen);
            Ellipse(mem, 1, 1, bw - 1, bh - 1);
            SelectObject(mem, ob);
            SelectObject(mem, op);
            DeleteObject(fillBr);
            DeleteObject(pen);
        }
        else {
            FillRoundRectGdi(mem, local, Ui(8), c, bd);
        }

        BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, bw, bh, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp); DeleteObject(bmp); DeleteDC(mem);
        return;
    }

    COLORREF base = kColSurface;
    COLORREF hot = kColSurface2;
    COLORREF fg = kColText;
    if (isNav) {
        base = selected ? LerpColor(kColSidebar, kColAccent, 0.18f) : kColSidebar;
        hot = selected ? LerpColor(kColSidebar, kColAccent, 0.28f) : P.navHover;
        fg = selected ? P.sideText : P.sideMuted;
    }
    else if (primary) {
        base = kColAccent;
        hot = kColAccentHot;
        fg = kColOnPrimary;
    }
    else if (danger) {
        base = clearCol;
        hot = g_uiThemeDark ? RGB(48, 32, 38) : RGB(255, 240, 238);
        fg = kColDanger;
    }
    else {
        base = kColSurface2;
        hot = LerpColor(kColSurface2, kColBorder, 0.55f);
        fg = kColText;
    }

    COLORREF bg = LerpColor(base, hot, hover);
    if (pressed) bg = primary ? kColAccentDim : kColBorder;

    // Soft corners — not stadium pills on wide Save/Cancel
    const int rad = Ui(10);

    if (isNav) {
        RECT pill = { Ui(8), Ui(4), bw - Ui(8), bh - Ui(4) };
        FillRoundRectGdi(mem, pill, rad, bg, bg);
        if (selected) {
            RECT bar = { Ui(8), Ui(10), Ui(11), bh - Ui(10) };
            FillRoundRectGdi(mem, bar, Ui(2), kColAccent, kColAccent);
        }
    }
    else {
        // Full client roundrect — fill-only (no bright stroke frames)
        RECT rr = local;
        if (primary) {
            FillRoundRectGdi(mem, rr, rad, bg, bg);
        }
        else if (danger) {
            COLORREF bd = LerpColor(kColDanger, P.ghostHot, 1.f - hover);
            FillRoundRectGdi(mem, rr, rad, bg, bd);
        }
        else {
            FillRoundRectGdi(mem, rr, rad, bg, bg);
        }
    }

    wchar_t text[128] = {};
    GetWindowTextW(dis->hwndItem, text, 128);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, fg);
    HFONT oldF = (HFONT)SelectObject(mem, (selected || primary) ? g_fontUiBold : g_fontUi);
    if (isNav) {
        RECT tr = local;
        tr.left += Ui(26);
        DrawTextW(mem, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    else {
        DrawTextW(mem, text, -1, &local, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(mem, oldF);

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, bw, bh, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void RestoreSettingsDialogSnapshot()
{
    g_set = g_settingsSnapshot;
    g_toggle_mod = g_snapToggleMod;
    g_toggle_vk = g_snapToggleVk;
    g_cycle_mod = g_snapCycleMod;
    g_cycle_vk = g_snapCycleVk;
    g_profile_mod = g_snapProfileMod;
    g_profile_vk = g_snapProfileVk;
    g_activeProfile = g_snapActiveProfile;
    g_langRu = g_snapLangRu;
    if (g_uiThemeDark != g_snapThemeDark) {
        ApplyUiTheme(g_snapThemeDark);
        RefreshOpenUiChrome();
    }
    ApplyWindowStyles();
    RegisterOverlayHotkeys();
    RenderOverlay();
}

static void PersistSettingsIfAllowed()
{
    if (!g_settingsDialogOpen)
        SaveSettingsToConfig();
}

static void RefreshSettingsPreview(HWND hTabDlg)
{
    if (!hTabDlg) return;
    HWND hParent = GetParent(hTabDlg);
    if (!hParent) return;
    HWND hPreviewCtrl = GetDlgItem(hParent, IDC_PREVIEW);
    if (hPreviewCtrl)
        InvalidateRect(hPreviewCtrl, NULL, FALSE);
}

// Heavy overlay redraw throttled while dragging sliders (was the lag source)
static void RequestLiveVisuals(HWND hTabDlg, bool force)
{
    RefreshSettingsPreview(hTabDlg);
    DWORD now = GetTickCount();
    if (force || now - g_lastLivePreviewMs >= 16) {
        g_lastLivePreviewMs = now;
        g_livePreviewPending = false;
        if (g_hSettingsDlg) KillTimer(g_hSettingsDlg, kLivePreviewTimer);
        RenderOverlay();
    }
    else {
        g_livePreviewPending = true;
        if (g_hSettingsDlg)
            SetTimer(g_hSettingsDlg, kLivePreviewTimer, 16, NULL);
    }
}

static void UpdateAppearanceControlEnable(HWND hDlg)
{
    if (!hDlg) return;
    // Only show what actually affects the current crosshair
    const bool shapeMode = (g_set.mode == Mode::SHAPE);
    const bool thick = shapeMode && ShapeUsesThickness(g_set.shape);
    const bool gap = shapeMode && ShapeUsesGap(g_set.shape);
    auto show = [&](std::initializer_list<int> ids, bool on) {
        for (int id : ids)
            if (HWND h = GetDlgItem(hDlg, id)) ShowWindow(h, on ? SW_SHOW : SW_HIDE);
    };
    show({ IDC_THICK_TEXT, IDC_THICK_LABEL, IDC_THICK_SLIDER }, thick);
    show({ IDC_GAP_TEXT, IDC_GAP_LABEL, IDC_GAP_SLIDER }, gap);
    show({ IDC_SEC_OUTLINE, IDC_OUTLINE_CHECK, IDC_OUTLINE_ON_TEXT, IDC_OUTLINE_W_TEXT,
           IDC_OUTLINE_LABEL, IDC_OUTLINE_SLIDER }, shapeMode);
    HWND shell = GetParent(hDlg);
    if (shell) UpdateColorRailVisibility(shell);
    else if (g_hSettingsDlg) UpdateColorRailVisibility(g_hSettingsDlg);
}

// tray/menu IDs
const int TRAY_ID_BASE = 6000;
const int TRAY_PROFILE_BASE = 7000;
const int TRAY_SHOW_HIDE = 5001;
const int TRAY_SETTINGS = 5002;
const int TRAY_EXIT = 5003;

// ---------- Helpers ----------
static std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH]; GetModuleFileNameW(NULL, buf, MAX_PATH); PathRemoveFileSpecW(buf); return std::wstring(buf);
}
static std::wstring ConfigPath()
{
    return ExeDir() + L"\\config.ini";
}
static std::wstring ProfilesPath()
{
    return ExeDir() + L"\\profiles.ini";
}

// ---------- Start with Windows ----------
static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t kRunValue[] = L"CrosshairARTJ";

static std::wstring AutostartCommand()
{
    wchar_t buf[MAX_PATH * 4] = {};
    GetModuleFileNameW(NULL, buf, _countof(buf));
    return L"\"" + std::wstring(buf) + L"\"";
}

// On only if the entry starts this very exe (the folder may have been moved or copied)
static bool IsAutostartOn()
{
    wchar_t buf[MAX_PATH * 4 + 2] = {};
    DWORD cb = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, NULL, buf, &cb) == ERROR_SUCCESS &&
        _wcsicmp(buf, AutostartCommand().c_str()) == 0;
}

static bool SetAutostart(bool on)
{
    if (on == IsAutostartOn()) return true;
    if (!on) return RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue) == ERROR_SUCCESS;
    const std::wstring cmd = AutostartCommand();
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, cmd.c_str(),
        (DWORD)((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

// ---------- User images ----------
// PNGs the user adds are copied into "images" next to the exe, so they keep working when the
// original file moves and travel with the portable folder. Image choices = built-ins + these.
static std::vector<std::wstring> g_customImages;
static const int kMaxCustomImages = 90;

static std::wstring ImagesDir() { return ExeDir() + L"\\images"; }

static void RefreshCustomImages()
{
    g_customImages.clear();
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((ImagesDir() + L"\\*.png").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            g_customImages.push_back(fd.cFileName);
    } while ((int)g_customImages.size() < kMaxCustomImages && FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_customImages.begin(), g_customImages.end(),
        [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
}

static int ImageChoiceCount() { return (int)(g_imageNames.size() + g_customImages.size()); }

static std::wstring ImageChoiceName(int i)
{
    const int nb = (int)g_imageNames.size();
    return i < nb ? std::wstring(Tr(g_imageNames[i].c_str())) : g_customImages[i - nb];
}

static int CurrentImageChoice(const Settings& s)
{
    for (size_t i = 0; !s.customPng.empty() && i < g_customImages.size(); ++i)
        if (_wcsicmp(g_customImages[i].c_str(), s.customPng.c_str()) == 0)
            return (int)(g_imageNames.size() + i);
    return s.pngIndex;
}

static void SelectImageChoice(Settings& s, int i)
{
    const int nb = (int)g_imageNames.size();
    if (i < 0 || i >= ImageChoiceCount()) return;
    if (i < nb) { s.pngIndex = i; s.customPng.clear(); }
    else s.customPng = g_customImages[i - nb];
}

// Image for the current settings; falls back to the built-in one if the file is gone,
// so the crosshair never silently disappears.
static Bitmap* g_customBmp = NULL;
static std::wstring g_customBmpName;

static void ReleaseCustomBitmap()
{
    delete g_customBmp;
    g_customBmp = NULL;
    g_customBmpName.clear();
}

static Bitmap* ImageForSettings(const Settings& s)
{
    if (!s.customPng.empty()) {
        if (g_customBmpName != s.customPng) {
            ReleaseCustomBitmap();
            g_customBmp = LoadBitmapFromFile(ImagesDir() + L"\\" + s.customPng);
            g_customBmpName = s.customPng;
        }
        if (g_customBmp) return g_customBmp;
    }
    const int i = s.pngIndex;
    return (i >= 0 && i < (int)g_images.size()) ? g_images[i] : NULL;
}

static void FillImageCombo(HWND hCombo)
{
    RefreshCustomImages();
    for (int i = 0; i < ImageChoiceCount(); ++i)
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)ImageChoiceName(i).c_str());
    SendMessageW(hCombo, CB_SETCURSEL, CurrentImageChoice(g_set), 0);
}

// Lets the user pick a PNG, copies it into the images folder and selects it.
static bool ImportCustomImage(HWND owner)
{
    wchar_t path[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn = { sizeof(ofn) };
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"PNG images (*.png)\0*.png\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = _countof(path);
    ofn.lpstrTitle = Tr(L"Choose a crosshair image");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;

    auto fail = [&](const wchar_t* m) {
        MessageBoxW(owner, m, Tr(L"Load image"), MB_OK | MB_ICONWARNING);
        return false;
    };
    Bitmap* probe = LoadBitmapFromFile(path);
    if (!probe)
        return fail(Tr(L"This file can't be used. Choose a PNG no larger than 4096 x 4096 pixels and 16 MB."));
    const int longest = (int)max(probe->GetWidth(), probe->GetHeight());
    delete probe;

    const std::wstring dir = ImagesDir();
    CreateDirectoryW(dir.c_str(), NULL);
    std::wstring name = PathFindFileNameW(path);
    if (_wcsicmp((dir + L"\\" + name).c_str(), path) != 0) {
        RefreshCustomImages();
        if ((int)g_customImages.size() >= kMaxCustomImages)
            return fail(Tr(L"The images folder is full. Delete some files from it first."));
        std::wstring stem = name.substr(0, name.size() - wcslen(PathFindExtensionW(name.c_str())));
        if (stem.size() > 100) stem.resize(100);
        name = stem + L".png";
        for (int n = 2; GetFileAttributesW((dir + L"\\" + name).c_str()) != INVALID_FILE_ATTRIBUTES; ++n)
            name = stem + L" (" + std::to_wstring(n) + L").png";
        if (!CopyFileW(path, (dir + L"\\" + name).c_str(), TRUE))
            return fail(Tr(L"Couldn't copy the image into the app's \"images\" folder. Is the folder read-only?"));
    }
    g_set.mode = Mode::PNG;
    g_set.customPng = name;
    g_set.size = max(1, min(256, longest)); // 1:1 pixels by default
    return true;
}

// INI files without a UTF-16 BOM are read and written in the system ANSI code page, which
// turns e.g. Cyrillic profile names into "???". Create / convert them as UTF-16.
static void EnsureUnicodeIni(const std::wstring& path)
{
    std::string raw;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        const DWORD size = GetFileSize(h, NULL);
        DWORD got = 0;
        bool ok = size != INVALID_FILE_SIZE && size < 8 * 1024 * 1024;
        if (ok && size) {
            raw.resize(size);
            ok = ReadFile(h, &raw[0], size, &got, NULL) && got == size;
        }
        CloseHandle(h);
        if (!ok) return;
    }
    else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        return;
    }
    if (raw.size() >= 2 && (BYTE)raw[0] == 0xFF && (BYTE)raw[1] == 0xFE) return;

    UINT cp = CP_ACP;
    size_t skip = 0;
    if (raw.size() >= 3 && raw.compare(0, 3, "\xEF\xBB\xBF") == 0) { cp = CP_UTF8; skip = 3; }
    std::wstring text(1, (wchar_t)0xFEFF);
    const int len = (int)(raw.size() - skip);
    if (len > 0) {
        const int n = MultiByteToWideChar(cp, 0, raw.data() + skip, len, NULL, 0);
        if (n <= 0) return;
        text.resize(1 + n);
        MultiByteToWideChar(cp, 0, raw.data() + skip, len, &text[1], n);
    }
    // Write beside the original and swap, so a failure can't lose settings
    const std::wstring tmp = path + L".tmp";
    h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    const DWORD bytes = (DWORD)(text.size() * sizeof(wchar_t));
    const bool wrote = WriteFile(h, text.data(), bytes, &put, NULL) && put == bytes;
    CloseHandle(h);
    if (!wrote || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(tmp.c_str());
}

static unsigned ReadUIntFromIni(const wchar_t* section, const wchar_t* key, unsigned def)
{
    wchar_t buf[48];
    GetPrivateProfileStringW(section, key, L"", buf, _countof(buf), ConfigPath().c_str());
    if (!buf[0]) return def;
    wchar_t* end = nullptr;
    unsigned long v = wcstoul(buf, &end, 10);
    if (end == buf) return def;
    return (unsigned)v;
}

static void GetProfileNameFromCombo(HWND hDlg, wchar_t* name, int cch)
{
    if (!name || cch < 2) return;
    name[0] = 0;
    GetDlgItemTextW(hDlg, IDC_PROFILE_COMBO, name, cch);
    if (name[0]) return;
    HWND cb = GetDlgItem(hDlg, IDC_PROFILE_COMBO);
    if (!cb) return;
    int i = (int)SendMessageW(cb, CB_GETCURSEL, 0, 0);
    if (i != CB_ERR)
        SendMessageW(cb, CB_GETLBTEXT, i, (LPARAM)name);
}

static void TryEnableWin11Styling(HWND hwnd, bool useDark)
{
    if (!hwnd) return;

    SetWindowTheme(hwnd, L"Explorer", NULL);
    if (AllowDarkModeForWindow)
        AllowDarkModeForWindow(hwnd, useDark ? TRUE : FALSE);

    HDC hdc = GetDC(hwnd);
    int fontSize = -MulDiv(11, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    ReleaseDC(hwnd, hdc);
    static HFONT s_hSegoe = NULL;
    if (!s_hSegoe) {
        s_hSegoe = CreateFontW(
            fontSize, 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            VARIABLE_PITCH, L"Segoe UI");
    }
    if (s_hSegoe) SendMessageW(hwnd, WM_SETFONT, (WPARAM)s_hSegoe, TRUE);

    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (hDwm) {
        typedef HRESULT(WINAPI* DwmSetWindowAttribute_t)(HWND, DWORD, LPCVOID, DWORD);
        DwmSetWindowAttribute_t pDwmSetWindowAttribute = (DwmSetWindowAttribute_t)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        if (pDwmSetWindowAttribute) {
            BOOL immersive = useDark ? TRUE : FALSE;
            pDwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive));
        }
        FreeLibrary(hDwm);
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static void ApplySettingsWindowChrome(HWND hwnd, bool useDark)
{
    if (!hwnd) return;
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (!hDwm) return;
    typedef HRESULT(WINAPI* DwmSetWindowAttribute_t)(HWND, DWORD, LPCVOID, DWORD);
    DwmSetWindowAttribute_t pDwm = (DwmSetWindowAttribute_t)GetProcAddress(hDwm, "DwmSetWindowAttribute");
    if (pDwm) {
        BOOL immersive = useDark ? TRUE : FALSE;
        pDwm(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive));
        // Solid chrome only — Mica/acrylic bleeds through gaps as "weird fills"
        DWORD backdrop = DWMSBT_NONE;
        pDwm(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
        DWORD cornerPref = DWMWCP_DONOTROUND;
        pDwm(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref, sizeof(cornerPref));
    }
    FreeLibrary(hDwm);
}

static std::wstring FormatHotkeyString(UINT mod, UINT vk)
{
    if (vk == 0) return Tr(L"(not set)");
    std::wstring s;
    if (mod & MOD_CONTROL) s += L"Ctrl+";
    if (mod & MOD_ALT) s += L"Alt+";
    if (mod & MOD_SHIFT) s += L"Shift+";
    if (mod & MOD_WIN) s += L"Win+";
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    LONG lp = (LONG)(sc << 16);
    // Without the "extended" bit Insert, Home etc. are reported as numpad keys
    if (vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR ||
        vk == VK_NEXT || (vk >= VK_LEFT && vk <= VK_DOWN) || vk == VK_DIVIDE)
        lp |= 1 << 24;
    wchar_t name[64] = {};
    if (vk == VK_PAUSE)
        s += L"Pause";
    else if (GetKeyNameTextW(lp, name, 64) > 0)
        s += name;
    else
        s += L"?";
    return s;
}

static void UpdateHotkeyLabels(HWND hProfilesDlg)
{
    if (!hProfilesDlg) return;
    std::wstring t = FormatHotkeyString(g_toggle_mod, g_toggle_vk);
    std::wstring c = FormatHotkeyString(g_cycle_mod, g_cycle_vk);
    if (g_toggle_vk && !g_toggleRegOk) t += Tr(L"  (in use)");
    if (g_cycle_vk && !g_cycleRegOk) c += Tr(L"  (in use)");
    std::wstring p = FormatHotkeyString(g_profile_mod, g_profile_vk);
    if (g_profile_vk && !g_profileRegOk) p += Tr(L"  (in use)");
    SetDlgItemTextW(hProfilesDlg, IDC_HOTKEY_PROFILE_DISP, p.c_str());
    SetDlgItemTextW(hProfilesDlg, IDC_HOTKEY_TOGGLE_DISP, t.c_str());
    SetDlgItemTextW(hProfilesDlg, IDC_HOTKEY_CYCLE_DISP, c.c_str());
}

static void DestroyBehaviorTooltip()
{
    if (g_hBehaviorTooltip) {
        DestroyWindow(g_hBehaviorTooltip);
        g_hBehaviorTooltip = NULL;
    }
}

static void UnregisterOverlayHotkeys()
{
    if (g_hHotkeyHost) {
        UnregisterHotKey(g_hHotkeyHost, HK_TOGGLE);
        UnregisterHotKey(g_hHotkeyHost, HK_CYCLE);
        UnregisterHotKey(g_hHotkeyHost, HK_PROFILE);
    }
    if (g_hOverlay) {
        UnregisterHotKey(g_hOverlay, HK_TOGGLE);
        UnregisterHotKey(g_hOverlay, HK_CYCLE);
        UnregisterHotKey(g_hOverlay, HK_PROFILE);
    }
}

static bool TryRegisterHotkey(HWND hwnd, int id, UINT mod, UINT vk)
{
    if (!hwnd || vk == 0) return false;
    const UINT kModMask = MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;
    UINT m = (mod & kModMask);
    if (RegisterHotKey(hwnd, id, m | MOD_NOREPEAT, vk))
        return true;
    return RegisterHotKey(hwnd, id, m, vk) != FALSE;
}

static void RegisterOverlayHotkeys()
{
    UnregisterOverlayHotkeys();
    // Prefer message-only host; fall back to overlay window if host missing.
    g_toggleRegOk = g_cycleRegOk = g_profileRegOk = true;
    HWND target = g_hHotkeyHost ? g_hHotkeyHost : g_hOverlay;
    if (!target) return;
    if (g_toggle_vk != 0) {
        g_toggleRegOk = TryRegisterHotkey(target, HK_TOGGLE, g_toggle_mod, g_toggle_vk);
        if (!g_toggleRegOk && g_hOverlay && target != g_hOverlay)
            g_toggleRegOk = TryRegisterHotkey(g_hOverlay, HK_TOGGLE, g_toggle_mod, g_toggle_vk);
    }
    if (g_cycle_vk != 0) {
        g_cycleRegOk = TryRegisterHotkey(target, HK_CYCLE, g_cycle_mod, g_cycle_vk);
        if (!g_cycleRegOk && g_hOverlay && target != g_hOverlay)
            g_cycleRegOk = TryRegisterHotkey(g_hOverlay, HK_CYCLE, g_cycle_mod, g_cycle_vk);
    }
    if (g_profile_vk != 0) {
        g_profileRegOk = TryRegisterHotkey(target, HK_PROFILE, g_profile_mod, g_profile_vk);
        if (!g_profileRegOk && g_hOverlay && target != g_hOverlay)
            g_profileRegOk = TryRegisterHotkey(g_hOverlay, HK_PROFILE, g_profile_mod, g_profile_vk);
    }
}

static LRESULT CALLBACK HotkeyHostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam;
    if (msg == WM_HOTKEY) {
        if (wParam == HK_TOGGLE) {
            g_visible = !g_visible;
            if (g_hOverlay)
                ShowWindow(g_hOverlay, g_visible ? SW_SHOW : SW_HIDE);
            if (g_visible && g_hOverlay)
                RenderOverlay();
        }
        else if (wParam == HK_CYCLE) {
            CycleCrosshairStyle();
        }
        else if (wParam == HK_PROFILE) {
            CycleProfile();
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void CreateHotkeyHost(HINSTANCE hi)
{
    if (g_hHotkeyHost) return;
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = HotkeyHostWndProc;
    wc.hInstance = hi;
    wc.lpszClassName = L"CrosshairOverlayHotkeyHost";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;
    g_hHotkeyHost = CreateWindowExW(0, L"CrosshairOverlayHotkeyHost", L"", 0,
        0, 0, 0, 0, HWND_MESSAGE, NULL, hi, NULL);
}

static void CycleCrosshairStyle()
{
    if (g_set.mode == Mode::PNG) {
        RefreshCustomImages();
        int n = ImageChoiceCount();
        if (n <= 0) return;
        SelectImageChoice(g_set, (CurrentImageChoice(g_set) + 1) % n);
    }
    else {
        int ns = (int)g_set.shape + 1;
        if (ns > (int)kLastShape) ns = 0;
        g_set.shape = (ShapeType)ns;
    }
    PersistSettingsIfAllowed();
    RenderOverlay();
    RefreshOpenSettingsTab();
}

// Keys that make sense as a global shortcut without Ctrl/Alt/Shift/Win.
// Everything else would stop working for typing in every other app.
static bool IsStandaloneHotkey(UINT vk)
{
    return (vk >= VK_F1 && vk <= VK_F24) || (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) ||
        vk == VK_INSERT || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
        vk == VK_PAUSE || vk == VK_SCROLL;
}

static LRESULT CALLBACK HotkeyCapKbProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    if (nCode == HC_ACTION && g_hotkeyCapDlg &&
        IsWindowEnabled(g_hotkeyCapDlg) && // let the keyboard dismiss our own message box
        (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN))
    {
        const KBDLLHOOKSTRUCT* ks = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        UINT vk = ks->vkCode;
        if (vk == VK_ESCAPE) {
            PostMessageW(g_hotkeyCapDlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, 0), 0);
            return 1;
        }
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
            vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
            vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
            vk == VK_LWIN || vk == VK_RWIN)
        {
            return CallNextHookEx(g_hotkeyCapHook, nCode, wParam, lParam);
        }
        UINT mod = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mod |= MOD_CONTROL;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mod |= MOD_SHIFT;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) mod |= MOD_ALT;
        if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) mod |= MOD_WIN;
        if (mod == 0 && !IsStandaloneHotkey(vk)) {
            PostMessageW(g_hotkeyCapDlg, WM_USER + 50, 0, 0);
            return 1;
        }
        g_capture_mod = mod;
        g_capture_vk = vk;
        PostMessageW(g_hotkeyCapDlg, WM_COMMAND, MAKEWPARAM(IDOK, 0), 0);
        return 1;
    }
    return CallNextHookEx(g_hotkeyCapHook, nCode, wParam, lParam);
}

static void UninstallHotkeyCapHook()
{
    if (g_hotkeyCapHook) {
        UnhookWindowsHookEx(g_hotkeyCapHook);
        g_hotkeyCapHook = NULL;
    }
    g_hotkeyCapDlg = NULL;
}

static INT_PTR CALLBACK HotkeyCapDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam;
    switch (msg) {
    case WM_INITDIALOG:
        TranslateTree(dlg);
        ScaleDialogToCurrentUiFit(dlg);
        TryEnableWin11Styling(dlg, g_uiThemeDark);
        ApplySettingsWindowChrome(dlg, g_uiThemeDark);
        ThemeControlTree(dlg);
        SetForegroundWindow(dlg);
        // IMPORTANT: set dialog hwnd AFTER uninstall (uninstall clears g_hotkeyCapDlg)
        UninstallHotkeyCapHook();
        g_hotkeyCapDlg = dlg;
        g_hotkeyCapHook = SetWindowsHookExW(WH_KEYBOARD_LL, HotkeyCapKbProc, GetModuleHandleW(NULL), 0);
        if (!g_hotkeyCapHook) {
            MessageBoxW(dlg, Tr(L"Could not start hotkey capture."), Tr(L"Hotkey"), MB_OK | MB_ICONERROR);
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColBg);
        return (INT_PTR)g_brPanelDark;
    }
    case WM_DRAWITEM:
        DrawOwnerButton((DRAWITEMSTRUCT*)lParam);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL) {
            UninstallHotkeyCapHook();
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK) {
            UninstallHotkeyCapHook();
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        break;
    case WM_USER + 50:
        MessageBoxW(dlg,
            Tr(L"This key needs Ctrl, Alt, Shift or Win. F1-F12, Insert, Home, End, Page Up, Page Down, Pause and the numpad also work on their own."),
            Tr(L"Hotkey"), MB_OK | MB_ICONINFORMATION);
        return TRUE;
    case WM_CLOSE:
        UninstallHotkeyCapHook();
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    case WM_DESTROY:
        UninstallHotkeyCapHook();
        return TRUE;
    default:
        break;
    }
    return FALSE;
}

// Keep values from config.ini / profiles.ini inside the ranges the UI and renderer support
// (a hand-edited or stale file must not produce an invisible crosshair).
static void ClampSettings(Settings& s)
{
    auto clampi = [](int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); };
    if (s.mode != Mode::PNG && s.mode != Mode::SHAPE) s.mode = Mode::SHAPE;
    s.shape = (ShapeType)clampi((int)s.shape, (int)ShapeType::DOT, (int)kLastShape);
    s.pngIndex = clampi(s.pngIndex, 0, max(0, (int)g_imageNames.size() - 1));
    s.size = clampi(s.size, 1, 256);
    s.thickness = clampi(s.thickness, 1, 20);
    s.gap = clampi(s.gap, 0, 50);
    s.opacity = clampi(s.opacity, 0, 255);
    s.outlineThickness = clampi(s.outlineThickness, 1, 20);
    s.rmbHideDelay = clampi(s.rmbHideDelay, 0, 2000);
    s.offsetX = clampi(s.offsetX, -4096, 4096);
    s.offsetY = clampi(s.offsetY, -4096, 4096);
    s.color &= 0x00FFFFFF;
    s.outlineColor &= 0x00FFFFFF;
    s.dotSize = clampi(s.dotSize, 1, 64);
    s.circleRadius = clampi(s.circleRadius, 1, 128);
    s.circleThickness = clampi(s.circleThickness, 1, 20);
    s.customPng = PathFindFileNameW(s.customPng.c_str()); // only names inside the images folder
}

static void EnsureDefaultSettings()
{
    g_set = Settings{};
    g_set.offsetX = 0;
    g_set.offsetY = 0;
    g_set.mode = Mode::SHAPE;
    g_set.pngIndex = 0;
    g_set.shape = ShapeType::DOT;
    g_set.color = RGB(255, 255, 255);
    g_set.size = 32;
    g_set.thickness = 2;
    g_set.gap = 0;
    g_set.opacity = 255;
    g_set.showOnStart = true;
    g_set.followMonitor = true;
    g_set.editMode = false;
    g_set.rightHide = true;

    g_set.outlineEnabled = true;
    g_set.outlineColor = RGB(0, 0, 0);
    g_set.outlineThickness = 2;

    g_set.rmbHideDelay = 0;


    g_toggle_mod = MOD_CONTROL | MOD_SHIFT;
    g_toggle_vk = 'H';
    g_cycle_mod = MOD_CONTROL | MOD_SHIFT;
    g_cycle_vk = 'C';
    g_profile_mod = g_profile_vk = 0;
    g_activeProfile.clear();
}

// Layer + custom image fields, shared by config.ini and profiles.ini
static void WriteLayerFields(const wchar_t* section, const Settings& s, const std::wstring& path)
{
    auto w = [&](const wchar_t* key, const std::wstring& v) {
        WritePrivateProfileStringW(section, key, v.c_str(), path.c_str());
    };
    w(L"dotEnabled", s.dotEnabled ? L"1" : L"0");
    w(L"dotSize", std::to_wstring(s.dotSize));
    w(L"dotOutline", s.dotOutline ? L"1" : L"0");
    w(L"circleEnabled", s.circleEnabled ? L"1" : L"0");
    w(L"circleRadius", std::to_wstring(s.circleRadius));
    w(L"circleThickness", std::to_wstring(s.circleThickness));
    w(L"circleOutline", s.circleOutline ? L"1" : L"0");
    w(L"customPng", s.customPng);
}

// Missing keys fall back to "no layers", so profiles saved by older versions look the same.
static void ReadLayerFields(const wchar_t* section, Settings& s, const std::wstring& path)
{
    const Settings d{};
    auto r = [&](const wchar_t* key, int def) { return (int)GetPrivateProfileIntW(section, key, def, path.c_str()); };
    s.dotEnabled = r(L"dotEnabled", d.dotEnabled) != 0;
    s.dotSize = r(L"dotSize", d.dotSize);
    s.dotOutline = r(L"dotOutline", d.dotOutline) != 0;
    s.circleEnabled = r(L"circleEnabled", d.circleEnabled) != 0;
    s.circleRadius = r(L"circleRadius", d.circleRadius);
    s.circleThickness = r(L"circleThickness", d.circleThickness);
    s.circleOutline = r(L"circleOutline", d.circleOutline) != 0;
    wchar_t buf[MAX_PATH] = {};
    GetPrivateProfileStringW(section, L"customPng", L"", buf, _countof(buf), path.c_str());
    s.customPng = buf;
}


static void WriteStringToIni(const wchar_t* section, const wchar_t* key, const std::wstring& value)
{
    WritePrivateProfileStringW(section, key, value.c_str(), ConfigPath().c_str());
}
static std::wstring ReadStringFromIni(const wchar_t* section, const wchar_t* key, const wchar_t* def)
{
    wchar_t buf[256]; GetPrivateProfileStringW(section, key, def, buf, (DWORD)_countof(buf), ConfigPath().c_str()); return std::wstring(buf);
}
static int ReadIntFromIni(const wchar_t* section, const wchar_t* key, int def)
{
    return GetPrivateProfileIntW(section, key, def, ConfigPath().c_str());
}

// save/load settings to config (Main section "General")
static void SaveSettingsToConfig()
{
    std::wstring mode = (g_set.mode == Mode::PNG) ? L"png" : L"shape";
    WriteStringToIni(L"General", L"mode", (g_set.mode == Mode::PNG) ? L"png" : L"shape");
    WriteStringToIni(L"General", L"pngIndex", std::to_wstring(g_set.pngIndex));
    WriteStringToIni(L"General", L"shape", std::to_wstring((int)g_set.shape));
    WriteStringToIni(L"General", L"color", std::to_wstring(g_set.color));
    WriteStringToIni(L"General", L"size", std::to_wstring(g_set.size));
    WriteStringToIni(L"General", L"thickness", std::to_wstring(g_set.thickness));
    WriteStringToIni(L"General", L"gap", std::to_wstring(g_set.gap));
    WriteStringToIni(L"General", L"opacity", std::to_wstring(g_set.opacity));
    WriteStringToIni(L"General", L"showOnStart", g_set.showOnStart ? L"1" : L"0");
    WriteStringToIni(L"General", L"followMonitor", g_set.followMonitor ? L"1" : L"0");
    WriteStringToIni(L"General", L"editMode", g_set.editMode ? L"1" : L"0");
    WriteStringToIni(L"General", L"rightHide", g_set.rightHide ? L"1" : L"0");
    WriteStringToIni(L"General", L"offsetX", std::to_wstring(g_set.offsetX));
    WriteStringToIni(L"General", L"offsetY", std::to_wstring(g_set.offsetY));

    WriteStringToIni(L"General", L"outlineEnabled", g_set.outlineEnabled ? L"1" : L"0");
    WriteStringToIni(L"General", L"outlineColor", std::to_wstring(g_set.outlineColor));
    WriteStringToIni(L"General", L"outlineThickness", std::to_wstring(g_set.outlineThickness));

    WriteStringToIni(L"General", L"rmbHideDelay", std::to_wstring(g_set.rmbHideDelay));


    WriteLayerFields(L"General", g_set, ConfigPath());
    WriteStringToIni(L"General", L"activeProfile", g_activeProfile);

    // hotkeys
    unsigned pt = ((unsigned)g_toggle_mod << 16) | (g_toggle_vk & 0xFFFFu);
    unsigned pc = ((unsigned)g_cycle_mod << 16) | (g_cycle_vk & 0xFFFFu);
    WriteStringToIni(L"Hotkeys", L"toggle", std::to_wstring(pt));
    WriteStringToIni(L"Hotkeys", L"cycle", std::to_wstring(pc));
    WriteStringToIni(L"Hotkeys", L"nextProfile",
        std::to_wstring(((unsigned)g_profile_mod << 16) | (g_profile_vk & 0xFFFFu)));

    WriteStringToIni(L"UI", L"darkTheme", g_uiThemeDark ? L"1" : L"0");
    WriteStringToIni(L"UI", L"language", g_langRu ? L"ru" : L"en");

}

static void LoadSettingsFromConfig()
{
    EnsureDefaultSettings();
    EnsureUnicodeIni(ConfigPath());
    EnsureUnicodeIni(ProfilesPath());

    std::wstring mode = ReadStringFromIni(L"General", L"mode", L"shape");
    g_set.mode = (mode == L"png") ? Mode::PNG : Mode::SHAPE;
    g_set.pngIndex = ReadIntFromIni(L"General", L"pngIndex", g_set.pngIndex);
    g_set.shape = (ShapeType)ReadIntFromIni(L"General", L"shape", (int)g_set.shape);
    g_set.color = (COLORREF)ReadIntFromIni(L"General", L"color", (int)g_set.color);
    g_set.size = ReadIntFromIni(L"General", L"size", g_set.size);
    g_set.thickness = ReadIntFromIni(L"General", L"thickness", g_set.thickness);
    g_set.gap = ReadIntFromIni(L"General", L"gap", g_set.gap);
    g_set.opacity = ReadIntFromIni(L"General", L"opacity", g_set.opacity);
    g_set.showOnStart = ReadIntFromIni(L"General", L"showOnStart", g_set.showOnStart) != 0;
    g_set.followMonitor = ReadIntFromIni(L"General", L"followMonitor", g_set.followMonitor) != 0;
    g_set.editMode = ReadIntFromIni(L"General", L"editMode", g_set.editMode) != 0;
    g_set.rightHide = ReadIntFromIni(L"General", L"rightHide", g_set.rightHide) != 0;
    g_set.offsetX = ReadIntFromIni(L"General", L"offsetX", g_set.offsetX);
    g_set.offsetY = ReadIntFromIni(L"General", L"offsetY", g_set.offsetY);

    g_set.outlineEnabled = ReadIntFromIni(L"General", L"outlineEnabled", g_set.outlineEnabled ? 1 : 0) != 0;
    g_set.outlineColor = (COLORREF)ReadIntFromIni(L"General", L"outlineColor", g_set.outlineColor);
    g_set.outlineThickness = ReadIntFromIni(L"General", L"outlineThickness", g_set.outlineThickness);

    g_set.rmbHideDelay = ReadIntFromIni(L"General", L"rmbHideDelay", 0);
    ReadLayerFields(L"General", g_set, ConfigPath());
    ClampSettings(g_set);
    g_activeProfile = ReadStringFromIni(L"General", L"activeProfile", L"");
    const unsigned np = ReadUIntFromIni(L"Hotkeys", L"nextProfile", 0);
    g_profile_mod = (UINT)((np >> 16) & 0xFFFF);
    g_profile_vk = (UINT)(np & 0xFFFF);


    unsigned t = ReadUIntFromIni(L"Hotkeys", L"toggle", 0);
    g_toggle_mod = (UINT)((t >> 16) & 0xFFFF);
    g_toggle_vk = (UINT)(t & 0xFFFF);
    t = ReadUIntFromIni(L"Hotkeys", L"cycle", 0);
    g_cycle_mod = (UINT)((t >> 16) & 0xFFFF);
    g_cycle_vk = (UINT)(t & 0xFFFF);

    // First-run / empty hotkeys -> useful defaults
    if (g_toggle_vk == 0 && g_cycle_vk == 0) {
        g_toggle_mod = MOD_CONTROL | MOD_SHIFT;
        g_toggle_vk = 'H';
        g_cycle_mod = MOD_CONTROL | MOD_SHIFT;
        g_cycle_vk = 'C';
        unsigned pt = ((unsigned)g_toggle_mod << 16) | (g_toggle_vk & 0xFFFFu);
        unsigned pc = ((unsigned)g_cycle_mod << 16) | (g_cycle_vk & 0xFFFFu);
        WriteStringToIni(L"Hotkeys", L"toggle", std::to_wstring(pt));
        WriteStringToIni(L"Hotkeys", L"cycle", std::to_wstring(pc));
    }

    g_uiThemeDark = ReadIntFromIni(L"UI", L"darkTheme", 1) != 0;
    g_previewFit = ReadIntFromIni(L"UI", L"previewFit", 0) != 0;
    g_previewLight = ReadIntFromIni(L"UI", L"previewLight", 0) != 0;
    // First run: follow the Windows display language
    const std::wstring lang = ReadStringFromIni(L"UI", L"language", L"");
    g_langRu = lang.empty() ? PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN : lang == L"ru";
    ApplyUiTheme(g_uiThemeDark);
}

// profiles.ini helpers
static void WriteStringToProfiles(const wchar_t* section, const wchar_t* key, const std::wstring& value)
{
    WritePrivateProfileStringW(section, key, value.c_str(), ProfilesPath().c_str());
}
static std::wstring ReadStringFromProfiles(const wchar_t* section, const wchar_t* key, const wchar_t* def)
{
    wchar_t buf[512];
    GetPrivateProfileStringW(section, key, def, buf, _countof(buf), ProfilesPath().c_str());
    return std::wstring(buf);
}
static int ReadIntFromProfiles(const wchar_t* section, const wchar_t* key, int def)
{
    return GetPrivateProfileIntW(section, key, def, ProfilesPath().c_str());
}

// ---- Save profile ----
static void SaveProfile(const std::wstring& name, const Settings& s)
{
    if (name.empty()) return;
    std::wstring section = L"profile_" + name;

    WriteStringToProfiles(section.c_str(), L"mode", (s.mode == Mode::PNG) ? L"png" : L"shape");

    WriteStringToProfiles(section.c_str(), L"pngIndex", std::to_wstring(s.pngIndex));
    WriteStringToProfiles(section.c_str(), L"shape", std::to_wstring((int)s.shape));
    WriteStringToProfiles(section.c_str(), L"color", std::to_wstring((int)s.color));
    WriteStringToProfiles(section.c_str(), L"size", std::to_wstring(s.size));
    WriteStringToProfiles(section.c_str(), L"thickness", std::to_wstring(s.thickness));
    WriteStringToProfiles(section.c_str(), L"gap", std::to_wstring(s.gap));
    WriteStringToProfiles(section.c_str(), L"opacity", std::to_wstring(s.opacity));
    WriteStringToProfiles(section.c_str(), L"offsetX", std::to_wstring(s.offsetX));
    WriteStringToProfiles(section.c_str(), L"offsetY", std::to_wstring(s.offsetY));
    WriteStringToProfiles(section.c_str(), L"outlineEnabled", s.outlineEnabled ? L"1" : L"0");
    WriteStringToProfiles(section.c_str(), L"outlineColor", std::to_wstring((int)s.outlineColor));
    WriteStringToProfiles(section.c_str(), L"outlineThickness", std::to_wstring(s.outlineThickness));
    WriteLayerFields(section.c_str(), s, ProfilesPath());

    WritePrivateProfileStringW(nullptr, nullptr, nullptr, ProfilesPath().c_str());
}

// ---- Load profile ----
static Settings LoadProfile(const std::wstring& name)
{
    Settings s = g_set;
    if (name.empty()) return s;

    std::wstring section = L"profile_" + name;

    // mode stored as string "png" / "shape"
    std::wstring mode = ReadStringFromProfiles(section.c_str(), L"mode", L"shape");
    s.mode = (mode == L"png") ? Mode::PNG : Mode::SHAPE;

    s.pngIndex = ReadIntFromProfiles(section.c_str(), L"pngIndex", s.pngIndex);
    s.shape = (ShapeType)ReadIntFromProfiles(section.c_str(), L"shape", (int)s.shape);
    s.color = (COLORREF)ReadIntFromProfiles(section.c_str(), L"color", (int)s.color);
    s.size = ReadIntFromProfiles(section.c_str(), L"size", s.size);
    s.thickness = ReadIntFromProfiles(section.c_str(), L"thickness", s.thickness);
    s.gap = ReadIntFromProfiles(section.c_str(), L"gap", s.gap);
    s.opacity = ReadIntFromProfiles(section.c_str(), L"opacity", s.opacity);
    s.offsetX = ReadIntFromProfiles(section.c_str(), L"offsetX", s.offsetX);
    s.offsetY = ReadIntFromProfiles(section.c_str(), L"offsetY", s.offsetY);
    s.outlineEnabled = ReadIntFromProfiles(section.c_str(), L"outlineEnabled", s.outlineEnabled ? 1 : 0) != 0;
    s.outlineColor = (COLORREF)ReadIntFromProfiles(section.c_str(), L"outlineColor", s.outlineColor);
    s.outlineThickness = ReadIntFromProfiles(section.c_str(), L"outlineThickness", s.outlineThickness);
    ReadLayerFields(section.c_str(), s, ProfilesPath());

    ClampSettings(s);
    return s;
}

static std::vector<std::wstring> ListProfiles()
{
    std::vector<std::wstring> out;
    std::vector<wchar_t> buf(32768);
    GetPrivateProfileSectionNamesW(buf.data(), (DWORD)buf.size(), ProfilesPath().c_str());
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1)
        if (wcsncmp(p, L"profile_", 8) == 0 && p[8])
            out.push_back(p + 8);
    return out;
}

static int FindProfile(const std::vector<std::wstring>& list, const std::wstring& name)
{
    for (size_t i = 0; !name.empty() && i < list.size(); ++i)
        if (_wcsicmp(list[i].c_str(), name.c_str()) == 0) return (int)i;
    return -1;
}

// ---- Load list of profiles into combobox ----
static void LoadProfileList(HWND hCombo)
{
    if (!hCombo) return;
    SendMessageW(hCombo, CB_RESETCONTENT, 0, 0);

    if (ListProfiles().empty()) {
        Settings d{};
        d.mode = Mode::SHAPE;
        d.shape = ShapeType::DOT;
        d.color = RGB(255, 255, 255);
        d.size = 32;
        d.thickness = 2;
        d.gap = 4;
        d.opacity = 255;
        d.outlineThickness = 2;
        SaveProfile(L"default", d);
    }
    const std::vector<std::wstring> list = ListProfiles();
    for (const auto& n : list)
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)n.c_str());
    // Nothing selected unless a profile is really active, so Save/Delete can't hit a wrong one
    SendMessageW(hCombo, CB_SETCURSEL, (WPARAM)FindProfile(list, g_activeProfile), 0);
}

static void ApplyProfile(const std::wstring& name)
{
    g_set = LoadProfile(name);
    g_activeProfile = name;
    PersistSettingsIfAllowed();
    ApplyWindowStyles(); // also renders
}

static void CycleProfile()
{
    const std::vector<std::wstring> list = ListProfiles();
    if (list.empty()) return;
    ApplyProfile(list[(FindProfile(list, g_activeProfile) + 1) % list.size()]);
    RefreshOpenSettingsTab();
}

// [share-code-begin]
// ---------- Share codes ----------
// "CROSS1-" + base64url of 16 data bytes + CRC-16. Holds the look only (no position, no PNG).
static const wchar_t kSharePrefix[] = L"CROSS1-";
static const wchar_t kB64[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static const int kShareBytes = 18, kShareChars = 24;

static unsigned Crc16(const BYTE* p, int n)
{
    unsigned crc = 0xFFFF;
    for (int i = 0; i < n; ++i) {
        crc ^= (unsigned)p[i] << 8;
        for (int b = 0; b < 8; ++b)
            crc = ((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1) & 0xFFFF;
    }
    return crc;
}

static std::wstring EncodeShareCode(const Settings& s)
{
    BYTE d[kShareBytes] = {
        (BYTE)s.shape,
        GetRValue(s.color), GetGValue(s.color), GetBValue(s.color),
        (BYTE)(s.size - 1), (BYTE)s.thickness, (BYTE)s.gap, (BYTE)s.opacity,
        (BYTE)((s.outlineEnabled ? 1 : 0) | (s.dotEnabled ? 2 : 0) | (s.dotOutline ? 4 : 0) |
               (s.circleEnabled ? 8 : 0) | (s.circleOutline ? 16 : 0)),
        (BYTE)s.outlineThickness,
        GetRValue(s.outlineColor), GetGValue(s.outlineColor), GetBValue(s.outlineColor),
        (BYTE)s.dotSize, (BYTE)s.circleRadius, (BYTE)s.circleThickness
    };
    const unsigned crc = Crc16(d, kShareBytes - 2);
    d[kShareBytes - 2] = (BYTE)(crc >> 8);
    d[kShareBytes - 1] = (BYTE)crc;

    std::wstring out = kSharePrefix;
    for (int i = 0; i < kShareBytes; i += 3) {
        const unsigned v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
        for (int sh = 18; sh >= 0; sh -= 6) out += kB64[(v >> sh) & 63];
    }
    return out;
}

// Finds a code anywhere in `text`. `s` is changed only when the code is valid.
static bool DecodeShareCode(const std::wstring& text, Settings& s)
{
    const size_t at = text.find(kSharePrefix);
    if (at == std::wstring::npos) return false;
    const size_t start = at + wcslen(kSharePrefix);
    if (text.size() < start + kShareChars) return false;
    if (text.size() > start + kShareChars && text[start + kShareChars] &&
        wcschr(kB64, text[start + kShareChars]))
        return false; // longer than a code: damaged or a future format

    BYTE d[kShareBytes] = {};
    for (int i = 0; i < kShareChars; i += 4) {
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            const wchar_t ch = text[start + i + k];
            const wchar_t* p = ch ? wcschr(kB64, ch) : nullptr;
            if (!p) return false;
            v = (v << 6) | (unsigned)(p - kB64);
        }
        const int o = i / 4 * 3;
        d[o] = (BYTE)(v >> 16); d[o + 1] = (BYTE)(v >> 8); d[o + 2] = (BYTE)v;
    }
    if (Crc16(d, kShareBytes - 2) != (((unsigned)d[kShareBytes - 2] << 8) | d[kShareBytes - 1]))
        return false;

    s.mode = Mode::SHAPE;
    s.shape = (ShapeType)d[0];
    s.color = RGB(d[1], d[2], d[3]);
    s.size = d[4] + 1;
    s.thickness = d[5];
    s.gap = d[6];
    s.opacity = d[7];
    s.outlineEnabled = (d[8] & 1) != 0;
    s.dotEnabled = (d[8] & 2) != 0;
    s.dotOutline = (d[8] & 4) != 0;
    s.circleEnabled = (d[8] & 8) != 0;
    s.circleOutline = (d[8] & 16) != 0;
    s.outlineThickness = d[9];
    s.outlineColor = RGB(d[10], d[11], d[12]);
    s.dotSize = d[13];
    s.circleRadius = d[14];
    s.circleThickness = d[15];
    ClampSettings(s);
    return true;
}
// [share-code-end]

static bool SetClipboardText(HWND owner, const std::wstring& t)
{
    if (!OpenClipboard(owner)) return false;
    const size_t bytes = (t.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (h) {
        if (void* p = GlobalLock(h)) {
            memcpy(p, t.c_str(), bytes);
            GlobalUnlock(h);
            EmptyClipboard();
            ok = SetClipboardData(CF_UNICODETEXT, h) != NULL;
        }
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

static std::wstring GetClipboardText(HWND owner)
{
    std::wstring out;
    if (!OpenClipboard(owner)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = (const wchar_t*)GlobalLock(h)) {
            const size_t cap = min(GlobalSize(h) / sizeof(wchar_t), (SIZE_T)65536);
            out.assign(p, wcsnlen(p, cap));
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

// ---------- Resource loading ----------
static Bitmap* LoadPNGFromResourceID(int resId)
{
    HRSRC hRes = FindResourceW(g_hInst, MAKEINTRESOURCEW(resId), (LPCWSTR)RT_RCDATA);
    if (!hRes) return NULL;
    HGLOBAL hResData = LoadResource(g_hInst, hRes);
    if (!hResData) return NULL;
    void* p = LockResource(hResData);
    DWORD sz = SizeofResource(g_hInst, hRes);
    if (sz == 0 || !p) return NULL;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sz);
    void* dst = GlobalLock(hg);
    memcpy(dst, p, sz);
    GlobalUnlock(hg);
    IStream* s = NULL;
    if (CreateStreamOnHGlobal(hg, TRUE, &s) != S_OK) { GlobalFree(hg); return NULL; }
    Bitmap* bmp = Bitmap::FromStream(s);
    s->Release();
    return bmp;
}

// PNG from disk. Read into memory first so the file isn't kept locked.
static Bitmap* LoadBitmapFromFile(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    std::vector<BYTE> data;
    const DWORD size = GetFileSize(h, NULL);
    DWORD got = 0;
    bool ok = size != INVALID_FILE_SIZE && size > 24 && size <= 16 * 1024 * 1024;
    if (ok) {
        data.resize(size);
        ok = ReadFile(h, data.data(), size, &got, NULL) && got == size;
    }
    CloseHandle(h);
    static const BYTE sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (!ok || memcmp(data.data(), sig, 8) != 0) return NULL;

    // Check the header size before decoding, so a huge image can't eat the memory
    auto be32 = [&](int o) { return ((UINT)data[o] << 24) | (data[o + 1] << 16) | (data[o + 2] << 8) | data[o + 3]; };
    const UINT w = be32(16), hgt = be32(20);
    if (!w || !hgt || w > 4096 || hgt > 4096) return NULL;

    IStream* s = SHCreateMemStream(data.data(), size);
    if (!s) return NULL;
    Bitmap* bmp = Bitmap::FromStream(s);
    s->Release();
    if (bmp && bmp->GetLastStatus() != Ok) { delete bmp; bmp = NULL; }
    return bmp;
}

static void LoadAllImages()
{
    for (Bitmap* b : g_images) if (b) delete b;
    g_images.clear();
    g_images.push_back(LoadPNGFromResourceID(IDR_PNG_DOT));
    g_images.push_back(LoadPNGFromResourceID(IDR_PNG_CROSS));
    g_images.push_back(LoadPNGFromResourceID(IDR_PNG_CIRCLE));
    g_images.push_back(LoadPNGFromResourceID(IDR_PNG_RING));
    g_images.push_back(LoadPNGFromResourceID(IDR_PNG_SMALLCROSS));
}

// Utility to convert COLORREF -> Gdiplus::Color with alpha
static Color GdiplusColorFrom(COLORREF cr, int alpha)
{
    return Color((BYTE)alpha, GetRValue(cr), GetGValue(cr), GetBValue(cr));
}

// ---------- Shape drawing ----------
// Straight strokes are laid out as whole-pixel rectangles (crisp at any thickness, exact gap);
// curves are anti-aliased. Shapes are drawn fully opaque: overall opacity is applied once,
// by the caller (layered-window constant alpha / preview layer alpha), so outline and fill
// never show through each other.

struct PxRect { int x, y, w, h; };

static int FloorDiv2(int v) { return (v >= 0) ? v / 2 : -((-v + 1) / 2); }

static void FillPxRects(Graphics& g, const PxRect* rects, int n, const Settings& s, bool outline)
{
    g.SetSmoothingMode(SmoothingModeNone);
    g.SetPixelOffsetMode(PixelOffsetModeHalf); // pixel i covers [i, i+1] → integer rects are exact
    if (outline && s.outlineThickness > 0) {
        SolidBrush ob(GdiplusColorFrom(s.outlineColor, 255));
        const int o = s.outlineThickness;
        for (int i = 0; i < n; ++i)
            g.FillRectangle(&ob, rects[i].x - o, rects[i].y - o, rects[i].w + 2 * o, rects[i].h + 2 * o);
    }
    SolidBrush mb(GdiplusColorFrom(s.color, 255));
    for (int i = 0; i < n; ++i)
        g.FillRectangle(&mb, rects[i].x, rects[i].y, rects[i].w, rects[i].h);
}

// Four arms around (cx, cy). armReach = center → tip, gap = empty pixels between opposite arms.
static void DrawCrossArms(Graphics& g, int cx, int cy, int armReach, const Settings& s, bool topArm = true)
{
    const int t = max(1, s.thickness);
    const int gap = max(0, s.gap);
    const int c0x = cx - t / 2;            // stroke spans [c0, c0 + t)
    const int c0y = cy - t / 2;
    const int len = max(1, armReach - gap / 2);
    const int leftInner = c0x + FloorDiv2(t - gap);
    const int rightInner = leftInner + gap;
    const int topInner = c0y + FloorDiv2(t - gap);
    const int bottomInner = topInner + gap;
    const PxRect r[4] = {
        { leftInner - len, c0y, len, t },
        { rightInner,      c0y, len, t },
        { c0x, bottomInner,     t, len },
        { c0x, topInner - len,  t, len },
    };
    FillPxRects(g, r, topArm ? 4 : 3, s, s.outlineEnabled);
}

static void UseCurveQuality(Graphics& g)
{
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
}

// Center of a stroke of width t whose pixel span is [c - t/2, c - t/2 + t) — keeps curves
// aligned with the rectangle strokes.
static REAL StrokeCenter(int c, int t)
{
    return (REAL)(c - t / 2) + (REAL)t * 0.5f;
}

// Draw shape by type
static void DrawShapeGeneric(Graphics& g, ShapeType shape, int cx, int cy, const Settings& s)
{
    const Color mainColor = GdiplusColorFrom(s.color, 255);
    const Color outlineColor = GdiplusColorFrom(s.outlineColor, 255);
    const bool outline = s.outlineEnabled && s.outlineThickness > 0;
    const int o = outline ? s.outlineThickness : 0;
    const int t = max(1, s.thickness);

    switch (shape)
    {
    case ShapeType::DOT:
    {
        UseCurveQuality(g);
        const REAL fx = (REAL)cx + 0.5f, fy = (REAL)cy + 0.5f;
        const REAL r = (REAL)max(1, s.size);
        if (outline) {
            // Outline fully outside the dot: same visible width as on other shapes
            SolidBrush ob(outlineColor);
            const REAL ro = r + (REAL)o;
            g.FillEllipse(&ob, fx - ro, fy - ro, ro * 2, ro * 2);
        }
        SolidBrush br(mainColor);
        g.FillEllipse(&br, fx - r, fy - r, r * 2, r * 2);
    }
    break;

    case ShapeType::CROSS:
        DrawCrossArms(g, cx, cy, s.size / 2, s);
        break;

    case ShapeType::TSTYLE:
        DrawCrossArms(g, cx, cy, s.size / 2, s, false);
        break;

    case ShapeType::SMALL_CROSS:
        DrawCrossArms(g, cx, cy, s.size / 4, s);
        break;

    case ShapeType::CIRCLE:
    {
        UseCurveQuality(g);
        const REAL fx = StrokeCenter(cx, t), fy = StrokeCenter(cy, t);
        const REAL r = (REAL)max(1, s.size);
        if (outline) {
            Pen op(outlineColor, (REAL)(t + 2 * o));
            g.DrawEllipse(&op, fx - r, fy - r, r * 2, r * 2);
        }
        Pen pen(mainColor, (REAL)t);
        g.DrawEllipse(&pen, fx - r, fy - r, r * 2, r * 2);
    }
    break;

    case ShapeType::RING:
    {
        UseCurveQuality(g);
        const REAL fx = StrokeCenter(cx, t), fy = StrokeCenter(cy, t);
        const REAL r = (REAL)max(1, s.size);
        const REAL sweep = 60.f;
        const REAL centers[4] = { 45.f, 135.f, 225.f, 315.f };
        auto arcs = [&](const Color& c, REAL width, REAL extraDeg) {
            Pen pen(c, width);
            for (REAL mid : centers) {
                g.DrawArc(&pen, fx - r, fy - r, r * 2, r * 2,
                    mid - sweep / 2 - extraDeg, sweep + extraDeg * 2);
            }
        };
        if (outline) {
            // Extend the outline past the flat arc ends so the ends are outlined too
            const REAL extDeg = (REAL)o / r * (180.f / 3.14159265f);
            arcs(outlineColor, (REAL)(t + 2 * o), extDeg);
        }
        arcs(mainColor, (REAL)t, 0.f);
    }
    break;

    case ShapeType::TSHAPE:
    {
        const int half = max(1, s.size / 2);
        const int c0x = cx - t / 2;
        const int c0y = cy - t / 2;
        const int barTop = c0y - half;
        const PxRect r[2] = {
            { c0x + t / 2 - half, barTop, 2 * half + (t & 1), t }, // top bar
            { c0x, barTop, t, 2 * half + t },                      // stem
        };
        FillPxRects(g, r, 2, s, s.outlineEnabled);
    }
    break;
    }
}

// Pixel-grid reference stroke of a shape: extra layers share its exact center
static int LayerRefStroke(const Settings& s)
{
    return s.shape == ShapeType::DOT ? 1 : max(1, s.thickness);
}

static void DrawCircleLayer(Graphics& g, int cx, int cy, const Settings& s)
{
    const int ref = LayerRefStroke(s);
    const REAL fx = StrokeCenter(cx, ref), fy = StrokeCenter(cy, ref);
    const REAL r = (REAL)s.circleRadius;
    UseCurveQuality(g);
    if (s.circleOutline) {
        Pen op(GdiplusColorFrom(s.outlineColor, 255), (REAL)(s.circleThickness + 2 * s.outlineThickness));
        g.DrawEllipse(&op, fx - r, fy - r, r * 2, r * 2);
    }
    Pen pen(GdiplusColorFrom(s.color, 255), (REAL)s.circleThickness);
    g.DrawEllipse(&pen, fx - r, fy - r, r * 2, r * 2);
}

static void DrawDotLayer(Graphics& g, int cx, int cy, const Settings& s)
{
    const int ref = LayerRefStroke(s);
    const int d = s.dotSize;
    if (d <= 3) {
        // Too small to be round: whole pixels stay sharp
        const PxRect r = { cx - ref / 2 + FloorDiv2(ref - d), cy - ref / 2 + FloorDiv2(ref - d), d, d };
        FillPxRects(g, &r, 1, s, s.dotOutline);
        return;
    }
    const REAL fx = StrokeCenter(cx, ref), fy = StrokeCenter(cy, ref);
    const REAL r = d * 0.5f;
    UseCurveQuality(g);
    if (s.dotOutline) {
        SolidBrush ob(GdiplusColorFrom(s.outlineColor, 255));
        const REAL ro = r + (REAL)s.outlineThickness;
        g.FillEllipse(&ob, fx - ro, fy - ro, ro * 2, ro * 2);
    }
    SolidBrush br(GdiplusColorFrom(s.color, 255));
    g.FillEllipse(&br, fx - r, fy - r, r * 2, r * 2);
}

// Draws the current crosshair (PNG or shape) fully opaque, centered at (cx, cy).
static void DrawCrosshairOpaque(Graphics& g, int cx, int cy, const Settings& s)
{
    if (s.mode == Mode::PNG) {
        Bitmap* src = ImageForSettings(s);
        if (src && src->GetLastStatus() == Ok) {
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            int sw = src->GetWidth(), sh = src->GetHeight();
            float scale = (float)s.size / (float)max(1, max(sw, sh));
            int dw = max(1, (int)(sw * scale + 0.5f)), dh = max(1, (int)(sh * scale + 0.5f));
            Rect dst(cx - dw / 2, cy - dh / 2, dw, dh);
            g.DrawImage(src, dst);
        }
    }
    else {
        if (s.circleEnabled) DrawCircleLayer(g, cx, cy, s);
        DrawShapeGeneric(g, s.shape, cx, cy, s);
        if (s.dotEnabled) DrawDotLayer(g, cx, cy, s);
    }
}

// Distance from the center to the farthest drawn pixel (for the "Fit" preview)
static int CrosshairHalfExtent(const Settings& s)
{
    if (s.mode == Mode::PNG) return s.size / 2 + 1;
    const int o = s.outlineEnabled ? s.outlineThickness : 0;
    const int t = s.thickness;
    int r = 0;
    switch (s.shape) {
    case ShapeType::DOT: r = s.size; break;
    case ShapeType::CIRCLE:
    case ShapeType::RING: r = s.size + t / 2 + 1; break;
    case ShapeType::TSHAPE: r = s.size / 2 + t; break;
    case ShapeType::SMALL_CROSS: r = max(s.size / 4, s.gap / 2 + 1) + 1; break;
    default: r = max(s.size / 2, s.gap / 2 + 1) + 1; break;
    }
    r = max(r, t) + o;
    if (s.circleEnabled)
        r = max(r, s.circleRadius + s.circleThickness / 2 + 1 + (s.circleOutline ? s.outlineThickness : 0));
    if (s.dotEnabled)
        r = max(r, s.dotSize / 2 + 1 + (s.dotOutline ? s.outlineThickness : 0));
    return r + 1;
}

// ---------- Render overlay ----------
// The DIB is reused between renders; it's only reallocated when the overlay size changes.
static HDC g_ovMemDC = NULL;
static HBITMAP g_ovBmp = NULL;
static HGDIOBJ g_ovOldBmp = NULL;
static void* g_ovBits = NULL;
static int g_ovW = 0, g_ovH = 0;

static void ReleaseOverlaySurface()
{
    if (g_ovMemDC) {
        if (g_ovOldBmp) SelectObject(g_ovMemDC, g_ovOldBmp);
        DeleteDC(g_ovMemDC);
    }
    if (g_ovBmp) DeleteObject(g_ovBmp);
    g_ovMemDC = NULL; g_ovBmp = NULL; g_ovOldBmp = NULL; g_ovBits = NULL;
    g_ovW = g_ovH = 0;
}

static bool EnsureOverlaySurface(HDC hdcScreen, int w, int h)
{
    if (g_ovMemDC && g_ovBits && g_ovW == w && g_ovH == h) return true;
    ReleaseOverlaySurface();

    BITMAPINFO bmi; ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    g_ovMemDC = CreateCompatibleDC(hdcScreen);
    g_ovBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &g_ovBits, NULL, 0);
    if (!g_ovMemDC || !g_ovBmp || !g_ovBits) {
        ReleaseOverlaySurface();
        return false;
    }
    g_ovOldBmp = SelectObject(g_ovMemDC, g_ovBmp);
    g_ovW = w; g_ovH = h;
    return true;
}

static void RenderOverlay()
{
    if (!g_hOverlay) return;
    RECT rc; GetWindowRect(g_hOverlay, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC hdcScreen = GetDC(NULL);
    if (!EnsureOverlaySurface(hdcScreen, w, h)) {
        ReleaseDC(NULL, hdcScreen);
        return;
    }
    memset(g_ovBits, 0, (size_t)w * (size_t)h * 4);

    {
        // UpdateLayeredWindow expects premultiplied alpha → PARGB
        Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)g_ovBits);
        Graphics g(&bmp);
        g.SetCompositingQuality(CompositingQualityHighQuality);
        DrawCrosshairOpaque(g, w / 2 + g_set.offsetX, h / 2 + g_set.offsetY, g_set);
    }

    SIZE sz = { w, h };
    POINT pSrc = { 0, 0 };
    // Opacity applied exactly once, uniformly (shapes and PNGs alike)
    BYTE alpha = (BYTE)max(0, min(255, g_set.opacity));
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_hOverlay, hdcScreen, NULL, &sz, g_ovMemDC, &pSrc, 0, &bf, ULW_ALPHA);

    ReleaseDC(NULL, hdcScreen);
}

// ---------- Modern hue-ring color picker (Photoshop / Figma style) ----------
static const float kPiF = 3.14159265f;

struct ColorPickerState {
    float h = 0.f, s = 1.f, v = 1.f;
    COLORREF original = RGB(255, 255, 255);
    COLORREF current = RGB(255, 255, 255);
    bool dragRing = false;
    bool dragSq = false;
    bool syncingHex = false;
    HWND dlg = nullptr;
    HWND wheel = nullptr;
};
static ColorPickerState g_cp;

static void RGBtoHSV(COLORREF c, float& h, float& s, float& v)
{
    float r = GetRValue(c) / 255.f, g = GetGValue(c) / 255.f, b = GetBValue(c) / 255.f;
    float mx = max(r, max(g, b)), mn = min(r, min(g, b));
    float d = mx - mn;
    v = mx;
    s = (mx < 1e-6f) ? 0.f : (d / mx);
    if (d < 1e-6f) h = 0.f;
    else if (mx == r) h = 60.f * fmodf(((g - b) / d) + 6.f, 6.f);
    else if (mx == g) h = 60.f * (((b - r) / d) + 2.f);
    else h = 60.f * (((r - g) / d) + 4.f);
}

static COLORREF HSVtoRGB(float h, float s, float v)
{
    while (h < 0.f) h += 360.f;
    while (h >= 360.f) h -= 360.f;
    float c = v * s;
    float x = c * (1.f - fabsf(fmodf(h / 60.f, 2.f) - 1.f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    if (h < 60.f) { r = c; g = x; }
    else if (h < 120.f) { r = x; g = c; }
    else if (h < 180.f) { g = c; b = x; }
    else if (h < 240.f) { g = x; b = c; }
    else if (h < 300.f) { r = x; b = c; }
    else { r = c; b = x; }
    auto toB = [&](float f) -> BYTE {
        int n = (int)((f + m) * 255.f + 0.5f);
        if (n < 0) n = 0; if (n > 255) n = 255;
        return (BYTE)n;
    };
    return RGB(toB(r), toB(g), toB(b));
}

static void ColorPickerSyncFromHSV()
{
    g_cp.current = HSVtoRGB(g_cp.h, g_cp.s, g_cp.v);
}

static void ColorPickerUpdateHex(HWND dlg)
{
    if (!dlg) return;
    g_cp.syncingHex = true;
    wchar_t buf[16];
    StringCchPrintfW(buf, 16, L"#%02X%02X%02X",
        GetRValue(g_cp.current), GetGValue(g_cp.current), GetBValue(g_cp.current));
    SetDlgItemTextW(dlg, IDC_COLOR_HEX, buf);
    g_cp.syncingHex = false;
}

static void ColorPickerInvalidate(HWND dlg)
{
    if (!dlg) return;
    HWND w = GetDlgItem(dlg, IDC_COLOR_WHEEL);
    if (w) InvalidateRect(w, NULL, FALSE);
    HWND n = GetDlgItem(dlg, IDC_COLOR_NEW);
    if (n) InvalidateRect(n, NULL, FALSE);
}

static void PaintColorSwatchStatic(HWND hwnd, COLORREF c)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, max(1, rc.right), max(1, rc.bottom));
    HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
    HBRUSH bg = CreateSolidBrush(kColSurface);
    FillRect(mem, &rc, bg); DeleteObject(bg);
    FillRoundRectGdi(mem, rc, 8, c, kColBorder);
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static void PaintColorWheel(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    const int W = max(1, rc.right - rc.left);
    const int H = max(1, rc.bottom - rc.top);

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(kColBg);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);

    const float cx = W * 0.5f, cy = H * 0.5f;
    const float outer = min(cx, cy) - 4.f;
    const float inner = outer * 0.72f;
    const float sq = inner * 1.20f;
    const float sqL = cx - sq * 0.5f, sqT = cy - sq * 0.5f;

    Bitmap canvas(W, H, PixelFormat32bppARGB);
    Graphics gg(&canvas);
    gg.SetSmoothingMode(SmoothingModeNone);
    gg.Clear(Color(255, GetRValue(kColBg), GetGValue(kColBg), GetBValue(kColBg)));

    BitmapData bd{};
    Rect lockRc(0, 0, W, H);
    if (canvas.LockBits(&lockRc, ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Ok) {
        for (int y = 0; y < H; ++y) {
            BYTE* row = (BYTE*)bd.Scan0 + y * bd.Stride;
            for (int x = 0; x < W; ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float dist = sqrtf(dx * dx + dy * dy);
                BYTE* px = row + x * 4;
                if (dist <= outer && dist >= inner) {
                    float ang = atan2f(dy, dx); // -pi..pi, 0 = east
                    float hue = ang * 180.f / kPiF;
                    if (hue < 0.f) hue += 360.f;
                    COLORREF c = HSVtoRGB(hue, 1.f, 1.f);
                    px[0] = GetBValue(c); px[1] = GetGValue(c); px[2] = GetRValue(c); px[3] = 255;
                }
                else if (x >= (int)sqL && y >= (int)sqT &&
                    x < (int)(sqL + sq) && y < (int)(sqT + sq)) {
                    float s = (x - sqL) / max(1.f, sq - 1.f);
                    float v = 1.f - (y - sqT) / max(1.f, sq - 1.f);
                    if (s < 0.f) s = 0.f; if (s > 1.f) s = 1.f;
                    if (v < 0.f) v = 0.f; if (v > 1.f) v = 1.f;
                    COLORREF c = HSVtoRGB(g_cp.h, s, v);
                    px[0] = GetBValue(c); px[1] = GetGValue(c); px[2] = GetRValue(c); px[3] = 255;
                }
            }
        }
        canvas.UnlockBits(&bd);
    }

    Graphics g(mem);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.DrawImage(&canvas, 0, 0, W, H);

    // Hue marker on ring
    {
        float ang = g_cp.h * kPiF / 180.f;
        float midR = (inner + outer) * 0.5f;
        float mx = cx + cosf(ang) * midR;
        float my = cy + sinf(ang) * midR;
        Pen white(Color(230, 255, 255, 255), 2.0f);
        Pen black(Color(180, 0, 0, 0), 3.5f);
        g.DrawEllipse(&black, mx - 7.f, my - 7.f, 14.f, 14.f);
        g.DrawEllipse(&white, mx - 6.f, my - 6.f, 12.f, 12.f);
    }
    // SV marker
    {
        float mx = sqL + g_cp.s * sq;
        float my = sqT + (1.f - g_cp.v) * sq;
        Pen white(Color(230, 255, 255, 255), 2.0f);
        Pen black(Color(180, 0, 0, 0), 3.0f);
        g.DrawEllipse(&black, mx - 6.f, my - 6.f, 12.f, 12.f);
        g.DrawEllipse(&white, mx - 5.f, my - 5.f, 10.f, 10.f);
    }

    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static bool ColorWheelHit(HWND wheel, int x, int y, bool* onRing, bool* onSq)
{
    RECT rc; GetClientRect(wheel, &rc);
    float cx = (rc.right - rc.left) * 0.5f, cy = (rc.bottom - rc.top) * 0.5f;
    float outer = min(cx, cy) - 4.f;
    float inner = outer * 0.72f;
    float sq = inner * 1.20f;
    float sqL = cx - sq * 0.5f, sqT = cy - sq * 0.5f;
    float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
    float dist = sqrtf(dx * dx + dy * dy);
    *onRing = (dist <= outer + 2.f && dist >= inner - 2.f);
    *onSq = (x >= sqL && y >= sqT && x <= sqL + sq && y <= sqT + sq);
    return *onRing || *onSq;
}

static void ColorWheelApplyAt(HWND wheel, int x, int y, bool ring, bool sq)
{
    RECT rc; GetClientRect(wheel, &rc);
    float cx = (rc.right - rc.left) * 0.5f, cy = (rc.bottom - rc.top) * 0.5f;
    float outer = min(cx, cy) - 4.f;
    float inner = outer * 0.72f;
    float size = inner * 1.20f;
    float sqL = cx - size * 0.5f, sqT = cy - size * 0.5f;
    if (ring) {
        float ang = atan2f(y + 0.5f - cy, x + 0.5f - cx) * 180.f / kPiF;
        if (ang < 0.f) ang += 360.f;
        g_cp.h = ang;
    }
    if (sq) {
        float s = (x - sqL) / max(1.f, size - 1.f);
        float v = 1.f - (y - sqT) / max(1.f, size - 1.f);
        if (s < 0.f) s = 0.f; if (s > 1.f) s = 1.f;
        if (v < 0.f) v = 0.f; if (v > 1.f) v = 1.f;
        g_cp.s = s; g_cp.v = v;
    }
    ColorPickerSyncFromHSV();
    ColorPickerUpdateHex(g_cp.dlg);
    ColorPickerInvalidate(g_cp.dlg);
}

static LRESULT CALLBACK ColorWheelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    WNDPROC old = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        PaintColorWheel(hwnd);
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
        bool ring = false, sq = false;
        ColorWheelHit(hwnd, x, y, &ring, &sq);
        g_cp.dragRing = ring;
        g_cp.dragSq = sq && !ring;
        if (g_cp.dragRing || g_cp.dragSq) {
            SetCapture(hwnd);
            ColorWheelApplyAt(hwnd, x, y, g_cp.dragRing, g_cp.dragSq);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if ((g_cp.dragRing || g_cp.dragSq) && (wParam & MK_LBUTTON)) {
            ColorWheelApplyAt(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
                g_cp.dragRing, g_cp.dragSq);
        }
        return 0;
    case WM_LBUTTONUP:
        g_cp.dragRing = g_cp.dragSq = false;
        ReleaseCapture();
        return 0;
    default:
        break;
    }
    return old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK ColorSwatchProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    WNDPROC old = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) return TRUE;
    if (msg == WM_PAINT) {
        int id = GetDlgCtrlID(hwnd);
        COLORREF c = (id == IDC_COLOR_NEW) ? g_cp.current : g_cp.original;
        PaintColorSwatchStatic(hwnd, c);
        return 0;
    }
    return old ? CallWindowProcW(old, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool ParseHexColor(const wchar_t* text, COLORREF* out)
{
    if (!text || !out) return false;
    while (*text == L'#' || *text == L' ') ++text;
    auto hex = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return c - L'a' + 10;
        if (c >= L'A' && c <= L'F') return c - L'A' + 10;
        return -1;
    };
    int v[6];
    for (int i = 0; i < 6; ++i) {
        v[i] = hex(text[i]);
        if (v[i] < 0) return false;
    }
    *out = RGB((BYTE)(v[0] * 16 + v[1]), (BYTE)(v[2] * 16 + v[3]), (BYTE)(v[4] * 16 + v[5]));
    return true;
}

static INT_PTR CALLBACK ColorPickerDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_INITDIALOG: {
        g_cp.dlg = dlg;
        TranslateTree(dlg);
        ScaleDialogToCurrentUiFit(dlg);
        TryEnableWin11Styling(dlg, g_uiThemeDark);
        ApplySettingsWindowChrome(dlg, g_uiThemeDark);
        ThemeControlTree(dlg);
        auto subclass = [](HWND h, WNDPROC proc) {
            if (!h) return;
            WNDPROC old = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)proc);
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)old);
        };
        subclass(GetDlgItem(dlg, IDC_COLOR_WHEEL), ColorWheelProc);
        subclass(GetDlgItem(dlg, IDC_COLOR_NEW), ColorSwatchProc);
        subclass(GetDlgItem(dlg, IDC_COLOR_OLD), ColorSwatchProc);
        g_cp.wheel = GetDlgItem(dlg, IDC_COLOR_WHEEL);
        ColorPickerUpdateHex(dlg);
        if (g_fontUiSmall)
            SendDlgItemMessageW(dlg, IDC_COLOR_HINT, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
        // Center + shrink hex so text is vertically centered
        {
            HWND hex = GetDlgItem(dlg, IDC_COLOR_HEX);
            if (hex) {
                SetWindowTheme(hex, L"", L"");
                LONG style = GetWindowLongW(hex, GWL_STYLE);
                style |= ES_CENTER;
                style &= ~WS_BORDER;
                SetWindowLongW(hex, GWL_STYLE, style);
                LONG_PTR ex = GetWindowLongPtrW(hex, GWL_EXSTYLE);
                if (ex & WS_EX_CLIENTEDGE)
                    SetWindowLongPtrW(hex, GWL_EXSTYLE, ex & ~WS_EX_CLIENTEDGE);
                if (!GetPropW(hex, L"OffsetOldProc")) {
                    WNDPROC prev = (WNDPROC)SetWindowLongPtrW(hex, GWLP_WNDPROC, (LONG_PTR)OffsetEditProc);
                    SetPropW(hex, L"OffsetOldProc", (HANDLE)prev);
                }
                if (g_fontUiBold) SendMessageW(hex, WM_SETFONT, (WPARAM)g_fontUiBold, TRUE);

                TEXTMETRICW tm = {};
                HDC hdc = GetDC(hex);
                HFONT oldF = (HFONT)SelectObject(hdc, g_fontUiBold ? g_fontUiBold : g_fontUi);
                GetTextMetricsW(hdc, &tm);
                SelectObject(hdc, oldF);
                ReleaseDC(hex, hdc);
                const int hEdit = tm.tmHeight + 10;

                RECT r; GetWindowRect(hex, &r);
                MapWindowPoints(NULL, dlg, (LPPOINT)&r, 2);
                int cy = (r.top + r.bottom) / 2;
                SetWindowPos(hex, NULL, r.left, cy - hEdit / 2, r.right - r.left, hEdit,
                    SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                CenterOffsetFormatRect(hex);
                InvalidateRect(hex, NULL, TRUE);
            }
        }
        return TRUE;
    }
    case WM_ERASEBKGND: {
        EnsureUiBrushes();
        RECT rc; GetClientRect(dlg, &rc);
        // Use surface, not near-black window bg
        FillRect((HDC)wParam, &rc, g_brPanelLight);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC: {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColMuted);
        SetBkColor(hdc, kColSurface);
        return (INT_PTR)g_brPanelLight;
    }
    case WM_CTLCOLOREDIT: {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColSurface2);
        return (INT_PTR)g_brEditDark;
    }
    case WM_DRAWITEM:
        DrawOwnerButton((DRAWITEMSTRUCT*)lParam);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDOK:
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_COLOR_HEX:
            if (HIWORD(wParam) == EN_CHANGE && !g_cp.syncingHex) {
                wchar_t buf[32] = {};
                GetDlgItemTextW(dlg, IDC_COLOR_HEX, buf, 32);
                COLORREF c;
                if (ParseHexColor(buf, &c)) {
                    g_cp.current = c;
                    RGBtoHSV(c, g_cp.h, g_cp.s, g_cp.v);
                    ColorPickerInvalidate(dlg);
                }
            }
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static bool PickColorModern(HWND owner, COLORREF* inout)
{
    if (!inout) return false;
    g_cp.original = *inout;
    g_cp.current = *inout;
    RGBtoHSV(*inout, g_cp.h, g_cp.s, g_cp.v);
    g_cp.dragRing = g_cp.dragSq = false;
    INT_PTR r = DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_COLOR_PICKER), owner, ColorPickerDlgProc, 0);
    if (r == IDOK) {
        *inout = g_cp.current;
        return true;
    }
    return false;
}

static INT_PTR CALLBACK TabChildProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        TryEnableWin11Styling(hDlg, g_uiThemeDark);
        ThemeControlTree(hDlg);

        // Heading + section labels typography
        HWND first = GetWindow(hDlg, GW_CHILD);
        int staticCount = 0;
        while (first) {
            wchar_t cls[32] = {};
            GetClassNameW(first, cls, 32);
            if (_wcsicmp(cls, L"Static") == 0) {
                if (staticCount == 0 && g_fontHeading)
                    SendMessageW(first, WM_SETFONT, (WPARAM)g_fontHeading, TRUE);
                else if (g_fontUiSmall)
                    SendMessageW(first, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
                ++staticCount;
            }
            first = GetWindow(first, GW_HWNDNEXT);
        }

        int dlgId = (int)lParam;
        TranslateTree(hDlg);
        for (const auto& d : kSliders) {
            if (!GetDlgItem(hDlg, d.slider)) continue;
            SendDlgItemMessageW(hDlg, d.slider, TBM_SETRANGE, TRUE, MAKELPARAM(d.lo, d.hi));
            SendDlgItemMessageW(hDlg, d.slider, TBM_SETPOS, TRUE, d.get(g_set));
            SendDlgItemMessageW(hDlg, d.edit, EM_SETLIMITTEXT, 4, 0);
            SetDlgItemInt(hDlg, d.edit, d.get(g_set), FALSE);
        }

        if (dlgId == IDD_TAB_APPEARANCE)
        {
            HWND hMode = GetDlgItem(hDlg, IDC_MODE_COMBO);
            SendMessageW(hMode, CB_SETITEMHEIGHT, (WPARAM)-1, 28);
            SendMessageW(hMode, CB_SETITEMHEIGHT, 0, 28);
            SendMessageW(hMode, CB_RESETCONTENT, 0, 0);
            SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)Tr(L"PNG Image"));
            SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)Tr(L"Programmatic Shape"));
            SendMessageW(hMode, CB_SETCURSEL, (g_set.mode == Mode::PNG) ? 0 : 1, 0);

            HWND hCross = GetDlgItem(hDlg, IDC_CROSS_COMBO);
            SendMessageW(hCross, CB_SETITEMHEIGHT, (WPARAM)-1, 28);
            SendMessageW(hCross, CB_SETITEMHEIGHT, 0, 28);
            SendMessageW(hCross, CB_RESETCONTENT, 0, 0);
            if (g_set.mode == Mode::PNG) {
                FillImageCombo(hCross);
            }
            else {
                for (auto& name : g_shapeNames)
                    SendMessageW(hCross, CB_ADDSTRING, 0, (LPARAM)Tr(name.c_str()));
                SendMessageW(hCross, CB_SETCURSEL, (int)g_set.shape, 0);
            }

            SetOwnCheck(GetDlgItem(hDlg, IDC_OUTLINE_CHECK), g_set.outlineEnabled);

            SetDlgItemInt(hDlg, IDC_OFFSETX_EDIT, g_set.offsetX, TRUE);
            SetDlgItemInt(hDlg, IDC_OFFSETY_EDIT, g_set.offsetY, TRUE);
            UpdateAppearanceControlEnable(hDlg);
        }
        else if (dlgId == IDD_TAB_BEHAVIOR)
        {
            SetOwnCheck(GetDlgItem(hDlg, IDC_AUTOSTART), g_autostart);
            SetOwnCheck(GetDlgItem(hDlg, IDC_SHOWONSTART), g_set.showOnStart);
            SetOwnCheck(GetDlgItem(hDlg, IDC_FOLLOW), g_set.followMonitor);
            SetOwnCheck(GetDlgItem(hDlg, IDC_EDITMODE), g_set.editMode);
            SetOwnCheck(GetDlgItem(hDlg, IDC_RIGHTHIDE), g_set.rightHide);
            DestroyBehaviorTooltip();
            g_hBehaviorTooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                hDlg, NULL, g_hInst, NULL);
            if (g_hBehaviorTooltip) {
                SetWindowPos(g_hBehaviorTooltip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                auto addTip = [&](int id, const wchar_t* t) {
                    HWND hc = GetDlgItem(hDlg, id);
                    if (!hc) return;
                    TOOLINFOW ti = { sizeof(ti) };
                    ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
                    ti.hwnd = hc;
                    ti.uId = (UINT_PTR)hc;
                    ti.lpszText = (LPWSTR)t;
                    SendMessageW(g_hBehaviorTooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
                };
                addTip(IDC_AUTOSTART, Tr(L"Launch the app when you sign in. Applied when you press Save."));
                addTip(IDC_SHOWONSTART, Tr(L"Show the crosshair when the app starts."));
                addTip(IDC_FOLLOW, Tr(L"Move the overlay to the monitor that contains the active window."));
                addTip(IDC_EDITMODE, Tr(L"Turn off click-through so you can drag the overlay."));
                addTip(IDC_RIGHTHIDE, Tr(L"Hide the crosshair while the right mouse button is held."));
                addTip(IDC_RMB_DELAY_SLIDER, Tr(L"Delay in milliseconds before hiding after RMB press."));
            }
            StyleSectionLabels(hDlg);
        }
        else if (dlgId == IDD_TAB_LAYERS)
        {
            SetOwnCheck(GetDlgItem(hDlg, IDC_DOT_CHECK), g_set.dotEnabled);
            SetOwnCheck(GetDlgItem(hDlg, IDC_DOT_OUTLINE), g_set.dotOutline);
            SetOwnCheck(GetDlgItem(hDlg, IDC_CIRCLE_CHECK), g_set.circleEnabled);
            SetOwnCheck(GetDlgItem(hDlg, IDC_CIRCLE_OUTLINE), g_set.circleOutline);
            if (g_set.mode == Mode::PNG)
                SetDlgItemTextW(hDlg, IDC_LAYERS_NOTE,
                    Tr(L"Layers are drawn with shapes only. To see them, set Mode to Programmatic Shape on the Appearance page."));
            StyleSectionLabels(hDlg);
        }
        else if (dlgId == IDD_TAB_PROFILES)
        {
            HWND hCombo = GetDlgItem(hDlg, IDC_PROFILE_COMBO);
            SendMessageW(hCombo, CB_SETITEMHEIGHT, (WPARAM)-1, 28);
            SendMessageW(hCombo, CB_SETITEMHEIGHT, 0, 28);
            LoadProfileList(hCombo);
            SendDlgItemMessageW(hDlg, IDC_PROFILE_NAME, EM_SETLIMITTEXT, 60, 0);
            SendDlgItemMessageW(hDlg, IDC_PROFILE_NAME, EM_SETCUEBANNER, TRUE, (LPARAM)Tr(L"New profile name"));
            UpdateHotkeyLabels(hDlg);
            StyleSectionLabels(hDlg);
        }
        return TRUE;
    }
    case WM_ERASEBKGND:
    {
        PaintTabDecor(hDlg, (HDC)wParam);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColSurface);
        return (INT_PTR)g_brPanelLight;
    }
    case WM_CTLCOLORSTATIC:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        HWND hCtl = (HWND)lParam;
        SetBkMode(hdc, TRANSPARENT);
        const int cid = GetDlgCtrlID(hCtl);
        const bool isSec = IsSectionId(cid);
        const bool isTitle = (cid == IDC_PAGE_TITLE);
        const bool isSub = (cid == IDC_PAGE_SUBTITLE);
        const bool isValue = IsValueLabelId(cid);
        if (isTitle || isSec) SetTextColor(hdc, kColText);
        else if (isSub) SetTextColor(hdc, kColMuted);
        else if (isValue) SetTextColor(hdc, kColText);
        else SetTextColor(hdc, kColMuted);
        SetBkColor(hdc, kColSurface);
        return (INT_PTR)g_brPanelLight;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColSurface2);
        return (INT_PTR)g_brEditDark;
    }
    case WM_CTLCOLORBTN:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColSurface);
        return (INT_PTR)g_brPanelLight;
    }
    case WM_MEASUREITEM:
    {
        MEASUREITEMSTRUCT* mis = (MEASUREITEMSTRUCT*)lParam;
        if (mis && mis->CtlType == ODT_COMBOBOX) {
            mis->itemHeight = max(18, Ui(28));
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM:
    {
        DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)lParam;
        if (dis && dis->CtlType == ODT_COMBOBOX) {
            DrawOwnerCombo(dis);
            return TRUE;
        }
        DrawOwnerButton(dis);
        return TRUE;
    }
    case WM_COMMAND:
        if (const SliderDef* def = FindSliderDef(LOWORD(wParam))) {
            // Typed value. Out-of-range numbers are pulled in when the box loses focus.
            HWND edit = GetDlgItem(hDlg, def->edit);
            const bool leaving = HIWORD(wParam) == EN_KILLFOCUS;
            if (!leaving && (HIWORD(wParam) != EN_CHANGE || GetFocus() != edit)) break;
            BOOL ok = FALSE;
            int v = (int)GetDlgItemInt(hDlg, def->edit, &ok, FALSE);
            const bool inRange = ok && v >= def->lo && v <= def->hi;
            if (leaving && ok && !inRange) v = v < def->lo ? def->lo : def->hi;
            const bool apply = leaving ? (ok && !inRange) : inRange;
            if (apply && def->get(g_set) != v) {
                def->set(g_set, v);
                SendDlgItemMessageW(hDlg, def->slider, TBM_SETPOS, TRUE, v);
                RequestLiveVisuals(hDlg, false);
            }
            if (leaving) SetDlgItemInt(hDlg, def->edit, def->get(g_set), FALSE);
            break;
        }
        switch (LOWORD(wParam))
        {
        case IDC_MODE_COMBO:
            if (HIWORD(wParam) == CBN_DROPDOWN || HIWORD(wParam) == CBN_CLOSEUP ||
                HIWORD(wParam) == CBN_SELCHANGE) {
                HWND h = GetDlgItem(hDlg, IDC_MODE_COMBO);
                if (h) InvalidateRect(h, NULL, FALSE);
            }
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(GetDlgItem(hDlg, IDC_MODE_COMBO), CB_GETCURSEL, 0, 0);
                g_set.mode = (sel == 0) ? Mode::PNG : Mode::SHAPE;
                HWND hCross = GetDlgItem(hDlg, IDC_CROSS_COMBO);
                SendMessageW(hCross, CB_RESETCONTENT, 0, 0);
                if (g_set.mode == Mode::PNG) {
                    FillImageCombo(hCross);
                }
                else {
                    for (auto& name : g_shapeNames)
                        SendMessageW(hCross, CB_ADDSTRING, 0, (LPARAM)Tr(name.c_str()));
                    SendMessageW(hCross, CB_SETCURSEL, (int)g_set.shape, 0);
                }
                UpdateAppearanceControlEnable(hDlg);
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
            }
            break;

        case IDC_CROSS_COMBO:
            if (HIWORD(wParam) == CBN_DROPDOWN || HIWORD(wParam) == CBN_CLOSEUP ||
                HIWORD(wParam) == CBN_SELCHANGE) {
                HWND h = GetDlgItem(hDlg, IDC_CROSS_COMBO);
                if (h) InvalidateRect(h, NULL, FALSE);
            }
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                int idx = (int)SendMessageW(GetDlgItem(hDlg, IDC_CROSS_COMBO), CB_GETCURSEL, 0, 0);
                if (idx < 0) break;
                if (g_set.mode == Mode::PNG) SelectImageChoice(g_set, idx);
                else g_set.shape = (ShapeType)idx;
                UpdateAppearanceControlEnable(hDlg);
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
            }
            break;

        case IDC_LOAD_PNG:
            if (ImportCustomImage(GetAncestor(hDlg, GA_ROOT))) {
                RenderOverlay();
                PostMessageW(GetParent(hDlg), WM_APP_REFRESH_TAB, 0, 0);
            }
            break;

        case IDC_COLOR_BUTTON:
        {
            if (PickColorModern(hDlg, &g_set.color)) {
                InvalidateRect(GetDlgItem(hDlg, IDC_COLOR_BUTTON), NULL, FALSE);
                for (int i = 0; i < 6; ++i)
                    InvalidateRect(GetDlgItem(hDlg, IDC_PRESET_COLOR0 + i), NULL, FALSE);
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
            }
            break;
        }
        case IDC_PRESET_COLOR0:
        case IDC_PRESET_COLOR1:
        case IDC_PRESET_COLOR2:
        case IDC_PRESET_COLOR3:
        case IDC_PRESET_COLOR4:
        case IDC_PRESET_COLOR5:
        {
            static const COLORREF kPresets[6] = {
                RGB(255, 255, 255), RGB(0, 255, 128), RGB(0, 200, 255),
                RGB(255, 60, 60), RGB(255, 200, 0), RGB(180, 100, 255)
            };
            int idx = LOWORD(wParam) - IDC_PRESET_COLOR0;
            if (idx >= 0 && idx < 6) {
                g_set.color = kPresets[idx];
                InvalidateRect(GetDlgItem(hDlg, IDC_COLOR_BUTTON), NULL, FALSE);
                for (int i = 0; i < 6; ++i)
                    InvalidateRect(GetDlgItem(hDlg, IDC_PRESET_COLOR0 + i), NULL, FALSE);
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
            }
            break;
        }

        case IDC_OFFSETX_EDIT:
        case IDC_OFFSETY_EDIT:
            if (HIWORD(wParam) == EN_CHANGE) {
                BOOL ok = FALSE;
                int v = (int)GetDlgItemInt(hDlg, LOWORD(wParam), &ok, TRUE);
                if (ok) {
                    if (LOWORD(wParam) == IDC_OFFSETX_EDIT) g_set.offsetX = v;
                    else g_set.offsetY = v;
                    RefreshSettingsPreview(hDlg);
                    RenderOverlay();
                }
            }
            break;

        case IDC_THEME_DARK:
            if (!g_uiThemeDark) {
                ApplyUiTheme(true);
                RefreshOpenUiChrome();
            }
            return TRUE;
        case IDC_THEME_LIGHT:
            if (g_uiThemeDark) {
                ApplyUiTheme(false);
                RefreshOpenUiChrome();
            }
            return TRUE;
        case IDC_LANG_EN:
        case IDC_LANG_RU:
            g_langRu = (LOWORD(wParam) == IDC_LANG_RU);
            if (g_hSettingsDlg) {
                TranslateTree(g_hSettingsDlg);
                RefreshOpenSettingsTab();
            }
            return TRUE;
        case IDC_AUTOSTART:
            g_autostart = !GetOwnCheck(GetDlgItem(hDlg, IDC_AUTOSTART));
            SetOwnCheck(GetDlgItem(hDlg, IDC_AUTOSTART), g_autostart);
            break;
        case IDC_SHOWONSTART:
        case IDC_FOLLOW:
        case IDC_EDITMODE:
        case IDC_RIGHTHIDE:
        case IDC_OUTLINE_CHECK:
        {
            HWND hBtn = GetDlgItem(hDlg, LOWORD(wParam));
            if (hBtn && IsOwnCheckId(LOWORD(wParam))) {
                SetOwnCheck(hBtn, !GetOwnCheck(hBtn));
            }
            if (LOWORD(wParam) == IDC_OUTLINE_CHECK) {
                g_set.outlineEnabled = GetOwnCheck(GetDlgItem(hDlg, IDC_OUTLINE_CHECK));
                if (g_hSettingsDlg) {
                    UpdateColorRailVisibility(g_hSettingsDlg);
                    InvalidateRect(g_hSettingsDlg, NULL, FALSE);
                }
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
                break;
            }
            g_set.showOnStart = GetOwnCheck(GetDlgItem(hDlg, IDC_SHOWONSTART));
            g_set.followMonitor = GetOwnCheck(GetDlgItem(hDlg, IDC_FOLLOW));
            g_set.editMode = GetOwnCheck(GetDlgItem(hDlg, IDC_EDITMODE));
            g_set.rightHide = GetOwnCheck(GetDlgItem(hDlg, IDC_RIGHTHIDE));
            if (LOWORD(wParam) == IDC_EDITMODE)
                ApplyWindowStyles();
            break;
        }

        case IDC_DOT_CHECK:
        case IDC_DOT_OUTLINE:
        case IDC_CIRCLE_CHECK:
        case IDC_CIRCLE_OUTLINE:
        {
            HWND hBtn = GetDlgItem(hDlg, LOWORD(wParam));
            const bool on = !GetOwnCheck(hBtn);
            SetOwnCheck(hBtn, on);
            switch (LOWORD(wParam)) {
            case IDC_DOT_CHECK: g_set.dotEnabled = on; break;
            case IDC_DOT_OUTLINE: g_set.dotOutline = on; break;
            case IDC_CIRCLE_CHECK: g_set.circleEnabled = on; break;
            case IDC_CIRCLE_OUTLINE: g_set.circleOutline = on; break;
            }
            if (g_hSettingsDlg) UpdateColorRailVisibility(g_hSettingsDlg);
            RefreshSettingsPreview(hDlg);
            RenderOverlay();
            break;
        }

        case IDC_OUTLINE_COLOR:
        {
            if (PickColorModern(hDlg, &g_set.outlineColor)) {
                InvalidateRect(GetDlgItem(hDlg, IDC_OUTLINE_COLOR), NULL, FALSE);
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
            }
            break;
        }
        case IDC_PROFILE_SAVE: // overwrite the selected profile
        {
            wchar_t name[128];
            GetProfileNameFromCombo(hDlg, name, 128);
            if (!name[0]) {
                MessageBoxW(GetAncestor(hDlg, GA_ROOT),
                    Tr(L"Choose a profile to overwrite, or type a name below and press \"Save as new\"."),
                    Tr(L"Save profile"), MB_OK | MB_ICONINFORMATION);
                break;
            }
            SaveProfile(name, g_set);
            g_activeProfile = name;
            break;
        }
        case IDC_PROFILE_ADD:
        {
            HWND root = GetAncestor(hDlg, GA_ROOT);
            wchar_t raw[128] = {};
            GetDlgItemTextW(hDlg, IDC_PROFILE_NAME, raw, 128);
            // INI section names can't hold [ ] and lose surrounding spaces
            std::wstring name = raw;
            const size_t first = name.find_first_not_of(L" \t");
            const size_t last = name.find_last_not_of(L" \t");
            name = (first == std::wstring::npos) ? L"" : name.substr(first, last - first + 1);
            if (name.empty() || name.find_first_of(L"[]") != std::wstring::npos) {
                MessageBoxW(root, name.empty() ? Tr(L"Type a name for the new profile first.")
                        : Tr(L"Profile names can't contain [ or ]."),
                    Tr(L"Save profile"), MB_OK | MB_ICONINFORMATION);
                SetFocus(GetDlgItem(hDlg, IDC_PROFILE_NAME));
                break;
            }
            if (FindProfile(ListProfiles(), name) >= 0) {
                const std::wstring q = Tr(L"Profile \"") + name + Tr(L"\" already exists. Overwrite it?");
                if (MessageBoxW(root, q.c_str(), Tr(L"Save profile"),
                        MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK)
                    break;
            }
            SaveProfile(name, g_set);
            g_activeProfile = name;
            SetDlgItemTextW(hDlg, IDC_PROFILE_NAME, L"");
            LoadProfileList(GetDlgItem(hDlg, IDC_PROFILE_COMBO));
            InvalidateRect(GetDlgItem(hDlg, IDC_PROFILE_COMBO), NULL, FALSE);
            break;
        }
        case IDC_PROFILE_DELETE:
        {
            wchar_t name[128];
            GetProfileNameFromCombo(hDlg, name, 128);
            if (wcslen(name) > 0) {
                std::wstring q = Tr(L"Delete profile \"") + std::wstring(name) + Tr(L"\"?\n\nThis can't be undone.");
                if (MessageBoxW(GetAncestor(hDlg, GA_ROOT), q.c_str(), Tr(L"Delete profile"),
                        MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
                    break;
                std::wstring section = L"profile_" + std::wstring(name);
                WritePrivateProfileStringW(section.c_str(), NULL, NULL, ProfilesPath().c_str());
                WritePrivateProfileStringW(NULL, NULL, NULL, ProfilesPath().c_str());
                if (_wcsicmp(g_activeProfile.c_str(), name) == 0) g_activeProfile.clear();
                LoadProfileList(GetDlgItem(hDlg, IDC_PROFILE_COMBO));
                InvalidateRect(GetDlgItem(hDlg, IDC_PROFILE_COMBO), NULL, FALSE);
            }
            break;
        }
        case IDC_PROFILE_COMBO:
            if (HIWORD(wParam) == CBN_DROPDOWN || HIWORD(wParam) == CBN_CLOSEUP)
                InvalidateRect(GetDlgItem(hDlg, IDC_PROFILE_COMBO), NULL, FALSE);
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                wchar_t name[256] = {};
                HWND cb = GetDlgItem(hDlg, IDC_PROFILE_COMBO);
                const int idx = (int)SendMessageW(cb, CB_GETCURSEL, 0, 0);
                if (idx >= 0) {
                    SendMessageW(cb, CB_GETLBTEXT, idx, (LPARAM)name);
                    ApplyProfile(name);
                    if (g_hSettingsDlg) UpdateColorRailVisibility(g_hSettingsDlg);
                    RefreshSettingsPreview(hDlg);
                }
            }
            break;

        case IDC_SHARE_COPY:
            if (g_set.mode != Mode::SHAPE) {
                SetDlgItemTextW(hDlg, IDC_SHARE_STATUS, Tr(L"PNG crosshairs can't be shared as a code."));
            }
            else {
                const std::wstring code = EncodeShareCode(g_set);
                SetDlgItemTextW(hDlg, IDC_SHARE_STATUS, SetClipboardText(hDlg, code)
                    ? (Tr(L"Copied: ") + code).c_str() : Tr(L"Couldn't access the clipboard. Try again."));
            }
            break;
        case IDC_SHARE_PASTE:
            if (DecodeShareCode(GetClipboardText(hDlg), g_set)) {
                g_activeProfile.clear();
                SendDlgItemMessageW(hDlg, IDC_PROFILE_COMBO, CB_SETCURSEL, (WPARAM)-1, 0);
                InvalidateRect(GetDlgItem(hDlg, IDC_PROFILE_COMBO), NULL, FALSE);
                SetDlgItemTextW(hDlg, IDC_SHARE_STATUS, Tr(L"Crosshair applied. Press Save to keep it."));
                if (g_hSettingsDlg) UpdateColorRailVisibility(g_hSettingsDlg);
                RefreshSettingsPreview(hDlg);
                RenderOverlay();
            }
            else {
                SetDlgItemTextW(hDlg, IDC_SHARE_STATUS, Tr(L"No valid crosshair code in the clipboard."));
            }
            break;

        case IDC_HOTKEY_TOGGLE_SET:
        case IDC_HOTKEY_CYCLE_SET:
        case IDC_HOTKEY_PROFILE_SET:
            if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_HOTKEY_CAPTURE), hDlg, HotkeyCapDlgProc, 0) == IDOK) {
                struct { int setId; UINT* mod; UINT* vk; const bool* regOk; const wchar_t* name; } keys[] = {
                    { IDC_HOTKEY_TOGGLE_SET, &g_toggle_mod, &g_toggle_vk, &g_toggleRegOk, Tr(L"Toggle visibility") },
                    { IDC_HOTKEY_CYCLE_SET, &g_cycle_mod, &g_cycle_vk, &g_cycleRegOk, Tr(L"Cycle style") },
                    { IDC_HOTKEY_PROFILE_SET, &g_profile_mod, &g_profile_vk, &g_profileRegOk, Tr(L"Next profile") },
                };
                bool taken = false;
                for (auto& k : keys) {
                    if (k.setId != LOWORD(wParam) && *k.vk && *k.vk == g_capture_vk && *k.mod == g_capture_mod) {
                        MessageBoxW(hDlg, (std::wstring(Tr(L"That shortcut is already used for \"")) + k.name + L"\".").c_str(),
                            Tr(L"Hotkey"), MB_OK | MB_ICONINFORMATION);
                        taken = true;
                    }
                }
                if (taken) break;
                for (auto& k : keys) {
                    if (k.setId != LOWORD(wParam)) continue;
                    *k.mod = g_capture_mod;
                    *k.vk = g_capture_vk;
                    RegisterOverlayHotkeys();
                    UpdateHotkeyLabels(hDlg);
                    if (!*k.regOk) {
                        std::wstring m = FormatHotkeyString(g_capture_mod, g_capture_vk) +
                            Tr(L" is already taken by another application, so it won't work.\n\nPick a different shortcut.");
                        MessageBoxW(hDlg, m.c_str(), Tr(L"Hotkey"), MB_OK | MB_ICONWARNING);
                    }
                }
            }
            break;
        case IDC_HOTKEY_PROFILE_CLEAR:
            g_profile_mod = g_profile_vk = 0;
            RegisterOverlayHotkeys();
            UpdateHotkeyLabels(hDlg);
            break;
        case IDC_HOTKEY_TOGGLE_CLEAR:
            g_toggle_mod = g_toggle_vk = 0;
            RegisterOverlayHotkeys();
            UpdateHotkeyLabels(hDlg);
            break;
        case IDC_HOTKEY_CYCLE_CLEAR:
            g_cycle_mod = g_cycle_vk = 0;
            RegisterOverlayHotkeys();
            UpdateHotkeyLabels(hDlg);
            break;

        case IDC_RESET_DEFAULTS:
            if (MessageBoxW(GetAncestor(hDlg, GA_ROOT),
                    Tr(L"Reset the crosshair, behavior and hotkeys to defaults?\n\nPress Save to keep the reset, or Cancel to undo it."),
                    Tr(L"Reset to defaults"), MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK)
                break;
            // Applied live only — Save persists it, Cancel restores the snapshot
            EnsureDefaultSettings();
            g_autostart = false;
            ApplyWindowStyles();
            RegisterOverlayHotkeys();
            RenderOverlay();
            {
                HWND hParent = GetParent(hDlg);
                if (hParent) {
                    for (int i = 0; i < kTabCount; ++i)
                        RecreateSettingsTab(hParent, i);
                    SwitchTab(hParent, g_settingsNav);
                }
            }
            break;
        }
        break;

    case WM_HSCROLL:
    {
        HWND hCtl = (HWND)lParam;
        const int pos = (int)SendMessageW(hCtl, TBM_GETPOS, 0, 0);
        if (const SliderDef* def = FindSliderDef(GetDlgCtrlID(hCtl))) {
            if (def->get(g_set) != pos) def->set(g_set, pos);
            SetDlgItemInt(hDlg, def->edit, pos, FALSE);
        }

        RefreshSettingsPreview(hDlg);
        RequestLiveVisuals(hDlg, LOWORD(wParam) == TB_ENDTRACK);
    }
    break;

    }
    return FALSE;
}



static void PositionTabPage(HWND parent, HWND page)
{
    if (!parent || !page) return;
    HWND hHost = GetDlgItem(parent, IDC_CONTENT_HOST);
    RECT rc = {};
    if (hHost) {
        GetWindowRect(hHost, &rc);
        MapWindowPoints(NULL, parent, (LPPOINT)&rc, 2);
    }
    else {
        RECT u = { 168, 20, 168 + 380, 440 };
        MapDlgU(parent, &u);
        rc = u;
    }
    SetWindowPos(page, HWND_TOP,
        rc.left, rc.top,
        rc.right - rc.left,
        rc.bottom - rc.top,
        SWP_NOACTIVATE);
}

static void ApplyScaledComboMetrics(HWND hDlg)
{
    if (!hDlg) return;
    const int ih = max(18, Ui(28));
    const int ids[] = { IDC_MODE_COMBO, IDC_CROSS_COMBO, IDC_PROFILE_COMBO };
    for (int id : ids) {
        HWND h = GetDlgItem(hDlg, id);
        if (!h) continue;
        SendMessageW(h, CB_SETITEMHEIGHT, (WPARAM)-1, ih);
        SendMessageW(h, CB_SETITEMHEIGHT, 0, ih);
        ApplyWindowRoundRgn(h, Ui(12));
    }
}

static void RecreateSettingsTab(HWND parent, int index)
{
    if (!parent || index < 0 || index >= kTabCount) return;
    const int dlgIds[kTabCount] = { IDD_TAB_APPEARANCE, IDD_TAB_BEHAVIOR, IDD_TAB_PROFILES, IDD_TAB_LAYERS };
    if (g_hSettingsTabs[index]) {
        if (g_hCurrentTab == g_hSettingsTabs[index])
            g_hCurrentTab = NULL;
        ForgetDesignSubtree(g_hSettingsTabs[index]);
        DestroyWindow(g_hSettingsTabs[index]);
        g_hSettingsTabs[index] = NULL;
    }
    g_hSettingsTabs[index] = CreateDialogParamW(
        g_hInst, MAKEINTRESOURCEW(dlgIds[index]), parent, TabChildProc, (LPARAM)dlgIds[index]);
    if (!g_hSettingsTabs[index]) return;
    LONG st = GetWindowLongW(g_hSettingsTabs[index], GWL_STYLE);
    SetWindowLongW(g_hSettingsTabs[index], GWL_STYLE, st | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);

    // Template coords are design (fit 1.0) — store, then apply current scale absolutely
    {
        HWND host = GetDlgItem(parent, IDC_CONTENT_HOST);
        bool placed = false;
        if (host) {
            for (const auto& e : g_uiDesignRects) {
                if (e.hwnd == host) {
                    UpsertDesignRect(g_hSettingsTabs[index], parent, e.x, e.y, e.w, e.h);
                    placed = true;
                    break;
                }
            }
        }
        if (!placed) {
            RECT r{};
            GetWindowRect(g_hSettingsTabs[index], &r);
            MapWindowPoints(nullptr, parent, (LPPOINT)&r, 2);
            UpsertDesignRect(g_hSettingsTabs[index], parent,
                r.left, r.top, max(1, r.right - r.left), max(1, r.bottom - r.top));
        }
        CaptureDesignSubtree(g_hSettingsTabs[index], true);
    }
    // The maximized layout only places the current page
    if (index == g_settingsNav) g_hCurrentTab = g_hSettingsTabs[index];
    ApplyAdaptiveSettingsLayout(parent);
    ApplyScaledComboMetrics(g_hSettingsTabs[index]);
    LayoutOffsetEdits(g_hSettingsTabs[index]);
    StyleSectionLabels(g_hSettingsTabs[index]);
    // Tab already placed by adaptive layout; keep metrics/fonts fresh
    ThemeControlTree(g_hSettingsTabs[index]);
    ShowWindow(g_hSettingsTabs[index], (index == g_settingsNav) ? SW_SHOW : SW_HIDE);
    if (index == g_settingsNav) {
        g_hCurrentTab = g_hSettingsTabs[index];
        InvalidateRect(g_hSettingsTabs[index], NULL, TRUE);
    }
}

static void EnsureSettingsTabs(HWND parent)
{
    // Only the active tab exists — prevents stacked-text bleed from sibling pages
    for (int i = 0; i < kTabCount; ++i) {
        if (i == g_settingsNav) {
            if (!g_hSettingsTabs[i])
                RecreateSettingsTab(parent, i);
            else
                PositionTabPage(parent, g_hSettingsTabs[i]);
        }
        else if (g_hSettingsTabs[i]) {
            if (g_hCurrentTab == g_hSettingsTabs[i])
                g_hCurrentTab = NULL;
            ForgetDesignSubtree(g_hSettingsTabs[i]);
            DestroyWindow(g_hSettingsTabs[i]);
            g_hSettingsTabs[i] = NULL;
        }
    }
}

static void SwitchTab(HWND hParent, int tabIndex)
{
    if (!hParent || tabIndex < 0 || tabIndex >= kTabCount) return;
    DestroyBehaviorTooltip();
    g_settingsNav = tabIndex;

    for (int i = 0; i < kTabCount; ++i) {
        if (i == tabIndex) continue;
        if (g_hSettingsTabs[i]) {
            if (g_hCurrentTab == g_hSettingsTabs[i])
                g_hCurrentTab = NULL;
            ForgetDesignSubtree(g_hSettingsTabs[i]);
            DestroyWindow(g_hSettingsTabs[i]);
            g_hSettingsTabs[i] = NULL;
        }
    }

    UpdateNavSelection(hParent, tabIndex);
    RecreateSettingsTab(hParent, tabIndex);
    g_hCurrentTab = g_hSettingsTabs[tabIndex];
    if (g_hCurrentTab) {
        ShowWindow(g_hCurrentTab, SW_SHOW);
        InvalidateRect(g_hCurrentTab, NULL, TRUE);
    }
    // Creating the page re-applies template positions to the shell: lay the color card out again
    UpdateColorRailVisibility(hParent);

    HWND hPreview = GetDlgItem(hParent, IDC_PREVIEW);
    if (hPreview)
        InvalidateRect(hPreview, NULL, FALSE);
}

// The crosshair was changed from outside the page (hotkey, tray): show the new values.
// Posted, because the page must not be destroyed while one of its handlers is running.
static void RefreshOpenSettingsTab()
{
    if (g_settingsDialogOpen && g_hSettingsDlg)
        PostMessageW(g_hSettingsDlg, WM_APP_REFRESH_TAB, 0, 0);
}

static void DestroySettingsTabs()
{
    for (int i = 0; i < kTabCount; ++i) {
        if (g_hSettingsTabs[i]) {
            ForgetDesignSubtree(g_hSettingsTabs[i]);
            DestroyWindow(g_hSettingsTabs[i]);
            g_hSettingsTabs[i] = NULL;
        }
    }
    g_hCurrentTab = NULL;
    g_hSettingsDlg = NULL;
    ResetUiFitScale();
}



static INT_PTR CALLBACK SettingsDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    static HWND hPreview = NULL;

    switch (msg)
    {
    case WM_INITDIALOG:
    {
        g_snapThemeDark = g_uiThemeDark;
        g_snapLangRu = g_langRu;
        g_autostart = IsAutostartOn();
        TranslateTree(dlg);
        g_settingsDialogOpen = true;
        g_settingsNav = 0;
        g_hSettingsDlg = dlg;
        g_settingsSnapshot = g_set;
        g_snapToggleMod = g_toggle_mod;
        g_snapToggleVk = g_toggle_vk;
        g_snapCycleMod = g_cycle_mod;
        g_snapCycleVk = g_cycle_vk;
        g_snapProfileMod = g_profile_mod;
        g_snapProfileVk = g_profile_vk;
        g_snapActiveProfile = g_activeProfile;

        // Template size by default (readable); user can resize — content scales with the window
        InitSettingsUiScale(dlg);

        TryEnableWin11Styling(dlg, g_uiThemeDark);
        ApplySettingsWindowChrome(dlg, g_uiThemeDark);
        ThemeControlTree(dlg);

        HWND host = GetDlgItem(dlg, IDC_CONTENT_HOST);
        if (host) ShowWindow(host, SW_HIDE);

        if (g_fontUiSmall) {
            SendDlgItemMessageW(dlg, IDC_PREVIEW_TITLE, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
            SendDlgItemMessageW(dlg, IDC_FOOTER_HINT, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);
        }

        hPreview = GetDlgItem(dlg, IDC_PREVIEW);
        if (hPreview) {
            g_PreviewOrigProc = (WNDPROC)SetWindowLongPtrW(
                hPreview, GWLP_WNDPROC, (LONG_PTR)PreviewProc);
        }

        EnsureSettingsTabs(dlg);
        SwitchTab(dlg, 0);

        LayoutSquarePresets(dlg);
        UpdateColorRailVisibility(dlg);
        if (g_fontUiBold)
            SendDlgItemMessageW(dlg, IDC_COLOR_TITLE, WM_SETFONT, (WPARAM)g_fontUiBold, TRUE);
        if (g_fontUiSmall)
            SendDlgItemMessageW(dlg, IDC_OUTLINE_COLOR_LBL, WM_SETFONT, (WPARAM)g_fontUiSmall, TRUE);

        if (hPreview) {
            InvalidateRect(hPreview, NULL, FALSE);
            UpdateWindow(hPreview);
        }
        return TRUE;
    }

    case WM_APP_REFRESH_TAB:
        // Not while a modal child (color picker, message box) is up over the page
        if (IsWindowEnabled(dlg)) {
            SwitchTab(dlg, g_settingsNav);
            UpdateColorRailVisibility(dlg);
        }
        return TRUE;

    case WM_GETMINMAXINFO:
    {
        // Maximize to the monitor work area
        MINMAXINFO* mmi = (MINMAXINFO*)lParam;
        RECT wa{};
        GetMonitorWorkArea(dlg, &wa);
        mmi->ptMaxPosition.x = wa.left;
        mmi->ptMaxPosition.y = wa.top;
        mmi->ptMaxSize.x = wa.right - wa.left;
        mmi->ptMaxSize.y = wa.bottom - wa.top;
        return 0;
    }

    case WM_SIZE:
        // Maximize / restore — reflow so preview and all controls stay visible
        if (!g_uiScaling && wParam != SIZE_MINIMIZED)
            FitSettingsToClient(dlg);
        return TRUE;

    case WM_TIMER:
        if (wParam == kLivePreviewTimer) {
            KillTimer(dlg, kLivePreviewTimer);
            if (g_livePreviewPending) {
                g_livePreviewPending = false;
                g_lastLivePreviewMs = GetTickCount();
                RenderOverlay();
                HWND prev = GetDlgItem(dlg, IDC_PREVIEW);
                if (prev) InvalidateRect(prev, NULL, FALSE);
            }
            return TRUE;
        }
        break;

    case WM_ERASEBKGND:
        EnsureUiBrushes();
        PaintSettingsChrome(dlg, (HDC)wParam);
        return TRUE;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(dlg, &ps);
        EnsureUiBrushes();
        PaintSettingsChrome(dlg, hdc);
        EndPaint(dlg, &ps);
        return TRUE;
    }

    case WM_CTLCOLORDLG:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColBg);
        return (INT_PTR)g_brPanelDark;
    }
    case WM_CTLCOLORSTATIC:
    {
        HWND hCtl = (HWND)lParam;
        HDC hdc = (HDC)wParam;
        EnsureUiBrushes();
        int id = GetDlgCtrlID(hCtl);
        if (id == IDC_PREVIEW) {
            SetBkMode(hdc, OPAQUE);
            SetBkColor(hdc, kColPreviewBg);
            return (INT_PTR)g_brPreviewBg;
        }
        SetBkMode(hdc, TRANSPARENT);
        // Labels on the color card must use surface brush — bg brush = black bars
        if (id == IDC_COLOR_TITLE || id == IDC_OUTLINE_COLOR_LBL) {
            SetTextColor(hdc, id == IDC_COLOR_TITLE ? kColText : kColMuted);
            SetBkColor(hdc, kColSurface);
            return (INT_PTR)g_brPanelLight;
        }
        if (id == IDC_COLOR_TITLE) SetTextColor(hdc, kColText);
        else SetTextColor(hdc, kColMuted);
        SetBkColor(hdc, kColBg);
        return (INT_PTR)g_brPanelDark;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColSurface2);
        return (INT_PTR)g_brEditDark;
    }
    case WM_CTLCOLORBTN:
    {
        EnsureUiBrushes();
        HDC hdc = (HDC)wParam;
        HWND hCtl = (HWND)lParam;
        int id = GetDlgCtrlID(hCtl);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kColText);
        if (id == IDC_COLOR_BUTTON || id == IDC_OUTLINE_COLOR ||
            (id >= IDC_PRESET_COLOR0 && id <= IDC_PRESET_COLOR5)) {
            SetBkColor(hdc, kColSurface);
            return (INT_PTR)g_brPanelLight;
        }
        SetBkColor(hdc, kColBg);
        return (INT_PTR)g_brPanelDark;
    }
    case WM_DRAWITEM:
        DrawOwnerButton((DRAWITEMSTRUCT*)lParam);
        return TRUE;

    case WM_CLOSE:
        g_settingsDialogOpen = false;
        DestroySettingsTabs();
        RestoreSettingsDialogSnapshot();
        EndDialog(dlg, IDCANCEL);
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDCANCEL:
            g_settingsDialogOpen = false;
            DestroySettingsTabs();
            RestoreSettingsDialogSnapshot();
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_NAV_APPEARANCE:
            SwitchTab(dlg, 0);
            return TRUE;
        case IDC_NAV_BEHAVIOR:
            SwitchTab(dlg, 1);
            return TRUE;
        case IDC_NAV_PROFILES:
            SwitchTab(dlg, 2);
            return TRUE;
        case IDC_NAV_LAYERS:
            SwitchTab(dlg, 3);
            return TRUE;
        case IDC_PREVIEW_ACTUAL:
        case IDC_PREVIEW_FIT:
        case IDC_PREVIEW_BG:
            if (LOWORD(wParam) == IDC_PREVIEW_BG) g_previewLight = !g_previewLight;
            else g_previewFit = (LOWORD(wParam) == IDC_PREVIEW_FIT);
            WriteStringToIni(L"UI", L"previewFit", g_previewFit ? L"1" : L"0");
            WriteStringToIni(L"UI", L"previewLight", g_previewLight ? L"1" : L"0");
            for (int id : { IDC_PREVIEW_ACTUAL, IDC_PREVIEW_FIT, IDC_PREVIEW_BG, IDC_PREVIEW })
                InvalidateRect(GetDlgItem(dlg, id), NULL, FALSE);
            return TRUE;
        case IDC_COLOR_BUTTON:
        {
            if (PickColorModern(dlg, &g_set.color)) {
                InvalidateRect(GetDlgItem(dlg, IDC_COLOR_BUTTON), NULL, FALSE);
                for (int i = 0; i < 6; ++i)
                    InvalidateRect(GetDlgItem(dlg, IDC_PRESET_COLOR0 + i), NULL, FALSE);
                if (g_hCurrentTab) RefreshSettingsPreview(g_hCurrentTab);
                RenderOverlay();
            }
            return TRUE;
        }
        case IDC_PRESET_COLOR0:
        case IDC_PRESET_COLOR1:
        case IDC_PRESET_COLOR2:
        case IDC_PRESET_COLOR3:
        case IDC_PRESET_COLOR4:
        case IDC_PRESET_COLOR5:
        {
            static const COLORREF kPresets[6] = {
                RGB(255, 255, 255), RGB(0, 255, 128), RGB(0, 200, 255),
                RGB(255, 60, 60), RGB(255, 200, 0), RGB(180, 100, 255)
            };
            int idx = LOWORD(wParam) - IDC_PRESET_COLOR0;
            if (idx >= 0 && idx < 6) {
                g_set.color = kPresets[idx];
                InvalidateRect(GetDlgItem(dlg, IDC_COLOR_BUTTON), NULL, FALSE);
                for (int i = 0; i < 6; ++i)
                    InvalidateRect(GetDlgItem(dlg, IDC_PRESET_COLOR0 + i), NULL, FALSE);
                if (g_hCurrentTab) RefreshSettingsPreview(g_hCurrentTab);
                RenderOverlay();
            }
            return TRUE;
        }
        case IDC_OUTLINE_COLOR:
        {
            if (PickColorModern(dlg, &g_set.outlineColor)) {
                InvalidateRect(GetDlgItem(dlg, IDC_OUTLINE_COLOR), NULL, FALSE);
                if (g_hCurrentTab) RefreshSettingsPreview(g_hCurrentTab);
                RenderOverlay();
            }
            return TRUE;
        }
        case IDOK:
            // Enter in a number box confirms the number instead of closing the window
            if (GetFocus() && FindSliderDef(GetDlgCtrlID(GetFocus()))) {
                HWND f = GetFocus();
                if (GetParent(f) == g_hCurrentTab && GetDlgCtrlID(f) != FindSliderDef(GetDlgCtrlID(f))->slider) {
                    SendMessageW(g_hCurrentTab, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(f), EN_KILLFOCUS), (LPARAM)f);
                    SendMessageW(f, EM_SETSEL, 0, -1);
                    return TRUE;
                }
            }
            // Enter in the profile name box saves the profile, not the whole dialog
            if (g_hCurrentTab && GetFocus() && GetFocus() == GetDlgItem(g_hCurrentTab, IDC_PROFILE_NAME)) {
                SendMessageW(g_hCurrentTab, WM_COMMAND, MAKEWPARAM(IDC_PROFILE_ADD, BN_CLICKED), 0);
                return TRUE;
            }
            g_settingsDialogOpen = false;
            DestroySettingsTabs();
            SaveSettingsToConfig();
            if (!SetAutostart(g_autostart))
                MessageBoxW(dlg, Tr(L"Couldn't change the \"Start with Windows\" setting."), L"Crosshair Overlay", MB_OK | MB_ICONWARNING);
            ApplyWindowStyles();
            RegisterOverlayHotkeys();
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        break;

    case WM_DESTROY:
        g_settingsDialogOpen = false;
        DestroySettingsTabs();
        break;
    }
    return FALSE;
}

// ---------- Apply window styles ----------
static void ApplyWindowStyles()
{
    LONG ex = GetWindowLongW(g_hOverlay, GWL_EXSTYLE);
    if (!g_set.editMode) ex |= WS_EX_TRANSPARENT; else ex &= ~WS_EX_TRANSPARENT;
    ex |= WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    SetWindowLongW(g_hOverlay, GWL_EXSTYLE, ex);
    RenderOverlay();
}

// ---------- Low-level mouse hook ----------
LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    if (nCode >= 0 && g_set.rightHide)
    {
        if (wParam == WM_RBUTTONDOWN) PostMessageW(g_hOverlay, WM_USER + 201, 0, 0);
        else if (wParam == WM_RBUTTONUP) PostMessageW(g_hOverlay, WM_USER + 202, 0, 0);
    }
    return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
}

// ---------- Preview ----------
static void PaintPreviewControl(HWND hPreview, HDC hdc,
    bool isPng, int idx, COLORREF color, int size, int thickness, int gap, int opacity)
{
    RECT rc; GetClientRect(hPreview, &rc);
    const int w = max(1, rc.right - rc.left);
    const int h = max(1, rc.bottom - rc.top);

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);

    // Clear with dialog bg so AA round corners blend cleanly
    HBRUSH clear = CreateSolidBrush(kColBg);
    FillRect(mem, &rc, clear);
    DeleteObject(clear);

    // Independent of the UI theme: the user picks what to check the contrast against
    const COLORREF previewBg = g_previewLight ? RGB(226, 228, 232) : RGB(16, 16, 20);
    const COLORREF previewCell = g_previewLight ? RGB(250, 250, 252) : RGB(42, 42, 50);
    const int radius = Ui(20);
    FillRoundRectGdi(mem, rc, radius, previewBg, previewBg);

    // Checkerboard clipped to rounded interior via GDI+
    {
        Graphics gClip(mem);
        gClip.SetSmoothingMode(SmoothingModeAntiAlias);
        GraphicsPath clipPath;
        const int d = radius * 2;
        clipPath.AddArc(1, 1, d, d, 180, 90);
        clipPath.AddArc(w - d - 2, 1, d, d, 270, 90);
        clipPath.AddArc(w - d - 2, h - d - 2, d, d, 0, 90);
        clipPath.AddArc(1, h - d - 2, d, d, 90, 90);
        clipPath.CloseFigure();
        gClip.SetClip(&clipPath);

        const int cell = max(6, Ui(12));
        SolidBrush cellBr(Color(255, GetRValue(previewCell), GetGValue(previewCell), GetBValue(previewCell)));
        for (int y = 0; y < h; y += cell) {
            for (int x = 0; x < w; x += cell) {
                if (((x / cell) + (y / cell)) & 1)
                    gClip.FillRectangle(&cellBr, x, y, min(cell, w - x), min(cell, h - y));
            }
        }
    }

    // Draw the crosshair opaque into its own layer, then composite it once with the
    // opacity — same model as the overlay, so the preview matches what's on screen.
    {
        Settings s = g_set;
        s.mode = isPng ? Mode::PNG : Mode::SHAPE;
        if (isPng) s.pngIndex = idx; else s.shape = (ShapeType)idx;
        s.color = color;
        s.size = size;
        s.thickness = thickness;
        s.gap = gap;

        // 1:1 = real pixels, cropped at the edge. Fit = whole crosshair, zoomed by whole
        // steps when small (so single pixels are visible) or shrunk when too large.
        int lw = w, lh = h;
        int cx = w / 2, cy = h / 2;
        float zoom = 1.f;
        if (g_previewFit) {
            const int half = CrosshairHalfExtent(s) + 2;
            lw = lh = half * 2;
            cx = cy = half;
            zoom = (float)max(16, min(w, h) - Ui(24)) / (float)lw;
            if (zoom >= 1.f) zoom = (float)min(12, (int)zoom);
        }
        else {
            const int lim = max(8, min(w, h) / 2 - 12);
            cx += max(-lim, min(lim, g_set.offsetX / 2));
            cy += max(-lim, min(lim, g_set.offsetY / 2));
        }

        Bitmap layer(lw, lh, PixelFormat32bppPARGB);
        {
            Graphics lg(&layer);
            lg.Clear(Color(0, 0, 0, 0));
            lg.SetCompositingQuality(CompositingQualityHighQuality);
            DrawCrosshairOpaque(lg, cx, cy, s);
        }

        Graphics g(mem);
        g.SetClip(Rect(Ui(4), Ui(4), w - Ui(8), h - Ui(8)));
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetInterpolationMode(zoom >= 1.f ? InterpolationModeNearestNeighbor : InterpolationModeHighQualityBicubic);
        const REAL a = (REAL)max(0, min(255, opacity)) / 255.f;
        ColorMatrix cm = {
            1, 0, 0, 0, 0,
            0, 1, 0, 0, 0,
            0, 0, 1, 0, 0,
            0, 0, 0, a, 0,
            0, 0, 0, 0, 1
        };
        ImageAttributes ia;
        ia.SetColorMatrix(&cm, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
        const int dw = (int)(lw * zoom), dh = (int)(lh * zoom);
        g.DrawImage(&layer, Rect((w - dw) / 2, (h - dh) / 2, dw, dh), 0, 0, lw, lh, UnitPixel, &ia);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}


LRESULT CALLBACK PreviewProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        PaintPreviewControl(
            hWnd,
            hdc,
            (g_set.mode == Mode::PNG),
            (g_set.mode == Mode::PNG) ? g_set.pngIndex : (int)g_set.shape,
            g_set.color,
            g_set.size,
            g_set.thickness,
            g_set.gap,
            g_set.opacity
        );
        EndPaint(hWnd, &ps);
        return 0;
    }
    }
    return CallWindowProcW(g_PreviewOrigProc, hWnd, msg, wParam, lParam);
}

// Cover `mon` with the overlay. Re-renders only when the rect actually changed
// (monitor switch, resolution change) — otherwise at most re-asserts topmost.
static void PlaceOverlayOnMonitor(HMONITOR mon, bool reassertTopmost)
{
    MONITORINFO mi{ sizeof(mi) };
    if (!g_hOverlay || !mon || !GetMonitorInfoW(mon, &mi)) return;
    RECT cur{};
    GetWindowRect(g_hOverlay, &cur);
    if (!EqualRect(&cur, &mi.rcMonitor)) {
        SetWindowPos(g_hOverlay, HWND_TOPMOST,
            mi.rcMonitor.left, mi.rcMonitor.top,
            mi.rcMonitor.right - mi.rcMonitor.left,
            mi.rcMonitor.bottom - mi.rcMonitor.top,
            SWP_NOACTIVATE);
        RenderOverlay();
    }
    else if (reassertTopmost && g_visible) {
        SetWindowPos(g_hOverlay, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static HMONITOR ForegroundMonitor()
{
    HWND fg = GetForegroundWindow();
    return MonitorFromWindow(fg ? fg : GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY);
}

// ---------- Tray icon / settings entry points ----------
static UINT g_msgTaskbarCreated = 0;
static const UINT WM_APP_OPEN_SETTINGS = WM_APP + 2; // sent by a second launched instance
static const UINT kTrayIconId = 1000;

static void AddTrayIcon(HWND hwnd)
{
    NOTIFYICONDATAW nid; ZeroMemory(&nid, sizeof(nid)); nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd; nid.uID = kTrayIconId; nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.uCallbackMessage = WM_APP + 1;
    nid.hIcon = LoadIconW(g_hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    StringCchCopyW(nid.szTip, ARRAYSIZE(nid.szTip), L"Crosshair Overlay");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

static void RemoveTrayIcon(HWND hwnd)
{
    NOTIFYICONDATAW nid; ZeroMemory(&nid, sizeof(nid)); nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd; nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

// Opens settings, or brings the already-open window forward (never a second copy).
static void OpenSettingsDialog()
{
    if (g_settingsDialogOpen) {
        if (g_hSettingsDlg && IsWindow(g_hSettingsDlg)) {
            if (IsIconic(g_hSettingsDlg)) ShowWindow(g_hSettingsDlg, SW_RESTORE);
            SetForegroundWindow(GetLastActivePopup(g_hSettingsDlg));
        }
        return;
    }
    DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_SETTINGS), NULL, SettingsDlgProc, 0);
    RenderOverlay();
}

// ---------- Tray menu (fast crosshair selection) ----------
static void ShowTrayMenu(HWND hwnd)
{
    POINT pt;
    GetCursorPos(&pt);

    HMENU hMenu = CreatePopupMenu();
    HMENU hSub = CreatePopupMenu();
    if (g_set.mode == Mode::PNG) {
        RefreshCustomImages();
        for (int i = 0; i < ImageChoiceCount(); ++i)
        {
            UINT flags = MF_STRING;
            if (i == CurrentImageChoice(g_set)) flags |= MF_CHECKED;
            InsertMenuW(hSub, -1, flags, TRAY_ID_BASE + i, ImageChoiceName(i).c_str());
        }
    }
    else {
        for (int i = 0; i < (int)g_shapeNames.size(); ++i)
        {
            UINT flags = MF_STRING;
            if (i == (int)g_set.shape) flags |= MF_CHECKED;
            InsertMenuW(hSub, -1, flags, TRAY_ID_BASE + 100 + i, Tr(g_shapeNames[i].c_str()));
        }
    }
    InsertMenuW(hMenu, -1, MF_POPUP, (UINT_PTR)hSub, Tr(L"Crosshair"));
    const std::vector<std::wstring> profiles = ListProfiles();
    if (!profiles.empty()) {
        HMENU hProf = CreatePopupMenu(); // destroyed together with hMenu
        const int active = FindProfile(profiles, g_activeProfile);
        for (int i = 0; i < (int)profiles.size() && i < 1000; ++i) {
            std::wstring label;
            for (wchar_t ch : profiles[i]) { label += ch; if (ch == L'&') label += L'&'; }
            InsertMenuW(hProf, -1, MF_BYPOSITION | MF_STRING | (i == active ? MF_CHECKED : 0),
                TRAY_PROFILE_BASE + i, label.c_str());
        }
        InsertMenuW(hMenu, -1, MF_BYPOSITION | MF_POPUP, (UINT_PTR)hProf, Tr(L"Profiles"));
    }
    InsertMenuW(hMenu, -1, MF_SEPARATOR, 0, NULL);
    InsertMenuW(hMenu, -1, MF_BYPOSITION | MF_STRING, TRAY_SHOW_HIDE,
        g_visible ? Tr(L"Hide Overlay") : Tr(L"Show Overlay"));
    InsertMenuW(hMenu, -1, MF_STRING, TRAY_SETTINGS, Tr(L"Settings"));
    InsertMenuW(hMenu, -1, MF_STRING, TRAY_EXIT, Tr(L"Exit"));

    SetForegroundWindow(hwnd);
    int cmd = TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, hwnd, NULL);

    DestroyMenu(hMenu); // submenus go with it

    if (cmd >= TRAY_ID_BASE && cmd < TRAY_ID_BASE + ImageChoiceCount())
    {
        g_set.mode = Mode::PNG;
        SelectImageChoice(g_set, cmd - TRAY_ID_BASE);
        PersistSettingsIfAllowed();
        RenderOverlay();
        RefreshOpenSettingsTab();
    }
    else if (cmd >= TRAY_ID_BASE + 100 && cmd < TRAY_ID_BASE + 100 + (int)g_shapeNames.size())
    {
        g_set.mode = Mode::SHAPE;
        g_set.shape = (ShapeType)(cmd - TRAY_ID_BASE - 100);
        PersistSettingsIfAllowed();
        RenderOverlay();
        RefreshOpenSettingsTab();
    }
    else if (cmd >= TRAY_PROFILE_BASE && cmd < TRAY_PROFILE_BASE + (int)profiles.size())
    {
        ApplyProfile(profiles[cmd - TRAY_PROFILE_BASE]);
        RefreshOpenSettingsTab();
    }
    else if (cmd == TRAY_SHOW_HIDE)
    {
        g_visible = !g_visible;
        ShowWindow(g_hOverlay, g_visible ? SW_SHOW : SW_HIDE);
    }
    else if (cmd == TRAY_SETTINGS)
    {
        OpenSettingsDialog();
    }
    else if (cmd == TRAY_EXIT)
    {
        PostQuitMessage(0);
    }
}


// ---------- Overlay WndProc ----------
LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
        // Settings/images are loaded once in wWinMain (g_hOverlay isn't assigned yet here)
        SetTimer(hwnd, 1001, 250, NULL); // follow
        return 0;

    case WM_HOTKEY:
        if (wParam == HK_TOGGLE) {
            g_visible = !g_visible;
            ShowWindow(hwnd, g_visible ? SW_SHOW : SW_HIDE);
            if (g_visible) RenderOverlay();
        }
        else if (wParam == HK_CYCLE) {
            CycleCrosshairStyle();
        }
        else if (wParam == HK_PROFILE) {
            CycleProfile();
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (g_set.editMode) {
            SetCapture(hwnd);
            g_draggingOverlay = true;
            GetCursorPos(&g_dragStartPt);
            g_dragStartOffX = g_set.offsetX;
            g_dragStartOffY = g_set.offsetY;
        }
        return 0;

    case WM_MOUSEMOVE:
        if (g_draggingOverlay && (wParam & MK_LBUTTON)) {
            POINT p;
            GetCursorPos(&p);
            g_set.offsetX = g_dragStartOffX + (p.x - g_dragStartPt.x);
            g_set.offsetY = g_dragStartOffY + (p.y - g_dragStartPt.y);
            RenderOverlay();
        }
        return 0;

    case WM_LBUTTONUP:
        if (g_draggingOverlay) {
            ReleaseCapture();
            g_draggingOverlay = false;
            PersistSettingsIfAllowed();
        }
        return 0;

    case WM_CAPTURECHANGED:
        g_draggingOverlay = false;
        return 0;

    case WM_USER + 201: // RMB down
        if (!g_visible) return 0;
        if (g_set.rmbHideDelay > 0) {
            SetTimer(hwnd, 2001, g_set.rmbHideDelay, NULL);
        }
        else {
            ShowWindow(hwnd, SW_HIDE);
        }
        return 0;

    case WM_USER + 202: // RMB up
        KillTimer(hwnd, 2001);
        // Only come back if the user hasn't hidden the crosshair (hotkey / tray)
        if (g_visible) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            RenderOverlay();
        }
        return 0;

    case WM_TIMER:
        if (wParam == 2001) {
            ShowWindow(hwnd, SW_HIDE);
            KillTimer(hwnd, 2001);
        }
        else if (wParam == 1001 && g_set.followMonitor) {
            PlaceOverlayOnMonitor(ForegroundMonitor(), true);
        }
        else if (wParam == 3003) {
            KillTimer(hwnd, 3003);
            OpenSettingsDialog();
        }
        else if (wParam == 3004) {
            KillTimer(hwnd, 3004);
            COLORREF c = g_set.color;
            PickColorModern(hwnd, &c);
        }
        return 0;

    case WM_APP + 1:
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU)
            ShowTrayMenu(hwnd);
        if (lParam == WM_LBUTTONDBLCLK)
            OpenSettingsDialog();
        return 0;
    case WM_DISPLAYCHANGE:
        // Resolution / layout changed: re-cover the monitor so the crosshair stays centered
        PlaceOverlayOnMonitor(g_set.followMonitor ? ForegroundMonitor()
            : MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), false);
        return 0;
    case WM_APP_OPEN_SETTINGS:
        OpenSettingsDialog();
        return 0;
    case WM_DESTROY:
    {
        UnregisterOverlayHotkeys();
        if (g_hHotkeyHost) {
            DestroyWindow(g_hHotkeyHost);
            g_hHotkeyHost = NULL;
        }
        RemoveTrayIcon(hwnd);
        KillTimer(hwnd, 1001);
        ReleaseOverlaySurface();
        if (g_mouseHook) { UnhookWindowsHookEx(g_mouseHook); g_mouseHook = NULL; }
        PostQuitMessage(0);
        return 0;
    }
    default:
        // Explorer restarted → the tray icon is gone; put it back (it's the only way in)
        if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
            AddTrayIcon(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// ---------- WinMain ----------
int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    const bool devCheck = wcsstr(GetCommandLineW(), L"--ui-check") || wcsstr(GetCommandLineW(), L"--color-check");
    // Single instance: a second launch just opens the running copy's settings
    HANDLE hInstanceMutex = CreateMutexW(NULL, TRUE, L"Local\\CrosshairARTJ.SingleInstance");
    if (hInstanceMutex && GetLastError() == ERROR_ALREADY_EXISTS && !devCheck) {
        if (HWND existing = FindWindowW(L"CrosshairOverlayClass", NULL)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(existing, WM_APP_OPEN_SETTINGS, 0, 0);
        }
        CloseHandle(hInstanceMutex);
        return 0;
    }

    InitDarkMode();

    g_hInst = hInstance;
    LoadBundledFonts();
    GdiplusStartupInput gi; GdiplusStartup(&g_gdiToken, &gi, NULL);

    // register common controls (for listview)
    INITCOMMONCONTROLSEX icx; ZeroMemory(&icx, sizeof(icx)); icx.dwSize = sizeof(icx); icx.dwICC = ICC_WIN95_CLASSES | ICC_TAB_CLASSES | ICC_BAR_CLASSES; InitCommonControlsEx(&icx);

    // register window class
    WNDCLASSEXW wc; ZeroMemory(&wc, sizeof(wc)); wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.lpszClassName = L"CrosshairOverlayClass";
    RegisterClassExW(&wc);

    int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    g_hOverlay = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, wc.lpszClassName, L"CrosshairOverlay", WS_POPUP, 0, 0, sx, sy, NULL, NULL, hInstance, NULL);

    CreateHotkeyHost(hInstance);

    // tray icon
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    AddTrayIcon(g_hOverlay);

    // mouse hook
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandleW(NULL), 0);

    // load settings
    LoadSettingsFromConfig();
    LoadAllImages();
    ApplyWindowStyles();
    RegisterOverlayHotkeys();
    if (!g_set.showOnStart) ShowWindow(g_hOverlay, SW_HIDE); else ShowWindow(g_hOverlay, SW_SHOW);

    if (wcsstr(GetCommandLineW(), L"--ui-check"))
        SetTimer(g_hOverlay, 3003, 400, NULL);
    if (wcsstr(GetCommandLineW(), L"--color-check"))
        SetTimer(g_hOverlay, 3004, 400, NULL);

    MSG msg; while (GetMessageW(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    // cleanup
    if (g_hOverlay && IsWindow(g_hOverlay)) RemoveTrayIcon(g_hOverlay);
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    for (Bitmap* b : g_images) if (b) delete b;
    ReleaseCustomBitmap();
    GdiplusShutdown(g_gdiToken);
    if (hInstanceMutex) CloseHandle(hInstanceMutex);
    return 0;
}