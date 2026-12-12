/*
 * 小游戏合集 —— 原生 C++ Win32 外壳 + MiniBlink 自带内核
 *
 * 设计目标：
 *   1. 完全独立运行：内置 MiniBlink(Blink) 渲染内核，不依赖系统浏览器 / Edge / WebView2
 *   2. 零外部运行环境：全部网页资源以 PE 资源嵌入本 EXE，启动时释放
 *   3. Win10 / Win11 原生运行：纯 Win32 API，无 VC++ Redistributable 依赖
 *   4. 支持导入本地网页文件 / 网页文件夹并直接运行（菜单、Ctrl+O 或拖入窗口）
 *
 * 依赖：同目录下的 mb132_x64.dll（MiniBlink 内核，约 66MB）
 */

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
#include <shlobj.h>
#include <shellapi.h>
#include <objbase.h>
#include <commctrl.h>
#include <string>
#include <vector>
#include <cstdarg>

#include "mb.h"
#include "appicon.h"
#include "ResMap.h"

static const wchar_t *kTitle = L"小游戏合集";
static const wchar_t *kAppTitle = L"小游戏合集";

static std::wstring g_appDir;      // 网页释放目录
static std::wstring g_dataDir;     // 用户数据目录
static std::wstring g_startFile;   // 起始页面（相对 appDir）
static std::wstring g_importDir;   // 导入网页的存放目录

static mbWebView g_webView = 0;
static bool g_patchReady = false;

static HWND g_hwnd = nullptr;
static bool g_isFullScreen = false;
static WINDOWPLACEMENT g_prevPlacement = { sizeof(WINDOWPLACEMENT) };

/* ==================== 工具 ==================== */

static void LogA(const char *fmt, ...)
{
    char buf[1600];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    HANDLE f = CreateFileW(L"C:\\Users\\XUAN\\AppData\\Local\\Temp\\mbhost_log.txt",
                           FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(f, buf, (DWORD)strlen(buf), &w, nullptr);
        CloseHandle(f);
    }
}

static std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    size_t pos = p.find_last_of(L"\\");
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

static std::wstring JoinPath(const std::wstring &a, const std::wstring &b)
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    std::wstring r = a;
    if (r.back() != L'\\') r += L'\\';
    std::wstring nb = b;
    for (auto &c : nb) if (c == L'/') c = L'\\';
    r += nb;
    return r;
}

static bool FileExists(const std::wstring &p)
{
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static bool DirExists(const std::wstring &p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// 宽字符串转 UTF-8
static std::string ToUtf8(const std::wstring &s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, 0);
    if (n > 0) {
        WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, &out[0], n, nullptr, nullptr);
        out.resize(n - 1);
    }
    return out;
}

// 生成可直接交给 mbLoadURL 的 file:// URL。
// 中文路径、空格、# 等必须按 UTF-8 百分号编码，否则内核无法正确定位文件。
static std::string ToFileUrl(const std::wstring &path)
{
    std::wstring s = path;
    for (auto &c : s) if (c == L'\\') c = L'/';

    static const char *kHex = "0123456789ABCDEF";
    std::string u8 = ToUtf8(s);
    std::string url = "file:///";
    for (unsigned char c : u8) {
        bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') ||
                    c == '-' || c == '_' || c == '.' || c == '~' ||
                    c == '/' || c == ':';
        if (safe) url += (char)c;
        else {
            url += '%';
            url += kHex[c >> 4];
            url += kHex[c & 0x0F];
        }
    }
    return url;
}

static bool MakeDirs(const std::wstring &path)
{
    if (path.empty()) return false;
    if (DirExists(path)) return true;
    std::wstring cur;
    size_t i = 0;
    if (path.size() >= 2 && path[1] == L':') { cur = path.substr(0, 3); i = 3; }
    while (i < path.size()) {
        size_t j = path.find(L'\\', i);
        if (j == std::wstring::npos) j = path.size();
        cur = path.substr(0, j);
        if (!cur.empty() && !DirExists(cur)) {
            if (!CreateDirectoryW(cur.c_str(), nullptr) && !DirExists(cur)) return false;
        }
        if (j >= path.size()) break;
        i = j + 1;
    }
    return DirExists(path);
}

/* ==================== 导入本地网页 ==================== */

static bool IsHtmlFile(const std::wstring &p)
{
    size_t dot = p.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = p.substr(dot);
    for (auto &c : ext) if (c >= L'A' && c <= L'Z') c += (L'a' - L'A');
    return ext == L".html" || ext == L".htm" || ext == L".xhtml";
}

// 文件名清洗：去掉 Windows 非法字符与首尾空格/点
static std::wstring SafeFileName(const std::wstring &name)
{
    std::wstring r;
    for (wchar_t c : name) {
        bool bad = c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
                   c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*';
        r += bad ? L'_' : c;
    }
    while (!r.empty() && (r.front() == L'.' || r.front() == L' ')) r.erase(r.begin());
    while (!r.empty() && (r.back() == L'.' || r.back() == L' ')) r.pop_back();
    return r.empty() ? L"网页" : r;
}

static std::wstring UniqueFilePath(const std::wstring &dir, const std::wstring &name)
{
    std::wstring stem = name, ext;
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        stem = name.substr(0, dot);
        ext = name.substr(dot);
    }
    std::wstring p = JoinPath(dir, stem + ext);
    for (int i = 2; FileExists(p); ++i)
        p = JoinPath(dir, stem + L"_" + std::to_wstring(i) + ext);
    return p;
}

static std::wstring UniqueDirPath(const std::wstring &parent, const std::wstring &name)
{
    std::wstring safe = SafeFileName(name);
    std::wstring p = JoinPath(parent, safe);
    for (int i = 2; DirExists(p) || FileExists(p); ++i)
        p = JoinPath(parent, safe + L"_" + std::to_wstring(i));
    return p;
}

static bool CopyTree(const std::wstring &src, const std::wstring &dst)
{
    if (!MakeDirs(dst)) return false;
    std::wstring pattern = JoinPath(src, L"*");
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;   // 空目录视为导入失败
    bool ok = true;
    do {
        // 跳过 . 与 ..
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == L'\0' ||
             (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) continue;
        // 跳过 junctions / 符号链接，避免递归逃逸
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        std::wstring s = JoinPath(src, fd.cFileName);
        std::wstring d = JoinPath(dst, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!CopyTree(s, d)) { ok = false; break; }
        } else if (!CopyFileW(s.c_str(), d.c_str(), FALSE)) {
            ok = false; break;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

// 在目录中挑选入口网页：常见首页名优先，否则取第一个 HTML 文件
static std::wstring FindHtmlEntry(const std::wstring &dir)
{
    static const wchar_t *kNames[] = {
        L"index.html", L"index.htm", L"default.html", L"default.htm", L"main.html"
    };
    for (const wchar_t *n : kNames) {
        std::wstring p = JoinPath(dir, n);
        if (FileExists(p)) return p;
    }
    static const wchar_t *kPatterns[] = { L"*.html", L"*.htm", L"*.xhtml" };
    for (const wchar_t *pat : kPatterns) {
        WIN32_FIND_DATAW fd = {};
        HANDLE h = FindFirstFileW(JoinPath(dir, pat).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        std::wstring found;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                found = JoinPath(dir, fd.cFileName);
                break;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (!found.empty()) return found;
    }
    return L"";
}

static bool PickHtmlFile(std::wstring &out)
{
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter =
        L"网页文件 (*.html;*.htm;*.xhtml)\0*.html;*.htm;*.xhtml\0"
        L"所有文件 (*.*)\0*.*\0\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof(file) / sizeof(file[0]);
    ofn.lpstrTitle = L"选择要导入运行的网页文件";
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    out = file;
    return true;
}

static bool PickWebFolder(std::wstring &out)
{
    wchar_t display[MAX_PATH] = L"";
    BROWSEINFOW bi = {};
    bi.hwndOwner = g_hwnd;
    bi.pszDisplayName = display;
    bi.lpszTitle = L"选择网页文件夹（优先运行 index.html，含资源一起导入）";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t path[MAX_PATH] = L"";
    BOOL ok = SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    if (!ok) return false;
    out = path;
    return true;
}

// 加载 URL 并启动键盘补丁注入轮询
static void LoadUrl(const std::string &url)
{
    if (!g_webView || url.empty()) return;
    g_patchReady = false;
    mbLoadURL(g_webView, (const utf8 *)url.c_str());
    if (g_hwnd) SetTimer(g_hwnd, 95, 250, nullptr);
}

static void SetImportedTitle(const std::wstring &name)
{
    if (g_hwnd) SetWindowTextW(g_hwnd, (std::wstring(kTitle) + L" - " + name).c_str());
}

static void ImportHtmlFilePath(const std::wstring &src)
{
    if (!IsHtmlFile(src)) {
        MessageBoxW(g_hwnd, L"仅支持 .html / .htm / .xhtml 网页文件。\n"
                            L"若页面依赖同目录的图片或脚本，请使用“导入网页文件夹”。",
                    kTitle, MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!MakeDirs(g_importDir)) {
        MessageBoxW(g_hwnd, L"无法创建导入目录。", kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    size_t pos = src.find_last_of(L"\\/");
    std::wstring name = (pos == std::wstring::npos) ? src : src.substr(pos + 1);
    std::wstring dst = UniqueFilePath(g_importDir, SafeFileName(name));
    if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
        MessageBoxW(g_hwnd, L"导入网页文件失败，请检查源文件是否可读取。",
                    kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    SetImportedTitle(name);
    LoadUrl(ToFileUrl(dst));
}

static void ImportWebFolderPath(const std::wstring &src)
{
    if (!DirExists(src) || FindHtmlEntry(src).empty()) {
        MessageBoxW(g_hwnd, L"该文件夹中没有找到 HTML 网页文件。", kTitle,
                    MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!MakeDirs(g_importDir)) {
        MessageBoxW(g_hwnd, L"无法创建导入目录。", kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    std::wstring trimmed = src;
    while (!trimmed.empty() && (trimmed.back() == L'\\' || trimmed.back() == L'/'))
        trimmed.pop_back();
    size_t pos = trimmed.find_last_of(L"\\/");
    std::wstring name = (pos == std::wstring::npos) ? trimmed : trimmed.substr(pos + 1);
    std::wstring dstDir = UniqueDirPath(g_importDir, name);
    if (!CopyTree(src, dstDir)) {
        MessageBoxW(g_hwnd, L"导入网页文件夹失败，请检查文件是否可读取。",
                    kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    std::wstring entry = FindHtmlEntry(dstDir);
    if (entry.empty()) {
        MessageBoxW(g_hwnd, L"复制完成后未找到入口网页。", kTitle, MB_OK | MB_ICONERROR);
        return;
    }
    SetImportedTitle(name);
    LoadUrl(ToFileUrl(entry));
}

static void ImportHtmlFile()
{
    std::wstring src;
    if (PickHtmlFile(src)) ImportHtmlFilePath(src);
}

static void ImportWebFolder()
{
    std::wstring src;
    if (PickWebFolder(src)) ImportWebFolderPath(src);
}

/* ==================== 内嵌网页资源释放 ==================== */

// 内核 DLL 的资源 ID（与构建脚本 app_all.rc 中的约定一致）
#define RES_KERNEL_DLL 9001
// 内核 DLL 资源大小（字节），用于校验缓存文件是否完整
#define RES_KERNEL_DLL_SIZE 68962816

// 取文件大小（不存在返回 0）
static DWORD FileSizeOf(const std::wstring &path)
{
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return fad.nFileSizeLow;
}

static bool ExtractResource(HMODULE hMod, int id, const std::wstring &destPath)
{
    // RT_RCDATA 在 ANSI 编译单元里是 LPSTR，需显式转 LPCWSTR
    HRSRC h = FindResourceW(hMod, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (!h) return false;
    HGLOBAL hGlobal = LoadResource(hMod, h);
    if (!hGlobal) return false;
    DWORD sz = SizeofResource(hMod, h);
    const void *data = LockResource(hGlobal);
    if (!data || sz == 0) return false;

    size_t pos = destPath.find_last_of(L'\\');
    if (pos != std::wstring::npos) MakeDirs(destPath.substr(0, pos));

    HANDLE hf = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        LogA("[MB] create file failed: %ls err=%lu", destPath.c_str(), GetLastError());
        return false;
    }
    // 大资源（内核 DLL 约 66MB）一次性写入可能失败，改为分块写
    const DWORD kChunk = 4 * 1024 * 1024;
    DWORD total = 0;
    BOOL ok = TRUE;
    while (total < sz) {
        DWORD n = (sz - total > kChunk) ? kChunk : (sz - total);
        DWORD written = 0;
        if (!WriteFile(hf, (const BYTE *)data + total, n, &written, nullptr) || written != n) {
            LogA("[MB] write failed at %lu/%lu err=%lu", total, sz, GetLastError());
            ok = FALSE;
            break;
        }
        total += written;
    }
    CloseHandle(hf);
    if (!ok) {
        DeleteFileW(destPath.c_str());
        return false;
    }
    return total == sz;
}

static bool ExtractAllResources(HMODULE hMod, const std::wstring &targetDir)
{
    if (!MakeDirs(targetDir)) return false;
    for (const auto &e : kResMap) {
        if (!ExtractResource(hMod, e.id, JoinPath(targetDir, e.rel))) return false;
    }
    return true;
}

/* ==================== MiniBlink 初始化 ==================== */

// MiniBlink 通过 DLL 导出的 mb* 函数工作。mb.h 里的 inline 包装会 LoadLibrary，
// 这里我们直接加载内核 DLL 并使用其导出符号。
/* ==================== MiniBlink 初始化 ==================== */

// MiniBlink 通过 DLL 导出的 mb* 函数工作。mb.h 里的 inline 包装会 LoadLibrary，
// 这里我们直接加载内核 DLL 并使用其导出符号。

/* ==================== 窗口 ==================== */

static void InitMiniBlink(HMODULE hInst)
{
    // 注意：mbSetMbMainDllPath 保存的是字符串指针，必须用静态存储，
    // 否则局部变量析构后内核会读到悬空指针（导致按键等运行时接口异常）
    static std::wstring dllPath;

    // 优先使用程序目录下的内核 DLL；
    // 单文件发行版没有该文件时，从内嵌资源释放到用户数据目录再使用。
    dllPath = JoinPath(ExeDir(), L"mb132_x64.dll");
    if (!FileExists(dllPath)) {
        std::wstring extracted = JoinPath(g_dataDir, L"mb132_x64.dll");
        // 若上次运行已释放且大小正确，直接复用：
        // 内核 DLL 被加载后会被系统锁定，此时重新写入会失败（ERROR_SHARING_VIOLATION）
        if (FileExists(extracted) && FileSizeOf(extracted) == RES_KERNEL_DLL_SIZE) {
            LogA("[MB] reuse cached kernel dll");
            dllPath = extracted;
        } else {
            LogA("[MB] kernel dll not beside exe, extracting from resource");
            if (!ExtractResource(hInst, RES_KERNEL_DLL, extracted) || !FileExists(extracted)) {
                LogA("[MB] kernel dll extract failed");
                MessageBoxW(nullptr, L"释放内置渲染内核 mb132_x64.dll 失败，请重新获取本程序。",
                            kTitle, MB_OK | MB_ICONERROR);
                return;
            }
            dllPath = extracted;
        }
    }
    mbSetMbMainDllPath(dllPath.c_str());

    // 官方用法：mbInit(nullptr) 即可，随后调用 mbCreateWebWindow 等 API
    mbInit(nullptr);
    LogA("[MB] mbInit done");
}

static void MB_CALL_TYPE OnJsDone(mbWebView w, void *param, mbJsExecState es, mbJsValue v)
{
}

// 键盘补丁：内置内核在 Windows 下只填充 event.keyCode，
// event.key / event.code 为空，导致依赖 e.key 的游戏（2048、贪吃蛇等）无法操作。
// 这里注入一段脚本，用 keyCode 反查标准 DOM 键名并补全 e.key。
static const char *kKbPatch =
    "window.__kbFix=1;"
    "(function(){"
    "var M={37:['ArrowLeft','ArrowLeft'],38:['ArrowUp','ArrowUp'],39:['ArrowRight','ArrowRight'],"
    "40:['ArrowDown','ArrowDown'],32:[' ','Space'],13:['Enter','Enter'],27:['Escape','Escape'],"
    "35:['End','End'],36:['Home','Home'],33:['PageUp','PageUp'],34:['PageDown','PageDown'],"
    "8:['Backspace','Backspace'],9:['Tab','Tab'],46:['Delete','Delete'],"
    "16:['Shift','ShiftLeft'],17:['Control','ControlLeft'],18:['Alt','AltLeft'],"
    "65:['a','KeyA'],87:['w','KeyW'],83:['s','KeyS'],68:['d','KeyD'],"
    "80:['p','KeyP'],82:['r','KeyR'],77:['m','KeyM']};"
    "document.addEventListener('keydown',function(e){"
    "  if(e.key) return;"
    "  var kc=e.keyCode||e.which||0;"
    "  var m=M[kc];"
    "  if(m){ try{ Object.defineProperty(e,'key',{value:m[0],configurable:true}); }catch(_){}"
    "         try{ Object.defineProperty(e,'code',{value:m[1],configurable:true}); }catch(_){} }"
    "},true);"
    "})();";

// 注入键盘补丁到当前文档
static void InjectKbPatch(mbWebView w, mbWebFrameHandle frameId)
{
    // 用同步版本执行，确保补丁在文档就绪时已生效
    mbRunJs(w, frameId, (const utf8 *)kKbPatch, FALSE, OnJsDone, nullptr, 0);
}

static void MB_CALL_TYPE OnLoadingFinish(mbWebView w, void *param, mbWebFrameHandle frameId,
                                        const utf8 *url, mbLoadingResult result,
                                        const utf8 *failedReason)
{
    (void)result; (void)url;
    // 页面加载完成后注入键盘补丁（此时文档已存在，补丁才能生效）
    InjectKbPatch(w, frameId);
}

static void MB_CALL_TYPE OnDocumentReady(mbWebView w, void *param, mbWebFrameHandle frameId)
{
    // 注入键盘补丁，让依赖 e.key / e.code 的游戏可正常操作
    InjectKbPatch(w, frameId);
}

static void MB_CALL_TYPE OnTitleChanged(mbWebView w, void *param, const utf8 *title)
{
}

static void NavigateTo(const std::wstring &relPath)
{
    if (!g_webView) return;
    std::wstring full = JoinPath(g_appDir, relPath);
    LoadUrl(ToFileUrl(full));
    if (relPath == g_startFile && g_hwnd) SetWindowTextW(g_hwnd, kTitle);
}

static void BuildMenuFor(HWND hwnd)
{
    HMENU menu = CreateMenu();
    HMENU mMenu = CreatePopupMenu();
    AppendMenuW(mMenu, MF_STRING, 1001, L"返回游戏列表\tCtrl+Home");
    AppendMenuW(mMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(mMenu, MF_STRING, 1005, L"导入网页文件…\tCtrl+O");
    AppendMenuW(mMenu, MF_STRING, 1006, L"导入网页文件夹…");
    AppendMenuW(mMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(mMenu, MF_STRING, 1002, L"重新加载\tCtrl+R");
    AppendMenuW(mMenu, MF_STRING, 1003, L"全屏切换\tF11");
    AppendMenuW(mMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(mMenu, MF_STRING, 1004, L"退出\tCtrl+Q");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)mMenu, L"菜单");

    HMENU mHelp = CreatePopupMenu();
    AppendMenuW(mHelp, MF_STRING, 2001, L"关于");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)mHelp, L"帮助");

    SetMenu(hwnd, menu);
    // 菜单栏出现后客户区高度会变化，需要让内核重新计算布局
    if (g_webView) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        mbResize(g_webView, rc.right, rc.bottom);
    }
}

static void ToggleFullScreen()
{
    if (g_isFullScreen) {
        SetWindowPlacement(g_hwnd, &g_prevPlacement);
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW);
        ShowWindow(g_hwnd, SW_SHOWNORMAL);
        g_isFullScreen = false;
    } else {
        MONITORINFO mi = { sizeof(MONITORINFO) };
        GetWindowPlacement(g_hwnd, &g_prevPlacement);
        if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongPtrW(g_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(g_hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
        g_isFullScreen = true;
    }
}

static void ShowAbout()
{
    MessageBoxW(g_hwnd,
        L"小游戏合集\n\n"
        L"29 款经典网页小游戏与实用工具\n"
        L"完全离线运行，无需联网\n\n"
        L"双击游戏卡片即可开始游戏\n"
        L"按 Ctrl+Home 返回游戏列表\n\n"
        L"导入网页：菜单 → 导入网页文件 / 导入网页文件夹，\n"
        L"也可把 HTML 文件或网页文件夹直接拖入窗口。\n"
        L"导入内容保存在 %LOCALAPPDATA%\\MiniGameSuite\\imported\n\n"
        L"原生 C++ Win32 外壳 + 内嵌 MiniBlink 渲染内核\n"
        L"不依赖系统浏览器，Win10 / Win11 原生运行",
        L"关于", MB_OK | MB_ICONINFORMATION);
}

// 低级键盘钩子：
//   1) 把按键转发给内置内核，使网页能收到 keydown/keyup
//   2) 拦截 F11（全屏）、Ctrl+Home（返回列表）与 Ctrl+O（导入网页）
static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    if (nCode == HC_ACTION && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN ||
                               wParam == WM_KEYUP || wParam == WM_SYSKEYUP)) {
        KBDLLHOOKSTRUCT *k = (KBDLLHOOKSTRUCT *)lParam;

        if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
            if (k->vkCode == VK_F11) { ToggleFullScreen(); return 1; }
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl && k->vkCode == 'O') {
                // 钩子可能运行在非 UI 线程，投递消息回主线程弹出文件对话框
                if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 23, 0, 0);
                return 1;
            }
            if (ctrl && k->vkCode == VK_HOME) {
                // Ctrl+Home 返回游戏列表；Alt+Home 是 Windows 系统快捷键（移动窗口）故不占用
                if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 22, 0, 0);
                return 1;
            }
        }

        if (g_webView) {
            unsigned int flags = (k->flags & 0x10) ? MB_EXTENDED : 0;
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                mbFireKeyDownEvent(g_webView, (unsigned int)k->vkCode, flags,
                                   (BOOL)(k->flags & 1));
                // 字符键补充字符事件，使网页能收到可打印字符
                unsigned int ch = (unsigned int)k->vkCode;
                if (ch >= 'A' && ch <= 'Z') ch += 32;
                if (ch >= 32 && ch < 127)
                    mbFireKeyPressEvent(g_webView, ch, flags, (BOOL)(k->flags & 1));
            } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
                mbFireKeyUpEvent(g_webView, (unsigned int)k->vkCode, flags,
                                 (BOOL)(k->flags & 1));
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

static HHOOK g_keyHook = nullptr;

static void InstallKeyHook()
{
    g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc,
                                  GetModuleHandleW(nullptr), 0);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        BuildMenuFor(hwnd);
        // MiniBlink 作为子控件填充客户区，保证只有一个顶层窗口、菜单始终可点
        RECT rc;
        GetClientRect(hwnd, &rc);
        g_webView = mbCreateWebWindow(MB_WINDOW_TYPE_CONTROL, hwnd, 0, 0,
                                      rc.right, rc.bottom);
        if (!g_webView) {
            LogA("[MB] createWebWindow(CONTROL) failed");
            return -1;
        }
        LogA("[MB] webview created as child control");
        // 把内核产生的 cookie / LocalStorage 放到用户数据目录，避免污染程序目录
        mbSetCookieJarFullPath(g_webView, g_dataDir.c_str());
        mbSetLocalStorageFullPath(g_webView, g_dataDir.c_str());
        mbSetAutoDrawToHwnd(g_webView, TRUE);
        mbShowWindow(g_webView, TRUE);
        mbSetWindowTitleW(g_webView, L"小游戏合集");
        mbOnLoadingFinish(g_webView, OnLoadingFinish, nullptr);
        mbOnTitleChanged(g_webView, OnTitleChanged, nullptr);
        mbOnDocumentReady(g_webView, OnDocumentReady, nullptr);
        ApplyAppIcon(hwnd, GetModuleHandleW(nullptr));
        DragAcceptFiles(hwnd, TRUE);   // 支持拖入 HTML 文件或网页文件夹
        return 0;
    }
    case WM_APP + 22:
        // 返回游戏列表
        NavigateTo(g_startFile);
        return 0;
    case WM_APP + 23:
        ImportHtmlFile();
        return 0;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count && i < 1; ++i) {
            UINT chars = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(chars + 1, L'\0');
            DragQueryFileW(drop, i, &path[0], chars + 1);
            path.resize(chars);
            if (DirExists(path)) ImportWebFolderPath(path);
            else ImportHtmlFilePath(path);
            break;
        }
        DragFinish(drop);
        return 0;
    }
    case WM_SIZE: {
        if (g_webView) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            mbResize(g_webView, rc.right, rc.bottom);
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        mmi->ptMinTrackSize.x = 800;
        mmi->ptMinTrackSize.y = 600;
        return 0;
    }
    case WM_SETFOCUS:
        // 把键盘焦点交还给渲染子控件，否则游戏无法接收按键
        if (g_webView) {
            HWND child = mbGetHostHWND(g_webView);
            if (child) { SetFocus(child); return 0; }
        }
        break;    case WM_KEYDOWN:
        if (wp == VK_F11) { ToggleFullScreen(); return 0; }
        if (wp == VK_HOME && (GetKeyState(VK_MENU) & 0x8000)) { NavigateTo(g_startFile); return 0; }
        break;    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == 1001) { NavigateTo(g_startFile); return 0; }
        if (id == 1005) { ImportHtmlFile(); return 0; }
        if (id == 1006) { ImportWebFolder(); return 0; }
        if (id == 1002) { if (g_webView) mbReload(g_webView); return 0; }
        if (id == 1003) { ToggleFullScreen(); return 0; }
        if (id == 1004) { DestroyWindow(hwnd); return 0; }
        if (id == 2001) { ShowAbout(); return 0; }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_keyHook) { UnhookWindowsHookEx(g_keyHook); g_keyHook = nullptr; }
        if (g_webView) mbDestroyWebView(g_webView);
        g_webView = 0;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow)
{
    // 文件夹选择对话框（SHBrowseForFolder）需要 OLE/COM
    HRESULT oleResult = OleInitialize(nullptr);

    // 用户数据目录：%LOCALAPPDATA%\MiniGameSuite
    wchar_t localAppData[MAX_PATH] = {0};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData);
    g_dataDir = JoinPath(localAppData, L"MiniGameSuite");
    g_appDir = JoinPath(g_dataDir, L"app");
    g_importDir = JoinPath(g_dataDir, L"imported");
    g_startFile = L"index.html";

    CreateDirectoryW(g_dataDir.c_str(), nullptr);
    CreateDirectoryW(g_importDir.c_str(), nullptr);

    // 初始化内置内核（单文件发行版会从内嵌资源释放内核 DLL）
    InitMiniBlink(hInst);

    if (!ExtractAllResources(hInst, g_appDir)) {
        MessageBoxW(nullptr, L"释放内置游戏资源失败。", kTitle, MB_OK | MB_ICONERROR);
        return 1;
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadAppIcon(GetModuleHandleW(nullptr));
    wc.hIconSm = LoadAppIcon(GetModuleHandleW(nullptr));
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"MiniGameHost";
    RegisterClassExW(&wc);

    g_hwnd = CreateWindowExW(0, L"MiniGameHost", kTitle, WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1200, 800,
                             nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) return 1;

    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    // 安装键盘钩子（必须在窗口创建完成、消息循环启动前）
    InstallKeyHook();

    // 渲染内核已在 WM_CREATE 中作为子控件创建，这里直接进入消息循环
    if (!g_webView) {
        MessageBoxW(nullptr, L"创建渲染窗口失败。", kTitle, MB_OK | MB_ICONERROR);
        return 1;
    }

    NavigateTo(g_startFile);

    // 标准 Win32 消息循环（渲染子控件在同一线程的 UI 消息中绘制）
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (SUCCEEDED(oleResult)) OleUninitialize();
    return 0;
}/* ==================== MiniBlink 初始化 ==================== */

// 使用 mb.h 提供的 inline 接口：mbInit 会自行加载内核 DLL 并填充全部函数指针。
// 内核 DLL 路径设为程序目录下的 mb132_x64.dll。
