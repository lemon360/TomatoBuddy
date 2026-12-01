#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <gdiplus.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <memory>
#include <map>
#include <set>
#include "core.hpp"
using namespace Gdiplus;
using namespace tomato;
namespace fs = std::filesystem;
constexpr UINT TRAY = WM_APP + 1, WAKE = WM_APP + 2, ABORTREST = WM_APP + 3;
constexpr int ID_NAVFOCUS = 100, ID_NAVSTATS = 101, ID_NAVSETTINGS = 102, ID_PHASE0 = 200, ID_START = 210,
              ID_RESET = 211, ID_TASK = 212;
constexpr int ID_FOCUSMIN = 300, ID_SHORTMIN = 301, ID_LONGMIN = 302, ID_INTERVAL = 303, ID_SOUND = 310,
              ID_AUTOBREAK = 311, ID_AUTOFOCUS = 312, ID_STRICT = 313, ID_REMINDER = 314, ID_SCENE = 315, ID_SAVE = 316,
              ID_PREVIEW = 317, ID_EXPORTCSV = 320, ID_RECORDS = 321, ID_CLOSEREMINDER = 400;
HINSTANCE instance;
HWND mainWindow = nullptr, reminderWindow = nullptr;
HHOOK keyboardHook = nullptr;
HANDLE singleton = nullptr;
Timer timer;
Settings settings;
json appData;
fs::path dataPath;
bool testMode = false, benchmarkMode = false, storageFailed = false;
bool warmTrayBenchmark = false;
double warmTrayAt = 0;
std::wstring status = L"慢一点，也在向前。", activeTask;
int page = 0;
bool forceClosing = false;
std::vector<HWND> restWindows;
std::string restScene;
bool preview = false, celebrating = false;
double restBegan = 0, previewDeadline = 0, celebrationDeadline = 0;
bool eligible = false;
int testExitCode = 0, testStage = 0;
std::string testScenario;
double testDeadline = 0;
bool renderedTest = false;
HFONT uiFont = nullptr;
HBRUSH backgroundBrush = nullptr, cardBrush = nullptr;
NOTIFYICONDATAW tray{};
std::map<int, std::unique_ptr<Bitmap>> pictures;
std::map<std::tuple<int, int, int>, std::unique_ptr<Bitmap>> scaledPictures;
void clearPictures()
{
    pictures.clear();
    scaledPictures.clear();
}

struct Control
{
    HWND hwnd;
    int id, x, y, w, h, page;
};
std::vector<Control> controls;
Color ink(255, 75, 60, 50), muted(255, 155, 137, 120), red(255, 226, 116, 92), cream(255, 251, 247, 241);
double now()
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER n;
    n.LowPart = ft.dwLowDateTime;
    n.HighPart = ft.dwHighDateTime;
    return n.QuadPart / 10000000.0;
}
std::wstring wide(const std::string &s)
{
    if (s.empty())
        return L"";
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (!n)
        return L"";
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::string utf8(const std::wstring &w)
{
    if (w.empty())
        return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring readText(HWND h)
{
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, 0);
    GetWindowTextW(h, s.data(), n + 1);
    s.resize(n);
    return s;
}
HWND ctrl(int id)
{
    for (auto &c : controls)
        if (c.id == id)
            return c.hwnd;
    return nullptr;
}
void put(int id, const std::wstring &s)
{
    SetWindowTextW(ctrl(id), s.c_str());
}
bool checked(int id)
{
    return SendMessageW(ctrl(id), BM_GETCHECK, 0, 0) == BST_CHECKED;
}
void check(int id, bool v)
{
    SendMessageW(ctrl(id), BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
}
std::string timestamp()
{
    SYSTEMTIME t;
    GetSystemTime(&t);
    char b[40];
    sprintf_s(b, "%04d-%02d-%02dT%02d:%02d:%02dZ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return b;
}
std::string localDay(std::time_t t = std::time(nullptr))
{
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[16];
    strftime(b, sizeof(b), "%Y-%m-%d", &tm);
    return b;
}
std::time_t parseTime(const std::string &s)
{
    if (s.size() < 19)
        return 0;
    std::tm tm{};
    std::istringstream input(s.substr(0, 19));
    input >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%S");
    if (input.fail())
        return 0;
    auto result = _mkgmtime(&tm);
    auto offset = s.find_first_of("+-", 19);
    if (offset != s.npos && s.size() >= offset + 6)
    {
        int h = atoi(s.substr(offset + 1, 2).c_str()), m = atoi(s.substr(offset + 4, 2).c_str());
        result += (s[offset] == '+' ? -1 : 1) * (h * 3600 + m * 60);
    }
    return result;
}
std::string recordDay(const json &j)
{
    return localDay(parseTime(str(j, "FinishedAt")));
}
double minutes(const json &j)
{
    auto p = j.find("Minutes");
    return p != j.end() && p->is_number() ? std::max(0.0, p->get<double>()) : 0;
}
std::wstring number(double n)
{
    return std::to_wstring((int)std::round(n));
}
std::wstring timeText()
{
    int seconds = (int)std::ceil(timer.remaining);
    wchar_t b[32];
    swprintf_s(b, L"%02d:%02d", seconds / 60, seconds % 60);
    return b;
}
std::wstring phaseName()
{
    return timer.phase == Phase::Focus ? L"专注" : timer.phase == Phase::Short ? L"短休息" : L"长休息";
}
bool locked()
{
    return !restWindows.empty() && !preview;
}
bool save()
{
    if (testMode || benchmarkMode)
        return true;
    if (storageFailed)
        return false;
    try
    {
        appData["Settings"] = settings.write();
        appData["SettingsVersion"] = 1;
        fs::create_directories(dataPath.parent_path());
        auto tmp = dataPath;
        tmp += L".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << appData.dump(2);
        out.flush();
        if (!out)
            throw std::runtime_error("write failed");
        out.close();
        if (!MoveFileExW(tmp.c_str(), dataPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("replace failed");
        return true;
    }
    catch (...)
    {
        status = L"本地保存失败，请检查磁盘空间与权限。";
        return false;
    }
}
void load()
{
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)))
        throw std::runtime_error("local data folder unavailable");
    fs::path folder = fs::path(path) / L"TomatoBuddy";
    CoTaskMemFree(path);
    dataPath = folder / L"data-native.json";
    auto source = fs::exists(dataPath) ? dataPath : folder / L"data.json";
    appData = {{"SettingsVersion", 1},
               {"Settings", settings.write()},
               {"Sessions", json::array()},
               {"Harvests", json::array()}};
    if (testMode || benchmarkMode)
        return;
    if (fs::exists(source))
    {
        try
        {
            std::ifstream in(source, std::ios::binary);
            if (!in)
                throw std::runtime_error("read failed");
            auto incoming = json::parse(in);
            normalize(incoming, settings);
            appData = std::move(incoming);
            if (source != dataPath)
            {
                status = L"已导入旧版记录；原文件保持不变。";
                save();
            }
        }
        catch (...)
        {
            storageFailed = true;
            status = L"记录读取失败，原文件未覆盖。请备份并检查本地 JSON 文件。";
        }
    }
}
Bitmap *image(int id)
{
    auto found = pictures.find(id);
    if (found != pictures.end())
        return found->second.get();
    HRSRC r = FindResourceW(instance, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r)
        return nullptr;
    DWORD n = SizeofResource(instance, r);
    void *bytes = LockResource(LoadResource(instance, r));
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!memory)
        return nullptr;
    memcpy(GlobalLock(memory), bytes, n);
    GlobalUnlock(memory);
    IStream *stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(memory, TRUE, &stream)))
    {
        GlobalFree(memory);
        return nullptr;
    }
    std::unique_ptr<Bitmap> result;
    {
        Bitmap src(stream);
        if (src.GetLastStatus() == Ok)
        {
            result = std::make_unique<Bitmap>(src.GetWidth(), src.GetHeight(), PixelFormat32bppPARGB);
            Graphics g(result.get());
            g.DrawImage(&src, 0, 0, src.GetWidth(), src.GetHeight());
        }
    }
    stream->Release();
    if (!result)
        return nullptr;
    auto p = result.get();
    pictures[id] = std::move(result);
    return p;
}
void text(Graphics &g, const std::wstring &s, float x, float y, float width, float height, float size = 14,
          Color color = Color(255, 75, 60, 50), bool bold = false, bool center = false)
{
    Font font(L"Microsoft YaHei UI", size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    SolidBrush brush(color);
    StringFormat f;
    f.SetAlignment(center ? StringAlignmentCenter : StringAlignmentNear);
    f.SetLineAlignment(StringAlignmentCenter);
    f.SetTrimming(StringTrimmingEllipsisCharacter);
    g.DrawString(s.c_str(), -1, &font, RectF(x, y, width, height), &f, &brush);
}
void roundRect(Graphics &g, float x, float y, float w, float h, Color color, float radius = 18)
{
    GraphicsPath path;
    float d = radius * 2;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    SolidBrush b(color);
    g.FillPath(&b, &path);
}
void drawImage(Graphics &g, int id, float x, float y, float w, float h, float angle = 0, float alpha = 1)
{
    auto src = image(id);
    if (!src)
        return;
    float scale = std::min(w / src->GetWidth(), h / src->GetHeight());
    float dw = src->GetWidth() * scale, dh = src->GetHeight() * scale;
    if (std::abs(angle) < .001f && alpha >= .999f)
    {
        Matrix matrix;
        g.GetTransform(&matrix);
        PointF points[] = {PointF(x + (w - dw) / 2, y + (h - dh) / 2), PointF(x + (w + dw) / 2, y + (h + dh) / 2)};
        matrix.TransformPoints(points, 2);
        int iw = std::max(1, (int)std::round(points[1].X - points[0].X)),
            ih = std::max(1, (int)std::round(points[1].Y - points[0].Y));
        auto key = std::make_tuple(id, iw, ih);
        auto it = scaledPictures.find(key);
        if (it == scaledPictures.end())
        {
            if (scaledPictures.size() >= 24)
                scaledPictures.erase(scaledPictures.begin());
            auto raster = std::make_unique<Bitmap>(iw, ih, PixelFormat32bppPARGB);
            Graphics scaled(raster.get());
            scaled.Clear(Color(0, 0, 0, 0));
            scaled.SetInterpolationMode(InterpolationModeBilinear);
            scaled.DrawImage(src, 0, 0, iw, ih);
            it = scaledPictures.emplace(key, std::move(raster)).first;
        }
        auto state = g.Save();
        g.ResetTransform();
        g.DrawImage(it->second.get(), (int)std::round(points[0].X), (int)std::round(points[0].Y));
        g.Restore(state);
        return;
    }
    auto state = g.Save();
    g.TranslateTransform(x + w / 2, y + h / 2);
    g.RotateTransform(angle);
    ImageAttributes attributes;
    ColorMatrix matrix = {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, alpha, 0, 0, 0, 0, 0, 1};
    attributes.SetColorMatrix(&matrix);
    g.DrawImage(src, RectF(-dw / 2, -dh / 2, dw, dh), 0, 0, (REAL)src->GetWidth(), (REAL)src->GetHeight(), UnitPixel,
                alpha >= .999f ? nullptr : &attributes);
    g.Restore(state);
}
void restore();
void startRest(bool isPreview = false);
void closeRest();
void finishPhase();
void updateMain();
void setPage(int value);
void balloon(const std::wstring &title, const std::wstring &body)
{
    tray.uFlags = NIF_INFO;
    wcsncpy_s(tray.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(tray.szInfo, body.c_str(), _TRUNCATE);
    tray.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}
void updateTray()
{
    auto title = L"番茄小伴 · " + phaseName() + L" " + timeText();
    tray.uFlags = NIF_TIP;
    wcsncpy_s(tray.szTip, title.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}
void updateMain()
{
    if (!IsWindow(mainWindow))
        return;
    updateTray();
    if (!IsWindowVisible(mainWindow) || IsIconic(mainWindow))
        return;
    auto title = timer.running ? timeText() + L" · " + phaseName() + L" — 番茄小伴 原生版" : L"番茄小伴 · 原生轻量版";
    SetWindowTextW(mainWindow, title.c_str());
    if (page == 0)
    {
        put(ID_START, timer.running                       ? L"Ⅱ  暂停一下"
                      : timer.remaining != timer.duration ? L"▶  继续" + phaseName()
                                                          : L"▶  开始" + phaseName());
        EnableWindow(ctrl(ID_TASK), !timer.running);
    }
    InvalidateRect(mainWindow, nullptr, FALSE);
}
void finishPhase()
{
    auto ended = timer.phase;
    if (ended == Phase::Focus)
    {
        appData["Sessions"].push_back({{"FinishedAt", timestamp()},
                                       {"Minutes", timer.duration / 60},
                                       {"Task", utf8(activeTask.empty() ? L"自由专注" : activeTask)}});
        save();
    }
    else if (eligible && !restWindows.empty())
    {
        eligible = false;
        GUID id;
        CoCreateGuid(&id);
        wchar_t guid[40];
        StringFromGUID2(id, guid, 40);
        appData["Harvests"].push_back(
            {{"Id", utf8(guid)}, {"FinishedAt", timestamp()}, {"Minutes", timer.duration / 60}, {"Scene", restScene}});
        save();
        celebrating = true;
        celebrationDeadline = now() + 1.2;
        for (auto w : restWindows)
            InvalidateRect(w, nullptr, FALSE);
        return;
    }
    closeRest();
    if (settings.sound && !testMode && !benchmarkMode)
        MessageBeep(MB_OK);
    auto next = timer.next(settings.interval);
    timer.select(next, testMode && testScenario == "Flow" ? 1 : settings.duration(next));
    if (settings.autoStart(ended))
    {
        activeTask = readText(ctrl(ID_TASK));
        timer.start(now());
    }
    if (ended == Phase::Focus)
    {
        balloon(L"专注完成", L"看看远处，眨眨眼，歇一会儿。");
        startRest();
    }
    else
        balloon(L"休息结束", L"下一轮专注已经准备好了。");
    updateMain();
}
void continueAfterCelebration()
{
    celebrating = false;
    closeRest();
    if (settings.sound && !testMode && !benchmarkMode)
        MessageBeep(MB_OK);
    timer.select(Phase::Focus, testMode && testScenario == "Flow" ? 1 : settings.duration(Phase::Focus));
    if (settings.autoFocus)
    {
        activeTask = readText(ctrl(ID_TASK));
        timer.start(now());
    }
    updateMain();
}
void emergency()
{
    if (preview)
    {
        closeRest();
        return;
    }
    eligible = false;
    closeRest();
    timer.select(Phase::Focus, settings.duration(Phase::Focus));
    status = L"已紧急结束休息，本轮未收获果子。";
    restore();
    updateMain();
}
LRESULT CALLBACK keyboard(int code, WPARAM wp, LPARAM lp)
{
    if (code >= 0 && locked())
    {
        auto k = (KBDLLHOOKSTRUCT *)lp;
        bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
        bool alt = (k->flags & LLKHF_ALTDOWN) != 0, ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0,
             shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        if (down && k->vkCode == VK_F12 && alt && ctrlDown && shift)
        {
            PostMessageW(mainWindow, ABORTREST, 0, 0);
            return 1;
        }
        if (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN ||
            alt && (k->vkCode == VK_TAB || k->vkCode == VK_ESCAPE || k->vkCode == VK_F4 || k->vkCode == VK_SPACE) ||
            ctrlDown && !shift && k->vkCode == VK_ESCAPE)
            return 1;
    }
    return CallNextHookEx(keyboardHook, code, wp, lp);
}
LRESULT CALLBACK RestProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK ReminderProc(HWND, UINT, WPARAM, LPARAM);
void closeReminder()
{
    if (reminderWindow)
    {
        DestroyWindow(reminderWindow);
        reminderWindow = nullptr;
    }
}
void closeRest()
{
    if (keyboardHook)
    {
        UnhookWindowsHookEx(keyboardHook);
        keyboardHook = nullptr;
    }
    KillTimer(mainWindow, 2);
    auto old = std::move(restWindows);
    restWindows.clear();
    for (auto w : old)
        DestroyWindow(w);
    closeReminder();
    eligible = false;
    preview = false;
    celebrating = false;
    clearPictures();
}
void openReminder()
{
    closeReminder();
    reminderWindow =
        CreateWindowExW(0, L"TomatoReminder", L"番茄小伴 · 休息提醒", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                        CW_USEDEFAULT, CW_USEDEFAULT, 480, 260, mainWindow, nullptr, instance, nullptr);
    if (reminderWindow)
    {
        auto button =
            CreateWindowExW(0, L"BUTTON", L"关闭提醒（计时继续）", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 100, 150, 260,
                            40, reminderWindow, (HMENU)(INT_PTR)ID_CLOSEREMINDER, instance, nullptr);
        SendMessageW(button, WM_SETFONT, (WPARAM)uiFont, TRUE);
        ShowWindow(reminderWindow, SW_SHOWNOACTIVATE);
    }
}
BOOL CALLBACK createMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM)
{
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi))
        return FALSE;
    auto r = mi.rcMonitor;
    HWND w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"TomatoRest", L"番茄小伴 · 休息一下", WS_POPUP, r.left,
                             r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, instance, nullptr);
    if (!w)
        return FALSE;
    restWindows.push_back(w);
    ShowWindow(w, SW_SHOW);
    return TRUE;
}
void startRest(bool isPreview)
{
    if (!restWindows.empty())
        return;
    restScene = settings.scene;
    if (restScene == "None" || !isPreview && !settings.forced())
    {
        if (isPreview || settings.reminder)
            openReminder();
        return;
    }
    preview = isPreview;
    restBegan = now();
    previewDeadline = restBegan + 12;
    eligible = !isPreview;
    EnumDisplayMonitors(nullptr, nullptr, createMonitor, 0);
    if (restWindows.empty())
    {
        preview = false;
        eligible = false;
        status = L"无法显示休息窗口，请检查显示器。";
        return;
    }
    if (!preview)
    {
        keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard, instance, 0);
        if (!keyboardHook)
        {
            closeRest();
            timer.pause(now());
            status = L"无法启用强制休息，已暂停。";
            return;
        }
    }
    SetTimer(mainWindow, 2, restScene == "Plant" || restScene == "Dance" ? 67 : 1000, nullptr);
}
std::wstring sceneLabel(int i)
{
    static const wchar_t *labels[] = {L"番茄苗 · 慢慢结出一颗果子", L"番茄小人 · 快乐跳舞",
                                      L"护眼远眺 · 远看与轻眨眼",   L"椅上轻活动 · 肩膀与脚踝",
                                      L"安静放松 · 自然呼吸",       L"无 · 不强制，可直接关闭提醒"};
    return labels[std::clamp(i, 0, 5)];
}
void renderRest(Graphics &g, float w, float h)
{
    float scale = std::min(w / 900, h / 750);
    g.TranslateTransform((w - 900 * scale) / 2, (h - 750 * scale) / 2);
    g.ScaleTransform(scale, scale);
    double seconds = now() - restBegan, elapsed = preview ? seconds * 6 : seconds;
    float p = (float)std::clamp(preview ? seconds / 12 : 1 - timer.remaining / timer.duration, 0.0, 1.0);
    bool guided = restScene == "Eyes" || restScene == "Move" || restScene == "Calm";
    std::wstring heading = restScene == "Dance" ? L"工作先放下，跟小番茄晃一晃。" : L"你在休息，小番茄在长大。",
                 instruction =
                     restScene == "Dance" ? L"摆摆手，伸伸腰，跟小番茄放松一下。" : L"果子正在慢慢长大，不着急。",
                 note;
    if (guided)
    {
        auto step = guidance(restScene, elapsed);
        heading = step.title;
        instruction = step.text;
        note = step.note;
    }
    if (celebrating)
    {
        heading = L"休息完成，收获一颗小番茄！";
        instruction = L"好好休息，也是一种收获。";
        p = 1;
    }
    text(g, preview ? L"12 秒预览 · 不计入收获" : L"REST TIME / 把这段时间留给自己", 50, 25, 800, 30, 15, muted, false,
         true);
    text(g, heading, 30, 76, 840, 58, 30, ink, true, true);
    if (restScene == "Plant")
    {
        drawImage(g, 103, 270, 145, 360, 335);
        float fruit = 18 + 65 * p;
        drawImage(g, 102, 503, 257, fruit, fruit);
    }
    else if (restScene == "Dance")
        drawImage(g, 104, 275 + (float)std::sin(seconds * 3.3) * 12,
                  145 - (float)std::abs(std::sin(seconds * 3.3)) * 18, 350, 335);
    else
        drawImage(g, 105, 290, 145, 320, 335, 0, restScene == "Eyes" && seconds > 10 ? .25f : .85f);
    text(g, note, 45, 487, 810, 38, 13, muted, false, true);
    text(g,
         celebrating ? L"收获 +1"
         : preview   ? L"预览 · " + number(std::max(0.0, 12 - seconds)) + L" 秒"
                     : timeText(),
         100, 532, 700, 70, 48, ink, true, true);
    text(g, instruction, 30, 612, 840, 42, 15, muted, false, true);
    roundRect(g, 270, 674, 360, 5, Color(255, 231, 220, 204), 2);
    if (p > 0)
        roundRect(g, 270, 674, 360 * p, 5, red, 2);
    text(g, preview ? L"预览可按 Esc 关闭" : L"紧急退出：Ctrl + Alt + Shift + F12（本轮不结果）", 10, 704, 880, 25, 11,
         muted, false, true);
}
void paintRest(HWND hwnd, HDC dc, RECT dirty)
{
    RECT r;
    GetClientRect(hwnd, &r);
    Bitmap buffer(std::max(1L, dirty.right - dirty.left), std::max(1L, dirty.bottom - dirty.top),
                  PixelFormat32bppPARGB);
    Graphics g(&buffer);
    g.Clear(Color(255, 250, 243, 231));
    g.TranslateTransform((REAL)-dirty.left, (REAL)-dirty.top);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeBilinear);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    renderRest(g, (float)r.right, (float)r.bottom);
    Graphics output(dc);
    output.DrawImage(&buffer, dirty.left, dirty.top);
}
void snapshot(HWND hwnd, const fs::path &path)
{
    RECT r;
    GetClientRect(hwnd, &r);
    Bitmap buffer(r.right, r.bottom, PixelFormat32bppPARGB);
    Graphics g(&buffer);
    g.Clear(cream);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    if (hwnd != mainWindow)
        renderRest(g, (float)r.right, (float)r.bottom);
    else
    {
        extern void renderMain(Graphics &, float, float);
        renderMain(g, (float)r.right, (float)r.bottom);
    }
    UINT count = 0, size = 0;
    GetImageEncodersSize(&count, &size);
    std::vector<BYTE> bytes(size);
    auto enc = (ImageCodecInfo *)bytes.data();
    GetImageEncoders(count, size, enc);
    for (UINT i = 0; i < count; ++i)
        if (wcscmp(enc[i].MimeType, L"image/png") == 0)
        {
            buffer.Save(path.c_str(), &enc[i].Clsid, nullptr);
            break;
        }
}
LRESULT CALLBACK RestProc(HWND w, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        paintRest(w, dc, ps.rcPaint);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_CLOSE:
        if (preview)
            closeRest();
        return 0;
    case WM_KEYDOWN:
        if (preview && wp == VK_ESCAPE)
            closeRest();
        return 0;
    case WM_SYSKEYDOWN:
        return 0;
    case WM_DISPLAYCHANGE:
        PostMessageW(mainWindow, WM_DISPLAYCHANGE, 0, 0);
        return 0;
    case WM_DPICHANGED: {
        auto r = (RECT *)lp;
        SetWindowPos(w, HWND_TOPMOST, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOACTIVATE);
        return 0;
    }
    }
    return DefWindowProcW(w, message, wp, lp);
}
LRESULT CALLBACK ReminderProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && LOWORD(wp) == ID_CLOSEREMINDER || m == WM_CLOSE)
    {
        DestroyWindow(w);
        reminderWindow = nullptr;
        return 0;
    }
    if (m == WM_PAINT)
    {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        Graphics g(dc);
        g.Clear(cream);
        text(g, L"休息一下，提醒可随时关闭。", 25, 20, 420, 40, 21, ink, true);
        text(g, L"关闭提醒不影响计时，可以继续使用电脑。", 25, 65, 420, 35, 13, muted);
        text(g, timeText(), 25, 100, 420, 35, 25);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}
HWND add(int id, const wchar_t *type, const wchar_t *title, int x, int y, int w, int h, int controlPage, DWORD style)
{
    auto hwnd =
        CreateWindowExW(wcscmp(type, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, type, title, WS_CHILD | WS_TABSTOP | style,
                        x, y, w, h, mainWindow, (HMENU)(INT_PTR)id, instance, nullptr);
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)uiFont, TRUE);
    controls.push_back({hwnd, id, x, y, w, h, controlPage});
    return hwnd;
}
void layout()
{
    RECT r;
    GetClientRect(mainWindow, &r);
    float sx = r.right / 1060.0f, sy = r.bottom / 700.0f;
    for (auto &c : controls)
    {
        MoveWindow(c.hwnd, (int)(c.x * sx), (int)(c.y * sy), (int)(c.w * sx), (int)(c.h * sy), FALSE);
        ShowWindow(c.hwnd, c.page < 0 || c.page == page ? SW_SHOW : SW_HIDE);
    }
}
void refreshRecords()
{
    std::wstring out = L"休息果园 · 按天收获\r\n";
    std::map<std::string, std::pair<int, double>, std::greater<>> harvest;
    for (auto &h : appData["Harvests"])
    {
        if (!h.is_object())
            continue;
        auto &v = harvest[recordDay(h)];
        v.first++;
        v.second += minutes(h);
    }
    int n = 0;
    for (auto &[d, v] : harvest)
    {
        if (n++ == 30)
            break;
        out += wide(d) + L"    " + std::to_wstring(v.first) + L" 颗果子 · " + number(v.second) + L" 分钟\r\n";
    }
    if (harvest.empty())
        out += L"完成一次强制休息，收获第一颗果子。\r\n";
    out += L"\r\n最近专注记录\r\n";
    n = 0;
    for (auto it = appData["Sessions"].rbegin(); it != appData["Sessions"].rend() && n < 100; ++it, ++n)
    {
        if (!it->is_object())
            continue;
        auto epoch = parseTime(str(*it, "FinishedAt"));
        std::tm tm{};
        localtime_s(&tm, &epoch);
        wchar_t stamp[40];
        wcsftime(stamp, 40, L"%m/%d %H:%M", &tm);
        out += stamp + std::wstring(L"    ") + number(minutes(*it)) + L" 分钟    " + wide(str(*it, "Task")) + L"\r\n";
    }
    put(ID_RECORDS, out);
}
void sceneChanged()
{
    int i = (int)SendMessageW(ctrl(ID_SCENE), CB_GETCURSEL, 0, 0);
    EnableWindow(ctrl(ID_STRICT), i != 5);
    check(ID_STRICT, i == 5 ? false : settings.strict);
}
void setPage(int p)
{
    page = p;
    clearPictures();
    if (p == 2)
    {
        put(ID_FOCUSMIN, std::to_wstring(settings.focus));
        put(ID_SHORTMIN, std::to_wstring(settings.shortBreak));
        put(ID_LONGMIN, std::to_wstring(settings.longBreak));
        put(ID_INTERVAL, std::to_wstring(settings.interval));
        check(ID_SOUND, settings.sound);
        check(ID_AUTOBREAK, settings.autoBreak);
        check(ID_AUTOFOCUS, settings.autoFocus);
        check(ID_REMINDER, settings.reminder);
        auto it = std::find(scenes.begin(), scenes.end(), settings.scene);
        SendMessageW(ctrl(ID_SCENE), CB_SETCURSEL, it - scenes.begin(), 0);
        sceneChanged();
    }
    if (p == 1)
        refreshRecords();
    layout();
    updateMain();
}
void makeControls()
{
    uiFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    add(ID_NAVFOCUS, L"BUTTON", L"专注", 744, 28, 86, 38, -1, BS_OWNERDRAW);
    add(ID_NAVSTATS, L"BUTTON", L"统计", 840, 28, 86, 38, -1, BS_OWNERDRAW);
    add(ID_NAVSETTINGS, L"BUTTON", L"设置", 936, 28, 86, 38, -1, BS_OWNERDRAW);
    add(ID_PHASE0, L"BUTTON", L"专注", 56, 190, 140, 40, 0, BS_OWNERDRAW);
    add(ID_PHASE0 + 1, L"BUTTON", L"短休息", 206, 190, 140, 40, 0, BS_OWNERDRAW);
    add(ID_PHASE0 + 2, L"BUTTON", L"长休息", 356, 190, 140, 40, 0, BS_OWNERDRAW);
    add(ID_TASK, L"EDIT", wide(settings.task).c_str(), 56, 529, 440, 36, 0, ES_AUTOHSCROLL);
    SendMessageW(ctrl(ID_TASK), EM_SETLIMITTEXT, 100, 0);
    add(ID_START, L"BUTTON", L"开始专注", 56, 581, 365, 47, 0, BS_OWNERDRAW);
    add(ID_RESET, L"BUTTON", L"重置", 433, 581, 63, 47, 0, BS_OWNERDRAW);
    int ids[] = {ID_FOCUSMIN, ID_SHORTMIN, ID_LONGMIN, ID_INTERVAL};
    for (int i = 0; i < 4; ++i)
        add(ids[i], L"EDIT", L"", 56 + i * 237, 218, 210, 37, 2, ES_NUMBER | ES_AUTOHSCROLL);
    add(ID_SOUND, L"BUTTON", L"完成时播放提示音", 56, 280, 750, 28, 2, BS_AUTOCHECKBOX);
    add(ID_AUTOBREAK, L"BUTTON", L"专注结束后自动开始休息", 56, 318, 750, 28, 2, BS_AUTOCHECKBOX);
    add(ID_AUTOFOCUS, L"BUTTON", L"休息结束后自动开始下一轮专注（连续运行）", 56, 356, 750, 28, 2, BS_AUTOCHECKBOX);
    add(ID_STRICT, L"BUTTON", L"强制休息：全屏覆盖，结束后自动解除", 56, 394, 750, 28, 2, BS_AUTOCHECKBOX);
    add(ID_SCENE, L"COMBOBOX", L"", 142, 442, 450, 220, 2, CBS_DROPDOWNLIST | WS_VSCROLL);
    for (int i = 0; i < 6; ++i)
        SendMessageW(ctrl(ID_SCENE), CB_ADDSTRING, 0, (LPARAM)sceneLabel(i).c_str());
    add(ID_PREVIEW, L"BUTTON", L"预览", 615, 440, 115, 40, 2, BS_OWNERDRAW);
    add(ID_REMINDER, L"BUTTON", L"普通模式：弹出可直接关闭的休息提醒", 56, 493, 850, 28, 2, BS_AUTOCHECKBOX);
    add(ID_SAVE, L"BUTTON", L"保存设置", 56, 588, 180, 43, 2, BS_OWNERDRAW);
    add(ID_EXPORTCSV, L"BUTTON", L"导出 CSV", 865, 120, 136, 39, 1, BS_OWNERDRAW);
    add(ID_RECORDS, L"EDIT", L"", 56, 390, 948, 238, 1, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
}
void renderMain(Graphics &g, float w, float h)
{
    g.ScaleTransform(w / 1060, h / 700);
    drawImage(g, 102, 27, 20, 52, 52);
    text(g, L"番茄小伴", 92, 19, 300, 33, 23, ink, true);
    text(g, L"TOMATO BUDDY  /  原生轻量版", 93, 53, 380, 22, 11, muted);
    text(g, L"本地存储 · 无需登录", 26, 673, 350, 22, 11, muted);
    text(g, status, 400, 673, 632, 22, 11, muted, false, false);
    if (page == 0)
    {
        roundRect(g, 24, 100, 506, 560, Color(255, 255, 253, 250), 24);
        text(g, L"给自己一段不被打扰的时光", 56, 124, 445, 34, 21, ink, true);
        text(g, L"一次只做一件事，慢慢来，也很好。", 56, 162, 440, 22, 12, muted);
        Pen base(Color(255, 242, 234, 222), 9), arc(red, 9);
        arc.SetStartCap(LineCapRound);
        arc.SetEndCap(LineCapRound);
        g.DrawEllipse(&base, RectF(169, 258, 216, 216));
        float progress = (float)std::clamp(1 - timer.remaining / timer.duration, 0.0, 1.0);
        if (progress > 0)
            g.DrawArc(&arc, RectF(169, 258, 216, 216), -90, 360 * progress);
        text(g, timer.running ? L"专心当下，慢慢发光" : L"准备好了，随时开始", 155, 303, 244, 28, 12, muted, false,
             true);
        text(g, timeText(), 132, 334, 290, 80, 57, ink, true, true);
        text(g,
             L"第 " + std::to_wstring(timer.completed % settings.interval + 1) + L" / " +
                 std::to_wstring(settings.interval) + L" 颗番茄",
             160, 418, 234, 28, 12, muted, false, true);
        text(g, L"这次，想专心做什么？", 56, 496, 440, 24, 12, muted);
        roundRect(g, 552, 100, 484, 406, Color(255, 248, 233, 210), 24);
        auto clip = g.Save();
        GraphicsPath path;
        path.AddRectangle(RectF(552, 100, 484, 406));
        g.SetClip(&path);
        drawImage(g, 101, 552, 95, 484, 430);
        g.Restore(clip);
        roundRect(g, 574, 121, 440, 74, Color(245, 255, 250, 240), 16);
        text(g, L"小小番茄，大大能量。", 592, 129, 390, 29, 20, ink, true);
        text(g, L"你的专注小伙伴，今天也在这里陪你。", 592, 161, 395, 22, 12, muted);
        roundRect(g, 552, 525, 484, 135, Color(255, 237, 240, 229), 22);
        int count = 0, fruit = 0, streak = 0;
        double total = 0;
        std::set<std::string> days;
        auto day = localDay();
        for (auto &s : appData["Sessions"])
        {
            if (!s.is_object())
                continue;
            auto d = recordDay(s);
            days.insert(d);
            if (d == day)
            {
                count++;
                total += minutes(s);
            }
        }
        for (auto &s : appData["Harvests"])
            if (s.is_object() && recordDay(s) == day)
                fruit++;
        auto date = std::time(nullptr);
        if (!days.count(localDay(date)))
            date -= 86400;
        while (days.count(localDay(date)))
        {
            streak++;
            date -= 86400;
        }
        text(g, L"今天的收获", 575, 541, 400, 27, 15, ink, true);
        std::wstring vals[] = {std::to_wstring(count), number(total), std::to_wstring(fruit), std::to_wstring(streak)};
        const wchar_t *labels[] = {L"完成番茄", L"专注分钟", L"休息果子", L"连续天数"};
        for (int i = 0; i < 4; ++i)
        {
            text(g, vals[i], 575 + i * 113.0f, 574, 108, 42, 29, ink, true);
            text(g, labels[i], 575 + i * 113.0f, 619, 108, 22, 11, muted);
        }
    }
    else
    {
        roundRect(g, 24, 100, 1012, 560, Color(255, 255, 253, 250), 24);
        if (page == 2)
        {
            text(g, L"找到自己的节奏", 56, 120, 830, 42, 26, ink, true);
            text(g, L"时长调整从下一轮开始；尚未开始的阶段会立即更新。", 56, 162, 900, 27, 13, muted);
            const wchar_t *labels[] = {L"专注 / 分钟", L"短休息 / 分钟", L"长休息 / 分钟", L"每几轮长休息"};
            for (int i = 0; i < 4; ++i)
                text(g, labels[i], 56 + i * 237.0f, 190, 220, 24, 13);
            text(g, L"休息场景", 56, 446, 80, 28, 14);
            text(g, L"选择“无”时不强制，可直接关闭提醒；计时继续循环。", 56, 533, 930, 23, 12, muted);
            text(g, L"强制模式紧急退出：Ctrl + Alt + Shift + F12，本轮不结果。", 56, 558, 930, 22, 12, muted);
        }
        else
        {
            double total = 0;
            for (auto &s : appData["Sessions"])
                if (s.is_object())
                    total += minutes(s);
            text(g, L"每一份专注，都算数。", 56, 122, 780, 38, 26, ink, true);
            text(g,
                 L"累计 " + std::to_wstring(appData["Sessions"].size()) + L" 颗番茄 · " + number(total) +
                     L" 分钟 · 休息收获 " + std::to_wstring(appData["Harvests"].size()) + L" 颗果子",
                 56, 171, 920, 25, 13, muted);
            double amounts[7] = {}, maximum = 1;
            for (int i = 0; i < 7; ++i)
            {
                auto d = localDay(std::time(nullptr) - (6 - i) * 86400);
                for (auto &s : appData["Sessions"])
                    if (s.is_object() && recordDay(s) == d)
                        amounts[i] += minutes(s);
                maximum = std::max(maximum, amounts[i]);
            }
            for (int i = 0; i < 7; ++i)
            {
                float x = 65 + i * 135.0f, barHeight = (float)std::max(4.0, 105 * amounts[i] / maximum);
                roundRect(g, x, 335 - barHeight, 108, barHeight, i == 6 ? red : Color(255, 237, 216, 202), 5);
                text(g, number(amounts[i]) + L" 分", x, 206, 108, 24, 12, muted, false, true);
                text(g, i == 6 ? L"今天" : wide(localDay(std::time(nullptr) - (6 - i) * 86400).substr(5)), x, 343, 108,
                     25, 12, ink, false, true);
            }
        }
    }
}
void paintMain(HWND w, HDC dc)
{
    RECT r;
    GetClientRect(w, &r);
    if (r.right <= 0 || r.bottom <= 0)
        return;
    Bitmap buffer(r.right, r.bottom, PixelFormat32bppPARGB);
    Graphics g(&buffer);
    g.Clear(cream);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeBilinear);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    renderMain(g, (float)r.right, (float)r.bottom);
    Graphics out(dc);
    out.DrawImage(&buffer, 0, 0);
}
void drawButton(DRAWITEMSTRUCT *d)
{
    Graphics g(d->hDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    bool primary = d->CtlID == ID_START || d->CtlID == ID_SAVE;
    bool selected = d->CtlID >= ID_PHASE0 && d->CtlID < ID_PHASE0 + 3 && (int)timer.phase == (int)d->CtlID - ID_PHASE0;
    auto bg = primary ? red : selected ? Color(255, 250, 226, 215) : Color(255, 244, 237, 229);
    if (d->itemState & ODS_SELECTED)
        bg = Color(255, 223, 207, 191);
    SolidBrush clear(cream);
    g.FillRectangle(&clear, 0, 0, d->rcItem.right, d->rcItem.bottom);
    roundRect(g, 0, 0, (float)d->rcItem.right, (float)d->rcItem.bottom, bg, 10);
    text(g, readText(d->hwndItem), 0, 0, (float)d->rcItem.right, (float)d->rcItem.bottom, 14,
         primary ? Color(255, 255, 255, 255) : ink, primary, true);
    if (d->itemState & ODS_FOCUS)
    {
        RECT r = d->rcItem;
        InflateRect(&r, -3, -3);
        DrawFocusRect(d->hDC, &r);
    }
}
void restore()
{
    if (locked())
        return;
    ShowWindow(mainWindow, SW_RESTORE);
    SetForegroundWindow(mainWindow);
    updateMain();
}
void exportCsv()
{
    wchar_t path[MAX_PATH] = L"番茄小伴-专注记录.csv";
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = mainWindow;
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrFilter = L"CSV 文件\0*.csv\0\0";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    dialog.lpstrDefExt = L"csv";
    if (!GetSaveFileNameW(&dialog))
        return;
    std::ofstream out(fs::path(path), std::ios::binary);
    out << "\xef\xbb\xbf完成时间,专注分钟,任务\r\n";
    for (auto &s : appData["Sessions"])
    {
        if (!s.is_object())
            continue;
        out << csv(str(s, "FinishedAt")) << "," << minutes(s) << "," << csv(str(s, "Task")) << "\r\n";
    }
    out.flush();
    status = out ? L"专注记录已导出。" : L"导出失败，请检查文件权限。";
    updateMain();
}
bool confirm()
{
    return timer.remaining == timer.duration && !timer.running ||
           MessageBoxW(mainWindow, L"这会放弃当前未完成一轮的进度，是否继续？", L"番茄小伴",
                       MB_YESNO | MB_ICONQUESTION) == IDYES;
}
void saveSettings()
{
    int values[4], ids[] = {ID_FOCUSMIN, ID_SHORTMIN, ID_LONGMIN, ID_INTERVAL}, high[] = {180, 60, 120, 12},
                   low[] = {1, 1, 1, 2};
    for (int i = 0; i < 4; ++i)
    {
        auto s = readText(ctrl(ids[i]));
        wchar_t *end = nullptr;
        long value = wcstol(s.c_str(), &end, 10);
        if (s.empty() || !end || *end || value < low[i] || value > high[i])
        {
            status = L"请输入有效时长：专注 1–180，短休息 1–60，长休息 1–120，轮数 2–12。";
            updateMain();
            return;
        }
        values[i] = (int)value;
    }
    settings.focus = values[0];
    settings.shortBreak = values[1];
    settings.longBreak = values[2];
    settings.interval = values[3];
    settings.sound = checked(ID_SOUND);
    settings.autoBreak = checked(ID_AUTOBREAK);
    settings.autoFocus = checked(ID_AUTOFOCUS);
    settings.reminder = checked(ID_REMINDER);
    int scene = (int)SendMessageW(ctrl(ID_SCENE), CB_GETCURSEL, 0, 0);
    if (scene != 5)
        settings.strict = checked(ID_STRICT);
    settings.scene = scenes[std::clamp(scene, 0, 5)];
    if (!timer.running && timer.remaining == timer.duration)
        timer.select(timer.phase, settings.duration(timer.phase));
    if (save())
        status = L"设置已保存。";
    updateMain();
}
void command(int id, int notification)
{
    if (id == ID_SCENE && notification == CBN_SELCHANGE)
    {
        sceneChanged();
        return;
    }
    if (id == ID_TASK && notification == EN_KILLFOCUS)
    {
        settings.task = utf8(readText(ctrl(ID_TASK)));
        save();
        return;
    }
    if (locked())
        return;
    if (id >= ID_NAVFOCUS && id <= ID_NAVSETTINGS)
    {
        setPage(id - ID_NAVFOCUS);
        return;
    }
    if (id >= ID_PHASE0 && id <= ID_PHASE0 + 2)
    {
        if (confirm())
        {
            closeRest();
            timer.select((Phase)(id - ID_PHASE0), settings.duration((Phase)(id - ID_PHASE0)));
        }
        updateMain();
        return;
    }
    if (id == ID_START)
    {
        if (timer.running)
        {
            if (timer.pause(now()))
                finishPhase();
        }
        else
        {
            if (timer.phase == Phase::Focus && timer.remaining == timer.duration)
                activeTask = readText(ctrl(ID_TASK));
            timer.start(now());
            if (timer.phase != Phase::Focus)
                startRest();
        }
        updateMain();
    }
    else if (id == ID_RESET)
    {
        if (confirm())
        {
            closeRest();
            timer.select(timer.phase, settings.duration(timer.phase));
            updateMain();
        }
    }
    else if (id == ID_SAVE)
        saveSettings();
    else if (id == ID_EXPORTCSV)
        exportCsv();
    else if (id == ID_PREVIEW)
    {
        if (timer.running)
        {
            status = L"请先暂停计时，再预览。";
            updateMain();
            return;
        }
        auto chosen = scenes[std::clamp((int)SendMessageW(ctrl(ID_SCENE), CB_GETCURSEL, 0, 0), 0, 5)];
        auto previous = settings.scene;
        settings.scene = chosen;
        startRest(true);
        settings.scene = previous;
    }
    else if (id == 900)
    {
        restore();
    }
    else if (id == 901)
    {
        command(ID_START, 0);
    }
    else if (id == 902)
    {
        forceClosing = true;
        settings.task = utf8(readText(ctrl(ID_TASK)));
        save();
        DestroyWindow(mainWindow);
    }
}
void runTestTick()
{
    if (!testMode)
        return;
    double current = now();
    if (testScenario == "Flow")
    {
        if (timer.completed >= 4 && timer.phase == Phase::Focus && timer.running && appData["Harvests"].size() == 4)
        {
            testExitCode = restWindows.empty() && !keyboardHook ? 0 : 2;
            std::ofstream result(L"native-flow-result.txt");
            result << (testExitCode ? "FAIL" : "PASS")
                   << ": four full focus/rest rounds, long break, four harvests, automatic return, hook cleanup\n";
            forceClosing = true;
            DestroyWindow(mainWindow);
        }
        else if (current > testDeadline)
        {
            testExitCode = 4;
            forceClosing = true;
            DestroyWindow(mainWindow);
        }
        return;
    }
    if (testScenario == "None" && testStage == 0)
    {
        settings.scene = "None";
        settings.strict = true;
        timer.select(Phase::Short, 60);
        timer.start(current);
        startRest();
        bool ok = restWindows.empty() && !keyboardHook && IsWindow(reminderWindow);
        if (reminderWindow)
            SendMessageW(reminderWindow, WM_CLOSE, 0, 0);
        ok = ok && !reminderWindow && timer.running;
        testExitCode = ok ? 0 : 2;
        testStage = 1;
        testDeadline = current + 1;
    }
    if (testScenario != "None" && testStage == 0 && current - restBegan > 2 && !restWindows.empty())
    {
        SendMessageW(restWindows[0], WM_CLOSE, 0, 0);
        if (!IsWindow(restWindows[0]))
            testExitCode = 2;
        snapshot(restWindows[0], fs::path(L"rest-native-" + wide(testScenario) + L".png"));
        testStage = 1;
    }
    if (current > testDeadline)
    {
        closeRest();
        if (keyboardHook || !restWindows.empty())
            testExitCode = 3;
        std::ofstream result(L"native-smoke-result.txt");
        result << (testExitCode ? "FAIL" : "PASS") << ": " << testScenario
               << " window lifecycle, close protection or dismissible reminder, hook cleanup\n";
        forceClosing = true;
        DestroyWindow(mainWindow);
    }
}
LRESULT CALLBACK MainProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_CREATE:
        mainWindow = w;
        makeControls();
        SetTimer(w, 1, 1000, nullptr);
        return 0;
    case WM_COMMAND:
        command(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_DRAWITEM:
        drawButton((DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        paintMain(w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORBTN: {
        auto dc = (HDC)wp;
        SetTextColor(dc, RGB(75, 60, 50));
        SetBkColor(dc, RGB(255, 253, 250));
        return (LRESULT)cardBrush;
    }
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED)
        {
            clearPictures();
        }
        else
            layout();
        return 0;
    case WM_DPICHANGED: {
        auto r = (RECT *)lp;
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        layout();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto mm = (MINMAXINFO *)lp;
        UINT dpi = GetDpiForWindow(w);
        mm->ptMinTrackSize = {MulDiv(920, dpi, 96), MulDiv(690, dpi, 96)};
        return 0;
    }
    case WM_TIMER:
        if (wp == 1)
        {
            if (warmTrayBenchmark && now() > warmTrayAt)
            {
                warmTrayBenchmark = false;
                ShowWindow(mainWindow, SW_HIDE);
                clearPictures();
            }
            if (!celebrating && timer.tick(now()))
                finishPhase();
            if (preview && now() >= previewDeadline)
                closeRest();
            if (celebrating && now() >= celebrationDeadline)
                continueAfterCelebration();
            if (timer.running)
                updateMain();
            if (reminderWindow)
                InvalidateRect(reminderWindow, nullptr, FALSE);
            runTestTick();
        }
        else if (wp == 2)
        {
            static long long last = -1;
            auto second = (long long)now();
            bool full = second != last || celebrating;
            last = second;
            for (auto rest : restWindows)
            {
                if (full || restScene != "Plant" && restScene != "Dance")
                    InvalidateRect(rest, nullptr, FALSE);
                else
                {
                    RECT r;
                    GetClientRect(rest, &r);
                    float k = std::min(r.right / 900.0f, r.bottom / 750.0f), ox = (r.right - 900 * k) / 2,
                          oy = (r.bottom - 750 * k) / 2;
                    RECT dirty{(LONG)(ox + 230 * k), (LONG)(oy + 125 * k), (LONG)(ox + 670 * k), (LONG)(oy + 487 * k)};
                    InvalidateRect(rest, &dirty, FALSE);
                }
            }
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (!restWindows.empty())
        {
            auto old = std::move(restWindows);
            restWindows.clear();
            for (auto rest : old)
                DestroyWindow(rest);
            EnumDisplayMonitors(nullptr, nullptr, createMonitor, 0);
            if (restWindows.empty())
                emergency();
        }
        return 0;
    case TRAY:
        if (lp == WM_LBUTTONDBLCLK)
            restore();
        else if (lp == WM_RBUTTONUP)
        {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 900, L"打开番茄小伴");
            AppendMenuW(menu, MF_STRING, 901, L"开始 / 暂停");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 902, L"退出");
            if (locked())
            {
                EnableMenuItem(menu, 901, MF_BYCOMMAND | MF_GRAYED);
                EnableMenuItem(menu, 902, MF_BYCOMMAND | MF_GRAYED);
            }
            POINT p;
            GetCursorPos(&p);
            SetForegroundWindow(w);
            int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, w, nullptr);
            DestroyMenu(menu);
            if (chosen)
                command(chosen, 0);
        }
        return 0;
    case WAKE:
        restore();
        return 0;
    case ABORTREST:
        emergency();
        return 0;
    case WM_CLOSE:
        if (locked())
            return 0;
        if (forceClosing)
        {
            DestroyWindow(w);
        }
        else
        {
            ShowWindow(w, SW_HIDE);
            clearPictures();
        }
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp)
        {
            save();
            closeRest();
        }
        return 0;
    case WM_DESTROY:
        KillTimer(w, 1);
        closeRest();
        tray.uFlags = 0;
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(testExitCode);
        return 0;
    }
    static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbarCreated)
    {
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        Shell_NotifyIconW(NIM_ADD, &tray);
    }
    return DefWindowProcW(w, m, wp, lp);
}
int WINAPI wWinMain(HINSTANCE module, HINSTANCE, PWSTR args, int show)
{
    instance = module;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput startup;
    ULONG_PTR token;
    if (GdiplusStartup(&token, &startup, nullptr) != Ok)
        return 1;
    std::wstring arguments = args;
    testMode = arguments.find(L"--test-rest=") != arguments.npos;
    benchmarkMode = arguments.find(L"--benchmark") != arguments.npos;
    bool trayMode = arguments.find(L"--tray") != arguments.npos;
    bool startMode = arguments.find(L"--start") != arguments.npos;
    if (!testMode && !benchmarkMode)
    {
        singleton = CreateMutexW(nullptr, FALSE, L"Local\\TomatoBuddy.Desktop");
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            auto other = FindWindowW(L"TomatoNativeMain", nullptr);
            if (other)
                PostMessageW(other, WAKE, 0, 0);
            else
            {
                auto evt = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\TomatoBuddy.Activate");
                if (evt)
                {
                    SetEvent(evt);
                    CloseHandle(evt);
                }
            }
            if (singleton)
                CloseHandle(singleton);
            GdiplusShutdown(token);
            if (SUCCEEDED(co))
                CoUninitialize();
            return 0;
        }
    }
    try
    {
        load();
    }
    catch (...)
    {
        MessageBoxW(nullptr, L"无法打开本地数据目录。", L"番茄小伴", MB_OK);
        return 1;
    }
    timer.select(Phase::Focus, settings.duration(Phase::Focus));
    backgroundBrush = CreateSolidBrush(RGB(251, 247, 241));
    cardBrush = CreateSolidBrush(RGB(255, 253, 250));
    INITCOMMONCONTROLSEX init{sizeof(init), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&init);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.hInstance = module;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(module, MAKEINTRESOURCEW(1));
    cls.hIconSm = cls.hIcon;
    cls.lpszClassName = L"TomatoNativeMain";
    cls.lpfnWndProc = MainProc;
    RegisterClassExW(&cls);
    cls.lpszClassName = L"TomatoRest";
    cls.lpfnWndProc = RestProc;
    RegisterClassExW(&cls);
    cls.lpszClassName = L"TomatoReminder";
    cls.lpfnWndProc = ReminderProc;
    RegisterClassExW(&cls);
    RECT rectangle{0, 0, 1060, 700};
    AdjustWindowRectEx(&rectangle, WS_OVERLAPPEDWINDOW, FALSE, 0);
    mainWindow =
        CreateWindowExW(0, L"TomatoNativeMain", L"番茄小伴 · 原生轻量版", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                        CW_USEDEFAULT, CW_USEDEFAULT, rectangle.right - rectangle.left,
                        rectangle.bottom - rectangle.top, nullptr, nullptr, module, nullptr);
    if (!mainWindow)
        return 1;
    tray.cbSize = sizeof(tray);
    tray.hWnd = mainWindow;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray.uCallbackMessage = TRAY;
    tray.hIcon = LoadIconW(module, MAKEINTRESOURCEW(1));
    wcscpy_s(tray.szTip, L"番茄小伴 · 原生轻量版");
    Shell_NotifyIconW(NIM_ADD, &tray);
    setPage(0);
    if (!trayMode && !testMode)
    {
        ShowWindow(mainWindow, show == SW_HIDE ? SW_SHOWNORMAL : show);
        if (arguments.find(L"--visible") != arguments.npos)
            ShowWindow(mainWindow, SW_SHOW);
    }
    if (benchmarkMode && arguments.find(L"--warm-tray") != arguments.npos)
    {
        warmTrayBenchmark = true;
        warmTrayAt = now() + 2;
    }
    if (startMode)
    {
        settings.scene = "None";
        activeTask = L"资源占用测试";
        timer.start(now());
        updateMain();
    }
    if (testMode)
    {
        auto begin = arguments.find(L"--test-rest=") + 12;
        auto end = arguments.find(L' ', begin);
        testScenario = utf8(arguments.substr(begin, end == arguments.npos ? end : end - begin));
        if (testScenario != "Flow" && std::find(scenes.begin(), scenes.end(), testScenario) == scenes.end())
            testScenario = "Plant";
        settings.scene = testScenario;
        timer.select(Phase::Short, 8);
        timer.start(now());
        testDeadline = now() + 6;
        if (testScenario == "Flow")
        {
            settings.scene = "Plant";
            settings.focus = settings.shortBreak = settings.longBreak = 1;
            settings.autoFocus = settings.autoBreak = true;
            timer.select(Phase::Focus, 1);
            timer.start(now());
            testDeadline = now() + 35;
        }
        else if (testScenario != "None")
            startRest();
    }
    if (benchmarkMode && arguments.find(L"--rest=") != arguments.npos)
    {
        auto begin = arguments.find(L"--rest=") + 7;
        auto end = arguments.find(L' ', begin);
        settings.scene = utf8(arguments.substr(begin, end == arguments.npos ? end : end - begin));
        if (std::find(scenes.begin(), scenes.end(), settings.scene) != scenes.end())
        {
            timer.select(Phase::Short, 300);
            timer.start(now());
            startRest();
        }
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(mainWindow, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    clearPictures();
    DeleteObject(uiFont);
    DeleteObject(backgroundBrush);
    DeleteObject(cardBrush);
    if (singleton)
        CloseHandle(singleton);
    GdiplusShutdown(token);
    if (SUCCEEDED(co))
        CoUninitialize();
    return (int)msg.wParam;
}
