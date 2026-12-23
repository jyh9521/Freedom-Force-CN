#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <winhttp.h>
#include "core.h"
#include "resource.h"

// The mouse fix from the Steam community. It holds the game's program without copy protection, so it is
// downloaded from its own place and not part of this file.
static const wchar_t kFixHost[] = L"bold-sunset-b561.fgsfds-3dd.workers.dev";
static const wchar_t kFixPath[] = L"/superheater/freedom_force_mouse_fix.zip";
static const wchar_t kFixName[] = L"freedom_force_mouse_fix.zip";

static Payload g_payload;
static HFONT g_title;

static std::vector<unsigned char> resource(int id) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    auto p = static_cast<const unsigned char*>(LockResource(LoadResource(nullptr, r)));
    return std::vector<unsigned char>(p, p + SizeofResource(nullptr, r));
}

static std::wstring folder(HWND w) {
    wchar_t b[1024];
    GetDlgItemTextW(w, IDC_FOLDER, b, 1024);
    std::wstring s = b;
    while (!s.empty() && (s.back() == L'\\' || s.back() == L' ')) s.pop_back();
    return s;
}

static void refresh(HWND w, const wchar_t* message = nullptr) {
    std::wstring file;
    const State s = inspect(folder(w), g_payload, &file);
    SetDlgItemTextW(w, IDC_STATUS, message ? message : describe(s, file).c_str());
    EnableWindow(GetDlgItem(w, IDC_FIX), s != State::NoGame && s != State::WrongExe && exeOf(folder(w), g_payload) == Exe::Original);
    const bool can = s == State::Ready || s == State::Installed || s == State::Incomplete || s == State::OtherVersion;
    EnableWindow(GetDlgItem(w, IDC_INSTALL), can);
    SetDlgItemTextW(w, IDC_INSTALL, s == State::Installed || s == State::Incomplete ? L"修复(&I)" : s == State::OtherVersion ? L"更新(&I)" : L"安装(&I)");
    EnableWindow(GetDlgItem(w, IDC_REMOVE), s == State::Installed || s == State::Incomplete || s == State::OtherVersion);
}

static std::vector<unsigned char> download() {
    std::vector<unsigned char> data;
    HINTERNET session = WinHttpOpen(L"FreedomForce-zh-CN", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) WinHttpSetTimeouts(session, 10000, 10000, 15000, 15000);
    HINTERNET host = session ? WinHttpConnect(session, kFixHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET request = host ? WinHttpOpenRequest(host, L"GET", kFixPath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    DWORD status = 0, size = sizeof status, n = 0;
    if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) && status == 200) {
        unsigned char b[16384];
        while (WinHttpReadData(request, b, sizeof b, &n) && n && data.size() < 16u << 20) data.insert(data.end(), b, b + n);
    }
    if (request) WinHttpCloseHandle(request);
    if (host) WinHttpCloseHandle(host);
    if (session) WinHttpCloseHandle(session);
    return data;
}

// fforce.exe from the mouse fix: from a ZIP file beside this program, else from the internet.
static std::vector<unsigned char> fixedProgram() {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring path = self;
    path.resize(path.rfind(L'\\') + 1);
    for (int source = 0; source < 2; ++source) {
        auto exe = unzip(source ? download() : readFile(path + kFixName), "fforce.exe");
        if (!exe.empty() && sha256(exe.data(), exe.size()) == g_payload.fixedExe) return exe;
    }
    return {};
}

static void apply(HWND w, bool add) {
    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::vector<unsigned char> exe;
    if (add && IsWindowEnabled(GetDlgItem(w, IDC_FIX)) && IsDlgButtonChecked(w, IDC_FIX)) {
        SetDlgItemTextW(w, IDC_STATUS, L"正在取得鼠标修复……");
        UpdateWindow(w);
        exe = fixedProgram();
        if (exe.empty()) {
            const std::wstring text = std::wstring(L"没能取得鼠标修复。可以自己下载 ") + kFixName + L"，放到安装程序旁边再试：\nhttps://" + kFixHost + kFixPath +
                L"\n\n要先只安装汉化吗？";
            if (MessageBoxW(w, text.c_str(), L"《自由力量》简体中文汉化", MB_YESNO | MB_ICONQUESTION) != IDYES) {
                SetCursor(old);
                refresh(w);
                return;
            }
        }
    }
    SetDlgItemTextW(w, IDC_STATUS, add ? L"正在安装……" : L"正在卸载……");
    UpdateWindow(w);
    const Result r = add ? install(folder(w), g_payload, exe) : uninstall(folder(w), g_payload);
    SetCursor(old);
    refresh(w, r.text.c_str());
    MessageBoxW(w, r.text.c_str(), L"《自由力量》简体中文汉化", r.ok ? MB_ICONINFORMATION : MB_ICONWARNING);
}

static void browse(HWND w) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(L"选择《自由力量》的安装目录");
    IShellItem* item = nullptr;
    wchar_t* path = nullptr;
    if (SUCCEEDED(d->Show(w)) && SUCCEEDED(d->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        SetDlgItemTextW(w, IDC_FOLDER, path);
    CoTaskMemFree(path);
    if (item) item->Release();
    d->Release();
}

static INT_PTR CALLBACK window(HWND w, UINT message, WPARAM wp, LPARAM) {
    switch (message) {
    case WM_INITDIALOG: {
        HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP));
        SendMessageW(w, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        LOGFONTW f{};
        GetObjectW(reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)), sizeof f, &f);
        f.lfHeight = f.lfHeight * 3 / 2;
        f.lfWeight = FW_SEMIBOLD;
        g_title = CreateFontIndirectW(&f);
        SendDlgItemMessageW(w, IDC_TITLE, WM_SETFONT, reinterpret_cast<WPARAM>(g_title), TRUE);
        SetDlgItemTextW(w, IDC_VERSION, (L"版本 " + std::wstring(g_payload.version.begin(), g_payload.version.end())).c_str());
        CheckDlgButton(w, IDC_FIX, BST_CHECKED);
        SetDlgItemTextW(w, IDC_FOLDER, findGame().c_str());
        refresh(w);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_FOLDER:
            if (HIWORD(wp) == EN_CHANGE) refresh(w);
            return TRUE;
        case IDC_BROWSE:
            browse(w);
            return TRUE;
        case IDC_INSTALL:
        case IDC_REMOVE:
            apply(w, LOWORD(wp) == IDC_INSTALL);
            return TRUE;
        case IDCANCEL:
            EndDialog(w, 0);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        DeleteObject(g_title);
        break;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetDllDirectoryW(L"");
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const auto info = resource(IDR_INFO);
    g_payload = readPayload(std::string(info.begin(), info.end()), resource(IDR_CAB));
    DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_MAIN), nullptr, window, 0);
    CoUninitialize();
    return 0;
}
