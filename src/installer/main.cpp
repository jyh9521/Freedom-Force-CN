#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <memory>
#pragma warning(push, 3)
namespace Gdiplus { using std::max; using std::min; }
#include <gdiplus.h>
#pragma warning(pop)
#include "core.h"
#include "icons.h"
#include "resource.h"

static Payload g_payload;
static HFONT g_text, g_path;
static HBITMAP g_page;        // the comic page behind everything, in the size of the window
static double g_scale = 1;    // pixels of the window per pixel in resource.h
static std::unique_ptr<Gdiplus::PrivateFontCollection> g_labels;
static const COLORREF kPaper = RGB(255, 255, 255);

struct Box { int x, y, w, h; };
static Box scaled(Box b) {
    const auto s = [](int v) { return static_cast<int>(v * g_scale + 0.5); };
    return {s(b.x), s(b.y), s(b.w), s(b.h)};
}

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

// Draw the page in the size of the window. The picture is a PNG of twice the size.
static void loadPage() {
    const auto png = resource(IDR_PAGE);
    IStream* stream = nullptr;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, png.size());
    if (!memory) return;
    memcpy(GlobalLock(memory), png.data(), png.size());
    GlobalUnlock(memory);
    if (FAILED(CreateStreamOnHGlobal(memory, TRUE, &stream))) return;
    {
        Gdiplus::Bitmap picture(stream);
        const Box b = scaled({R_WINDOW});
        Gdiplus::Bitmap page(b.w, b.h, PixelFormat32bppRGB);
        Gdiplus::Graphics g(&page);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.DrawImage(&picture, 0, 0, b.w, b.h);
        page.GetHBITMAP(Gdiplus::Color(255, 255, 255), &g_page);
    }
    stream->Release();
}

static void paintPage(HDC to, int x, int y) {  // x, y: where the window begins, seen from `to`
    HDC from = CreateCompatibleDC(to);
    HGDIOBJ old = SelectObject(from, g_page);
    const Box b = scaled({R_WINDOW});
    BitBlt(to, x, y, b.w, b.h, from, 0, 0, SRCCOPY);
    SelectObject(from, old);
    DeleteDC(from);
}

static void addText(Gdiplus::GraphicsPath& path, const std::wstring& text, double size, const Gdiplus::RectF& box) {
    using namespace Gdiplus;
    FontFamily family;
    int found = 0;
    if (g_labels) g_labels->GetFamilies(1, &family, &found);
    StringFormat middle;
    middle.SetAlignment(StringAlignmentCenter);
    middle.SetLineAlignment(StringAlignmentCenter);
    path.AddString(text.c_str(), -1, found ? &family : FontFamily::GenericSansSerif(), found ? FontStyleRegular : FontStyleBold,
                   static_cast<REAL>(size * g_scale), box, &middle);
}

// The buttons with an icon open the author's pages. Their text is what a screen reader says.
struct Link { int id; const wchar_t* address; const wchar_t* tip; Gdiplus::ARGB fill, mark; const IconPart* icon; int parts; };
static const Link kLinks[] = {
    {IDC_BLOG, L"https://blog.blfy.cc/", L"博客：blog.blfy.cc", 0xFFFFD628, 0xFF14121C, kBlogIcon, ARRAYSIZE(kBlogIcon)},
    {IDC_BILIBILI, L"https://space.bilibili.com/10119", L"哔哩哔哩：space.bilibili.com/10119", 0xFF00AEEC, 0xFFFFFFFF, kBilibiliIcon, ARRAYSIZE(kBilibiliIcon)},
};

static const Link* linkOf(UINT id) {
    for (const Link& l : kLinks) if (l.id == static_cast<int>(id)) return &l;
    return nullptr;
}

// A rounded square with the outline and the shadow of the other buttons.
static void paintLink(Gdiplus::Graphics& g, const DRAWITEMSTRUCT& d, const Link& link) {
    using namespace Gdiplus;
    const REAL s = static_cast<REAL>(g_scale), line = 2.5f * s, shadow = 3 * s, edge = line / 2;
    const REAL side = (std::min)(d.rcItem.right, d.rcItem.bottom) - line - shadow, round = 14 * s;
    GraphicsPath box;
    box.AddArc(edge, edge, round, round, 180, 90);
    box.AddArc(edge + side - round, edge, round, round, 270, 90);
    box.AddArc(edge + side - round, edge + side - round, round, round, 0, 90);
    box.AddArc(edge, edge + side - round, round, round, 90, 90);
    box.CloseFigure();
    const Color ink(20, 18, 28);
    Pen around(ink, line);
    SolidBrush dark(ink), face(Color(link.fill)), mark(Color(link.mark));
    g.TranslateTransform(shadow, shadow);
    g.FillPath(&dark, &box);
    g.DrawPath(&around, &box);
    if (!(d.itemState & ODS_SELECTED)) g.TranslateTransform(-shadow, -shadow);
    g.FillPath(&face, &box);
    g.DrawPath(&around, &box);
    if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
        Pen dashes(Color(link.mark), s);
        dashes.SetDashStyle(DashStyleDash);
        const REAL in = edge + 3 * s;
        g.DrawRectangle(&dashes, in, in, side - 6 * s, side - 6 * s);
    }
    GraphicsPath path(FillModeWinding);
    PointF at;
    for (int i = 0; i < link.parts; ++i) {
        const IconPart& p = link.icon[i];
        const PointF a(p.v[0], p.v[1]), b(p.v[2], p.v[3]), c(p.v[4], p.v[5]);
        if (p.kind == 'M') { path.StartFigure(); at = a; }
        else if (p.kind == 'L') { path.AddLine(at, a); at = a; }
        else if (p.kind == 'C') { path.AddBezier(at, a, b, c); at = c; }
        else path.CloseFigure();
    }
    const REAL size = 18 * s, from = edge + (side - size) / 2;
    Matrix place(size, 0, 0, size, from, from);  // the icons are one unit wide and high
    path.Transform(&place);
    g.FillPath(&mark, &path);
}

static void addTips(HWND w) {
    const INITCOMMONCONTROLSEX classes{sizeof classes, ICC_WIN95_CLASSES};
    InitCommonControlsEx(&classes);
    HWND tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
                                CW_USEDEFAULT, CW_USEDEFAULT, w, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!tips) return;
    for (const Link& l : kLinks) {
        TOOLINFOW t{};
        t.cbSize = sizeof t;
        t.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        t.hwnd = w;
        t.uId = reinterpret_cast<UINT_PTR>(GetDlgItem(w, l.id));
        t.lpszText = const_cast<wchar_t*>(l.tip);
        SendMessageW(tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&t));
    }
}

// A slanted box with a thick outline and a hard shadow. It moves onto its shadow while it is pressed.
static void paintButton(HWND w, const DRAWITEMSTRUCT& d) {
    using namespace Gdiplus;
    const int width = d.rcItem.right, height = d.rcItem.bottom;
    HDC memory = CreateCompatibleDC(d.hDC);
    HBITMAP bitmap = CreateCompatibleBitmap(d.hDC, width, height);
    HGDIOBJ old = SelectObject(memory, bitmap);
    RECT place;
    GetWindowRect(d.hwndItem, &place);
    MapWindowPoints(nullptr, w, reinterpret_cast<POINT*>(&place), 2);
    paintPage(memory, -place.left, -place.top);
    wchar_t text[32];
    GetWindowTextW(d.hwndItem, text, 32);
    if (const Link* link = linkOf(d.CtlID)) {
        Graphics g(memory);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        paintLink(g, d, *link);
    } else {
        Graphics g(memory);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const REAL s = static_cast<REAL>(g_scale), line = 3 * s, shadow = 5 * s, lean = 9 * s;
        const REAL x = line, y = line, r = width - line - shadow, b = height - line - shadow;
        const bool off = (d.itemState & ODS_DISABLED) != 0, down = (d.itemState & ODS_SELECTED) != 0;
        const PointF corners[] = {{x + lean, y}, {r, y}, {r - lean, b}, {x, b}};
        const Color ink(20, 18, 28);
        Color fill(255, 214, 40), letters(255, 255, 255);
        bool outlined = true;
        if (d.CtlID == IDC_INSTALL) fill = Color(222, 38, 44);
        else if (d.CtlID == IDC_REMOVE) fill = Color(34, 92, 190);
        else { outlined = false; letters = ink; }
        if (off) { fill = Color(206, 200, 186); letters = Color(128, 122, 112); outlined = false; }
        Matrix moved;
        moved.Translate(shadow, shadow);
        if (!off) {
            g.SetTransform(&moved);
            SolidBrush dark(ink);
            g.FillPolygon(&dark, corners, 4);
            if (!down) g.ResetTransform();
        }
        SolidBrush face(fill);
        g.FillPolygon(&face, corners, 4);
        Pen edge(off ? Color(128, 122, 112) : ink, line);
        edge.SetLineJoin(LineJoinMiter);
        g.DrawPolygon(&edge, corners, 4);
        if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
            const REAL in = 5 * s;
            const PointF inner[] = {{x + lean + in * 0.8f, y + in}, {r - in * 1.3f, y + in}, {r - lean - in * 0.8f, b - in}, {x + in * 1.3f, b - in}};
            Pen mark(letters, 1.5f * s);
            mark.SetDashStyle(DashStyleDash);
            g.DrawPolygon(&mark, inner, 4);
        }
        std::wstring label = text;
        label = label.substr(0, label.find(L'('));  // the letter for the keyboard is not drawn
        GraphicsPath path;
        addText(path, label, d.CtlID == IDC_BROWSE ? 19 : 25, RectF(x, y + s, r - x, b - y));
        if (outlined) {
            Pen around(ink, 4.5f * s);
            around.SetLineJoin(LineJoinRound);
            g.DrawPath(&around, &path);
        }
        SolidBrush brush(letters);
        g.FillPath(&brush, &path);
    }
    BitBlt(d.hDC, 0, 0, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

static HFONT font(const wchar_t* name, int pixels) {
    return CreateFontW(-static_cast<int>(pixels * g_scale + 0.5), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, name);
}

static void arrange(HWND w) {
    HDC screen = GetDC(nullptr);
    g_scale = GetDeviceCaps(screen, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, screen);
    RECT area;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    const Box whole{R_WINDOW};
    const int frame = GetSystemMetrics(SM_CYCAPTION) + 24;
    g_scale = (std::min)({g_scale, (area.right - area.left - 24.0) / whole.w, (area.bottom - area.top - double(frame)) / whole.h});
    const Box b = scaled(whole);
    RECT r{0, 0, b.w, b.h};
    AdjustWindowRectEx(&r, static_cast<DWORD>(GetWindowLongW(w, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongW(w, GWL_EXSTYLE)));
    const int cx = r.right - r.left, cy = r.bottom - r.top;
    SetWindowPos(w, nullptr, (area.left + area.right - cx) / 2, (area.top + area.bottom - cy) / 2, cx, cy, SWP_NOZORDER);
    const struct { int id; Box box; } places[] = {{IDC_FOLDER, {R_FOLDER}}, {IDC_BROWSE, {R_BROWSE}}, {IDC_STATUS, {R_STATUS}}, {IDC_BLOG, {R_BLOG}}, {IDC_BILIBILI, {R_BILIBILI}},
                                                 {IDC_INSTALL, {R_INSTALL}}, {IDC_REMOVE, {R_REMOVE}}, {IDCANCEL, {R_CLOSE}}};
    for (const auto& p : places) {
        const Box at = scaled(p.box);
        const int down = p.id == IDC_FOLDER ? scaled({0, 3, 0, 0}).y : 0;  // the path stands in the middle of its box
        MoveWindow(GetDlgItem(w, p.id), at.x, at.y + down, at.w, at.h - down, FALSE);
    }
}

static void refresh(HWND w, const wchar_t* message = nullptr) {
    std::wstring file;
    const State s = inspect(folder(w), g_payload, &file);
    SetDlgItemTextW(w, IDC_STATUS, message ? message : describe(s, file).c_str());
    const bool can = s == State::Ready || s == State::Installed || s == State::Incomplete || s == State::OtherVersion;
    EnableWindow(GetDlgItem(w, IDC_INSTALL), can);
    SetDlgItemTextW(w, IDC_INSTALL, s == State::Installed || s == State::Incomplete ? L"修复(&I)" : s == State::OtherVersion ? L"更新(&I)" : L"安装(&I)");
    EnableWindow(GetDlgItem(w, IDC_REMOVE), s == State::Installed || s == State::Incomplete || s == State::OtherVersion);
}

static void apply(HWND w, bool add) {
    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    SetDlgItemTextW(w, IDC_STATUS, add ? L"正在安装……" : L"正在卸载……");
    UpdateWindow(w);
    const Result r = add ? install(folder(w), g_payload) : uninstall(folder(w), g_payload);
    SetCursor(old);
    refresh(w, r.text.c_str());
    MessageBoxW(w, r.text.c_str(), L"《自由力量》简体中文汉化补丁", r.ok ? MB_ICONINFORMATION : MB_ICONWARNING);
    SendMessageW(w, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(GetDlgItem(w, IDCANCEL)), TRUE);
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

static INT_PTR CALLBACK window(HWND w, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_INITDIALOG: {
        HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP));
        SendMessageW(w, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        arrange(w);
        loadPage();
        addTips(w);
        g_text = font(L"ZCOOL KuaiLe", 20);
        g_path = font(L"Microsoft YaHei UI", 15);
        SendDlgItemMessageW(w, IDC_STATUS, WM_SETFONT, reinterpret_cast<WPARAM>(g_text), FALSE);
        SendDlgItemMessageW(w, IDC_FOLDER, WM_SETFONT, reinterpret_cast<WPARAM>(g_path), FALSE);
        SetDlgItemTextW(w, IDC_FOLDER, findGame().c_str());
        refresh(w);
        // Enter installs at once, or goes to the button that picks the folder.
        SetFocus(GetDlgItem(w, IsWindowEnabled(GetDlgItem(w, IDC_INSTALL)) ? IDC_INSTALL : IDC_BROWSE));
        return FALSE;
    }
    case WM_ERASEBKGND:
        paintPage(reinterpret_cast<HDC>(wp), 0, 0);
        SetWindowLongPtrW(w, DWLP_MSGRESULT, 1);
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wp), RGB(20, 18, 28));
        SetBkColor(reinterpret_cast<HDC>(wp), kPaper);
        return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH));
    case WM_SETCURSOR:
        if (!linkOf(static_cast<UINT>(GetDlgCtrlID(reinterpret_cast<HWND>(wp))))) break;
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        SetWindowLongPtrW(w, DWLP_MSGRESULT, TRUE);
        return TRUE;
    case WM_DRAWITEM:
        paintButton(w, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: {  // Enter presses the button that has the focus
            HWND at = GetFocus();
            const int id = GetDlgCtrlID(at);
            if (id == IDC_BROWSE || id == IDC_INSTALL || id == IDC_REMOVE || linkOf(static_cast<UINT>(id)) || id == IDCANCEL) SendMessageW(at, BM_CLICK, 0, 0);
            return TRUE;
        }
        case IDC_FOLDER:
            if (HIWORD(wp) == EN_CHANGE) refresh(w);
            return TRUE;
        case IDC_BROWSE:
            browse(w);
            return TRUE;
        case IDC_BLOG:
        case IDC_BILIBILI: {
            // The installer runs as administrator; Explorer opens the page with the rights of the user.
            wchar_t windows[MAX_PATH];
            GetWindowsDirectoryW(windows, MAX_PATH);
            ShellExecuteW(w, nullptr, (std::wstring(windows) + L"\\explorer.exe").c_str(), linkOf(LOWORD(wp))->address, nullptr, SW_SHOWNORMAL);
            return TRUE;
        }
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
        DeleteObject(g_text);
        DeleteObject(g_path);
        DeleteObject(g_page);
        break;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetDllDirectoryW(L"");
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const auto info = resource(IDR_INFO);
    g_payload = readPayload(std::string(info.begin(), info.end()), resource(IDR_CAB));
    ULONG_PTR drawing = 0;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&drawing, &input, nullptr) != Gdiplus::Ok) return 1;
    auto label = resource(IDR_FONT_LABEL), text = resource(IDR_FONT_TEXT);
    g_labels = std::make_unique<Gdiplus::PrivateFontCollection>();
    g_labels->AddMemoryFont(label.data(), static_cast<int>(label.size()));
    DWORD fonts = 0;
    HANDLE added = AddFontMemResourceEx(text.data(), static_cast<DWORD>(text.size()), nullptr, &fonts);
    DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_MAIN), nullptr, window, 0);
    if (added) RemoveFontMemResourceEx(added);
    g_labels.reset();
    Gdiplus::GdiplusShutdown(drawing);
    CoUninitialize();
    return 0;
}
