#include "OptionsDialog.h"
#include "CodeEdit.h"
#include "resource.h"
#include "CurlImport.h"
#include "Expr.h"
#include "HttpClient.h"
#include "JsonPath.h"
#include "StringUtil.h"
#include <Windows.h>
#include <CommCtrl.h>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")

namespace ui {

namespace {

using nlohmann::json;

struct EditCtx {
    ItemConfig* item;
    HINSTANCE hInst;
};

struct MainCtx {
    PluginConfig* cfg;
    HINSTANCE hInst;
};

// ---------- helpers ----------
std::wstring GetText(HWND h) {
    if (codeedit::IsScintilla(h)) return codeedit::GetText(h);
    int n = GetWindowTextLengthW(h);
    if (n <= 0) return L"";
    std::wstring s(n, L'\0');
    GetWindowTextW(h, s.data(), n + 1);
    return s;
}

std::wstring GetDlgText(HWND dlg, int id) { return GetText(GetDlgItem(dlg, id)); }

void SetDlgText(HWND dlg, int id, const std::wstring& s) {
    HWND ctrl = GetDlgItem(dlg, id);
    if (codeedit::IsScintilla(ctrl)) codeedit::SetText(ctrl, s);
    else SetWindowTextW(ctrl, s.c_str());
}

int GetDlgInt(HWND dlg, int id, int def = 0) {
    BOOL ok = FALSE;
    UINT v = GetDlgItemInt(dlg, id, &ok, FALSE);
    return ok ? (int)v : def;
}

void SetDlgInt(HWND dlg, int id, int v) {
    SetDlgItemInt(dlg, id, (UINT)v, FALSE);
}

// Multiline edit: split CRLF/LF into lines (trim each)
std::vector<std::wstring> TextToLines(const std::wstring& s) {
    std::vector<std::wstring> out;
    std::wstring line;
    for (wchar_t c : s) {
        if (c == L'\r') continue;
        if (c == L'\n') { line = strutil::Trim(line); if (!line.empty()) out.push_back(line); line.clear(); }
        else line.push_back(c);
    }
    line = strutil::Trim(line);
    if (!line.empty()) out.push_back(line);
    return out;
}

// Convert bare LF / CR / CRLF to CRLF so a Windows multi-line edit control
// renders line breaks (it ignores lone LF). Round-tripping through
// GetDlgItemText then config::UnescapeMultiline normalises back to LF.
std::wstring ToCrLf(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 4);
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L'\r') {
            out += L"\r\n";
            if (i + 1 < s.size() && s[i+1] == L'\n') ++i; // skip LF of CRLF
        } else if (c == L'\n') {
            out += L"\r\n";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

void SelectMethod(HWND hDlg, const std::wstring& method) {
    HWND cb = GetDlgItem(hDlg, IDC_METHOD);
    std::wstring m = method.empty() ? std::wstring(L"GET") : method;
    int idx = (int)SendMessageW(cb, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)m.c_str());
    if (idx == CB_ERR) {
        SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)m.c_str());
        idx = (int)SendMessageW(cb, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)m.c_str());
    }
    SendMessageW(cb, CB_SETCURSEL, (WPARAM)idx, 0);
}

void ApplyHostFont(HWND dlg);
void UseCodeFont(HWND dlg, int id);

struct CurlDlgCtx { std::wstring* text; };

INT_PTR CALLBACK CurlProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = reinterpret_cast<CurlDlgCtx*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, lp);
        ApplyHostFont(hDlg);
        SetWindowTextW(hDlg, L"导入 cURL");
        ShowWindow(GetDlgItem(hDlg, IDC_LBL_CURL), SW_HIDE);
        UseCodeFont(hDlg, IDC_CURL_TEXT);
        {
            RECT rc{};
            GetClientRect(hDlg, &rc);
            const int m = 16;
            MoveWindow(GetDlgItem(hDlg, IDC_CURL_TEXT), m, m,
                       rc.right - m * 2, rc.bottom - m * 2 - 40, TRUE);
            MoveWindow(GetDlgItem(hDlg, IDOK), rc.right - m - 72 * 2 - 8,
                       rc.bottom - m - 26, 72, 26, TRUE);
            MoveWindow(GetDlgItem(hDlg, IDCANCEL), rc.right - m - 72,
                       rc.bottom - m - 26, 72, 26, TRUE);
        }
        SetDlgText(hDlg, IDOK, L"导入");
        SetDlgText(hDlg, IDCANCEL, L"取消");
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK && ctx) {
            std::wstring text = strutil::Trim(GetDlgText(hDlg, IDC_CURL_TEXT));
            if (text.empty()) {
                MessageBoxW(hDlg, L"请先粘贴 curl 命令", L"提示", MB_ICONWARNING | MB_OK);
                return TRUE;
            }
            *ctx->text = std::move(text);
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(hDlg, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}

bool ShowCurlImport(HWND parent, HINSTANCE hInst, std::wstring& text) {
    CurlDlgCtx ctx{ &text };
    INT_PTR r = DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_CURL_IMPORT), parent,
                                CurlProc, (LPARAM)&ctx);
    return r == IDOK;
}

std::wstring LinesToText(const std::vector<std::wstring>& lines) {
    std::wstring s;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) s += L"\r\n";
        s += lines[i];
    }
    return s;
}

void Place(HWND dlg, int id, int x, int y, int w, int h) {
    if (HWND c = GetDlgItem(dlg, id)) MoveWindow(c, x, y, w, h, TRUE);
}

// 跟 TrafficMonitor 打开我们时的那个窗口用同一套字体。父窗口没有字体时再用系统对话框字体。
HFONT SystemDialogFont() {
    static HFONT font = nullptr;
    if (font) return font;
    NONCLIENTMETRICS ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0))
        font = CreateFontIndirectW(&ncm.lfMessageFont);
    if (!font) font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    return font;
}

BOOL CALLBACK ApplyChildFont(HWND child, LPARAM font) {
    SendMessageW(child, WM_SETFONT, (WPARAM)font, TRUE);
    return TRUE;
}

void ApplyHostFont(HWND dlg) {
    HWND parent = GetParent(dlg);
    HFONT font = parent ? (HFONT)SendMessageW(parent, WM_GETFONT, 0, 0) : nullptr;
    if (!font) font = SystemDialogFont();
    SendMessageW(dlg, WM_SETFONT, (WPARAM)font, FALSE);
    EnumChildWindows(dlg, ApplyChildFont, (LPARAM)font);
    if (HWND list = GetDlgItem(dlg, IDC_LIST_ITEMS)) {
        if (HWND header = ListView_GetHeader(list))
            SendMessageW(header, WM_SETFONT, (WPARAM)font, TRUE);
    }
}

// 只给 Body 和 cURL 粘贴框用。字号跟对话框字体走，避免等宽字比界面字体大一圈。
HFONT CodeFont(HWND dlg) {
    static HFONT font = nullptr;
    static HFONT basedOn = nullptr;
    HFONT dlgFont = (HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0);
    if (font && basedOn == dlgFont) return font;
    if (font && font != (HFONT)GetStockObject(SYSTEM_FIXED_FONT)) DeleteObject(font);
    font = nullptr;
    basedOn = nullptr;
    LOGFONTW lf{};
    if (!dlgFont || !GetObjectW(dlgFont, sizeof(lf), &lf)) {
        lf.lfHeight = -13;
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
    }
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    lf.lfQuality = CLEARTYPE_QUALITY;
    const wchar_t* faces[] = { L"Cascadia Mono", L"Consolas", L"Courier New" };
    HDC dc = GetDC(dlg);
    for (const wchar_t* face : faces) {
        wcscpy_s(lf.lfFaceName, face);
        HFONT created = CreateFontIndirectW(&lf);
        if (!created) continue;
        HFONT old = (HFONT)SelectObject(dc, created);
        wchar_t got[80] = {};
        GetTextFaceW(dc, 80, got);
        SelectObject(dc, old);
        if (lstrcmpiW(got, face) == 0) {
            font = created;
            basedOn = dlgFont;
            break;
        }
        DeleteObject(created);
    }
    ReleaseDC(dlg, dc);
    if (!font) {
        font = (HFONT)GetStockObject(SYSTEM_FIXED_FONT);
        basedOn = dlgFont;
    }
    return font;
}

void UseCodeFont(HWND dlg, int id) {
    if (HWND c = GetDlgItem(dlg, id))
        SendMessageW(c, WM_SETFONT, (WPARAM)CodeFont(dlg), TRUE);
}

void Cue(HWND dlg, int id, const wchar_t* text) {
    SendDlgItemMessageW(dlg, id, EM_SETCUEBANNER, TRUE, (LPARAM)text);
}

std::wstring FormatInterval(int ms) {
    if (ms <= 0) return L"默认";
    if (ms % 60000 == 0) return std::to_wstring(ms / 60000) + L" 分钟";
    if (ms % 1000 == 0) return std::to_wstring(ms / 1000) + L" 秒";
    return std::to_wstring(ms) + L" 毫秒";
}

std::wstring FormatAddress(const std::wstring& url) {
    size_t start = 0;
    size_t scheme = url.find(L"://");
    if (scheme != std::wstring::npos) start = scheme + 3;
    size_t cut = url.find_first_of(L"?#", start);
    std::wstring s = url.substr(start, cut == std::wstring::npos ? std::wstring::npos : cut - start);
    return s.empty() ? url : s;
}

// 字符串如果本身又是 JSON（例如 GraphQL 的 filters），排版后仍写回字符串，避免把 {{ }} 拆碎。
// 用 ordered_json，避免默认 json 按键名排序打乱字段。
void PrettyInside(nlohmann::ordered_json& j) {
    if (j.is_object() || j.is_array()) {
        for (auto& el : j) PrettyInside(el);
        return;
    }
    if (!j.is_string()) return;
    const std::string s = strutil::Trim(j.get<std::string>());
    if (s.size() < 2 || (s[0] != '{' && s[0] != '[')) return;
    try {
        auto inner = nlohmann::ordered_json::parse(s);
        if (!(inner.is_object() || inner.is_array())) return;
        PrettyInside(inner);
        j = inner.dump(2);
    } catch (...) {}
}

bool FormatBody(const std::wstring& in, std::wstring& out) {
    const std::string utf8 = strutil::Trim(strutil::WideToUtf8(in));
    if (utf8.empty()) return false;
    try {
        auto doc = nlohmann::ordered_json::parse(utf8);
        if (!(doc.is_object() || doc.is_array())) return false;
        PrettyInside(doc);
        out = strutil::Utf8ToWide(doc.dump(2));
        return true;
    } catch (...) {
        return false;
    }
}

void SizeListColumns(HWND list) {
    HWND header = ListView_GetHeader(list);
    if (!header || Header_GetItemCount(header) < 4) return;
    RECT r{};
    GetClientRect(list, &r);
    int url = r.right - 140 - 72 - 80 - GetSystemMetrics(SM_CXVSCROLL);
    if (url < 120) url = 120;
    ListView_SetColumnWidth(list, 0, 140);
    ListView_SetColumnWidth(list, 1, 72);
    ListView_SetColumnWidth(list, 2, 80);
    ListView_SetColumnWidth(list, 3, url);
}

void LayoutMain(HWND dlg) {
    RECT rc{};
    GetClientRect(dlg, &rc);
    const int m = 16;
    const int W = rc.right;
    const int H = rc.bottom;
    const int btnH = 28;
    const int btnW = 76;
    Place(dlg, IDC_LBL_INTERVAL, m, 20, 72, 20);
    Place(dlg, IDC_INTERVAL, m + 80, 16, 72, 26);
    Place(dlg, IDC_LBL_ITEMS, m + 160, 20, 40, 20);
    int x = m;
    int y = 52;
    Place(dlg, IDC_ADD, x, y, btnW, btnH); x += btnW + 8;
    Place(dlg, IDC_DELETE, x, y, btnW, btnH); x += btnW + 16;
    Place(dlg, IDC_UP, x, y, btnW, btnH); x += btnW + 8;
    Place(dlg, IDC_DOWN, x, y, btnW, btnH);
    y += btnH + 12;
    const int footer = 16 + btnH + 8 + 18 + 8;
    int listH = H - footer - y;
    if (listH < 80) listH = 80;
    Place(dlg, IDC_LIST_ITEMS, m, y, W - m * 2, listH);
    int hintY = y + listH + 8;
    Place(dlg, IDC_HINT, m, hintY + 2, W - m * 2 - btnW * 2 - 24, 18);
    Place(dlg, IDOK, W - m - btnW * 2 - 8, H - 16 - btnH, btnW, btnH);
    Place(dlg, IDCANCEL, W - m - btnW, H - 16 - btnH, btnW, btnH);
    if (HWND list = GetDlgItem(dlg, IDC_LIST_ITEMS)) SizeListColumns(list);
}

void LayoutEdit(HWND dlg) {
    RECT rc{};
    GetClientRect(dlg, &rc);
    const int m = 16;
    const int W = rc.right;
    const int H = rc.bottom;
    const int row = 26;
    const int gap = 12;
    int y = m;
    int labelW = 64;
    int fieldX = m + labelW;

    int mid = m + (W - m * 2) / 2;
    Place(dlg, IDC_LBL_NAME, m, y + 4, labelW, 18);
    Place(dlg, IDC_NAME, fieldX, y, mid - fieldX - 12, row);
    Place(dlg, IDC_LBL_ID, mid, y + 4, 28, 18);
    Place(dlg, IDC_ID, mid + 32, y, W - m - (mid + 32), row);
    y += row + gap;

    Place(dlg, IDC_LBL_URL, m, y + 4, labelW, 18);
    Place(dlg, IDC_URL, fieldX, y, W - m - fieldX, row);
    y += row + 16;

    Place(dlg, IDC_LBL_METHOD, m, y + 4, labelW, 18);
    Place(dlg, IDC_METHOD, fieldX, y, 96, row);
    int x = fieldX + 112;
    Place(dlg, IDC_LBL_INTERVAL_IT, x, y + 4, 40, 18);
    Place(dlg, IDC_INTERVAL_ITEM, x + 44, y, 72, row);
    Place(dlg, IDC_LBL_PREFIX, x + 120, y + 4, 28, 18);
    x += 156;
    Place(dlg, IDC_LBL_TIMEOUT, x, y + 4, 40, 18);
    Place(dlg, IDC_TIMEOUT, x + 44, y, 72, row);
    Place(dlg, IDC_LBL_SUFFIX, x + 120, y + 4, 28, 18);
    y += row + gap;

    Place(dlg, IDC_LBL_TIMEZONE, m, y + 4, labelW, 18);
    Place(dlg, IDC_TIMEZONE, fieldX, y, 96, row);
    Place(dlg, IDC_LBL_ACTIVE, fieldX + 112, y + 4, 72, 18);
    Place(dlg, IDC_ACTIVE_HOURS, fieldX + 188, y, 108, row);
    Place(dlg, IDC_CURL_IMPORT, W - m - 108, y - 1, 108, 28);
    y += row + 18;

    Place(dlg, IDC_LBL_HEADERS, m, y, 80, 16);
    y += 20;
    const int headersH = 104;
    Place(dlg, IDC_HEADERS, m, y, W - m * 2, headersH);
    y += headersH + 14;

    const int buttonsH = 28;
    const int testH = 56;
    const int templateH = 76;
    const int tail = 16 + buttonsH + 12 + testH + 12 + 20 + templateH + 14;
    int bodyH = H - y - 20 - tail;
    if (bodyH < 96) bodyH = 96;
    Place(dlg, IDC_LBL_BODY, m, y + 4, 48, 16);
    Place(dlg, IDC_FORMAT, W - m - 72, y, 72, 26);
    y += 28;
    Place(dlg, IDC_BODY, m, y, W - m * 2, bodyH);
    y += bodyH + 14;

    Place(dlg, IDC_LBL_JSONPATH, m, y, 80, 16);
    y += 20;
    Place(dlg, IDC_JSONPATH, m, y, W - m * 2, templateH);
    y += templateH + 12;

    Place(dlg, IDC_TEST, m, y, 84, 26);
    Place(dlg, IDC_TEST_RESULT, m + 96, y, W - m * 2 - 96, testH);
    Place(dlg, IDOK, W - m - 72 * 2 - 8, H - 16 - buttonsH, 72, buttonsH);
    Place(dlg, IDCANCEL, W - m - 72, H - 16 - buttonsH, 72, buttonsH);
}

// ---------- edit dialog ----------
INT_PTR CALLBACK EditProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    static EditCtx* ctx = nullptr;
    switch (msg) {
    case WM_INITDIALOG: {
        ctx = reinterpret_cast<EditCtx*>(lp);
        ApplyHostFont(hDlg);
        SetWindowTextW(hDlg, L"编辑项目");

        SetDlgText(hDlg, IDC_LBL_NAME,        L"名称");
        SetDlgText(hDlg, IDC_LBL_ID,          L"ID");
        SetDlgText(hDlg, IDC_LBL_URL,         L"URL");
        SetDlgText(hDlg, IDC_LBL_METHOD,      L"方法");
        SetDlgText(hDlg, IDC_LBL_JSONPATH,    L"显示模板");
        SetDlgText(hDlg, IDC_LBL_HEADERS,     L"请求头");
        SetDlgText(hDlg, IDC_LBL_BODY,        L"Body");
        SetDlgText(hDlg, IDC_LBL_INTERVAL_IT, L"间隔");
        SetDlgText(hDlg, IDC_LBL_TIMEOUT,     L"超时");
        SetDlgText(hDlg, IDC_LBL_PREFIX,      L"ms");
        SetDlgText(hDlg, IDC_LBL_SUFFIX,      L"ms");
        SetDlgText(hDlg, IDC_LBL_TIMEZONE,    L"时区");
        SetDlgText(hDlg, IDC_LBL_ACTIVE,      L"运行时段");
        SetDlgText(hDlg, IDC_CURL_IMPORT,     L"导入 cURL");
        SetDlgText(hDlg, IDC_FORMAT,          L"格式化");
        SetDlgText(hDlg, IDC_TEST,            L"测试");
        SetDlgText(hDlg, IDOK,                L"确定");
        SetDlgText(hDlg, IDCANCEL,            L"取消");

        HWND cb = GetDlgItem(hDlg, IDC_METHOD);
        for (auto* m : { L"GET", L"POST", L"PUT", L"DELETE", L"HEAD", L"PATCH" }) {
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)m);
        }

        const ItemConfig& it = *ctx->item;
        SetDlgText(hDlg, IDC_NAME,        it.name);
        SetDlgText(hDlg, IDC_ID,          it.id);
        SetDlgText(hDlg, IDC_URL,         it.url);
        SetDlgText(hDlg, IDC_JSONPATH,    ToCrLf(it.jsonpath));
        SetDlgInt (hDlg, IDC_INTERVAL_ITEM, it.interval_ms);
        SetDlgInt (hDlg, IDC_TIMEOUT,       it.timeout_ms > 0 ? it.timeout_ms : 8000);
        SetDlgText(hDlg, IDC_TIMEZONE,      it.timezone);
        SetDlgText(hDlg, IDC_ACTIVE_HOURS,  it.active_hours);
        SelectMethod(hDlg, it.method);

        codeedit::Replace(hDlg, IDC_HEADERS, codeedit::Kind::Header);
        codeedit::Replace(hDlg, IDC_BODY, codeedit::Kind::Json);
        SetDlgText(hDlg, IDC_HEADERS, LinesToText(it.headers));
        SetDlgText(hDlg, IDC_BODY,    ToCrLf(strutil::Utf8ToWide(it.body)));
        Cue(hDlg, IDC_TIMEZONE, L"+08:00");
        Cue(hDlg, IDC_ACTIVE_HOURS, L"08:00-18:00");
        Cue(hDlg, IDC_INTERVAL_ITEM, L"0 为默认");
        LayoutEdit(hDlg);
        return TRUE;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) LayoutEdit(hDlg);
        return TRUE;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = 820;
        mmi->ptMinTrackSize.y = 760;
        return TRUE;
    }
    case WM_NOTIFY:
        codeedit::HandleNotify(reinterpret_cast<NMHDR*>(lp));
        return FALSE;
    case WM_APP + 2:
        codeedit::Restyle(reinterpret_cast<HWND>(lp));
        return TRUE;
    case WM_COMMAND: {
        WORD id = LOWORD(wp);
        if (id == IDOK) {
            ItemConfig& it = *ctx->item;
            it.name        = strutil::Trim(GetDlgText(hDlg, IDC_NAME));
            it.id          = strutil::Trim(GetDlgText(hDlg, IDC_ID));
            it.url         = strutil::Trim(GetDlgText(hDlg, IDC_URL));
            it.jsonpath    = config::UnescapeMultiline(GetDlgText(hDlg, IDC_JSONPATH));
            it.method      = strutil::Trim(GetDlgText(hDlg, IDC_METHOD));
            if (it.method.empty()) it.method = L"GET";
            it.interval_ms = GetDlgInt(hDlg, IDC_INTERVAL_ITEM, 0);
            it.timeout_ms  = GetDlgInt(hDlg, IDC_TIMEOUT, 8000);
            it.headers     = TextToLines(GetDlgText(hDlg, IDC_HEADERS));
            it.body        = strutil::WideToUtf8(GetDlgText(hDlg, IDC_BODY));
            it.timezone    = strutil::Trim(GetDlgText(hDlg, IDC_TIMEZONE));
            it.active_hours = strutil::Trim(GetDlgText(hDlg, IDC_ACTIVE_HOURS));

            std::wstring fieldErr;
            bool local = false;
            int offset = 0;
            if (!expr::ParseTimeZone(it.timezone, local, offset, fieldErr)) {
                MessageBoxW(hDlg, fieldErr.c_str(), L"提示", MB_ICONWARNING | MB_OK);
                return TRUE;
            }
            if (!expr::ValidateActiveHours(it.active_hours, fieldErr)) {
                MessageBoxW(hDlg, fieldErr.c_str(), L"提示", MB_ICONWARNING | MB_OK);
                return TRUE;
            }

            if (it.id.empty() || it.url.empty()) {
                MessageBoxW(hDlg, L"ID 和 URL 不能为空", L"提示", MB_ICONWARNING | MB_OK);
                return TRUE;
            }
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) { EndDialog(hDlg, IDCANCEL); return TRUE; }
        if (id == IDC_TEST) {
            // Build a temporary ItemConfig from current fields and run a one-shot fetch.
            ItemConfig tmp;
            tmp.url      = strutil::Trim(GetDlgText(hDlg, IDC_URL));
            tmp.method   = strutil::Trim(GetDlgText(hDlg, IDC_METHOD));
            if (tmp.method.empty()) tmp.method = L"GET";
            tmp.headers  = TextToLines(GetDlgText(hDlg, IDC_HEADERS));
            tmp.body     = strutil::WideToUtf8(GetDlgText(hDlg, IDC_BODY));
            tmp.jsonpath = config::UnescapeMultiline(GetDlgText(hDlg, IDC_JSONPATH));
            tmp.timeout_ms = GetDlgInt(hDlg, IDC_TIMEOUT, 8000);
            tmp.timezone = strutil::Trim(GetDlgText(hDlg, IDC_TIMEZONE));

            if (tmp.url.empty()) {
                SetDlgText(hDlg, IDC_TEST_RESULT, L"URL 为空");
                return TRUE;
            }
            {
                std::wstring fieldErr;
                bool local = false;
                int offset = 0;
                if (!expr::ParseTimeZone(tmp.timezone, local, offset, fieldErr)) {
                    SetDlgText(hDlg, IDC_TEST_RESULT, L"时区错误: " + fieldErr);
                    return TRUE;
                }
            }
            SetDlgText(hDlg, IDC_TEST_RESULT, L"请求中...");
            EnableWindow(GetDlgItem(hDlg, IDC_TEST), FALSE);

            // Run on background thread so the dialog stays responsive.
            HWND dlg = hDlg;
            std::thread([dlg, tmp]() {
                expr::Clock clock;
                std::wstring err;
                http::Request req;
                req.method = tmp.method;
                req.timeout_ms = tmp.timeout_ms > 0 ? tmp.timeout_ms : 8000;
                std::wstring msg;
                if (!expr::MakeClock(tmp.timezone, clock, err) ||
                    !expr::ExpandRequest(tmp.url, tmp.headers, tmp.body, clock,
                                         req.url, req.headers, req.body, err)) {
                    msg = L"表达式错误: " + err;
                    std::wstring* heap = new std::wstring(std::move(msg));
                    if (!PostMessageW(dlg, WM_APP + 1, 0, (LPARAM)heap)) delete heap;
                    return;
                }
                http::Response r = http::Fetch(req);

                if (!r.ok) {
                    msg = L"请求失败: " + r.error;
                    if (!r.body.empty()) msg += L"\r\n响应: " + strutil::Utf8ToWide(r.body.substr(0, 500));
                } else {
                    msg = L"HTTP " + std::to_wstring(r.status);
                    if (tmp.jsonpath.empty()) {
                        msg += L"\r\n--- 原始响应 (前 500 字节) ---\r\n";
                        msg += strutil::Utf8ToWide(r.body.substr(0, 500));
                    } else {
                        try {
                            json doc = json::parse(r.body, nullptr, true, true);
                            std::string p = strutil::WideToUtf8(tmp.jsonpath);
                            std::string rendered = jpath::RenderTemplate(doc, p, "--");
                            msg += L"\r\n[渲染结果]\r\n";
                            msg += strutil::Utf8ToWide(rendered);
                        } catch (const std::exception& e) {
                            msg += L"\r\nJSON 解析失败: " + strutil::Utf8ToWide(e.what());
                            if (!r.body.empty()) {
                                msg += L"\r\n响应预览:\r\n";
                                msg += strutil::Utf8ToWide(r.body.substr(0, 500));
                            }
                        }
                    }
                }
                // Marshal back to UI thread.
                std::wstring* heap = new std::wstring(std::move(msg));
                if (!PostMessageW(dlg, WM_APP + 1, 0, (LPARAM)heap)) delete heap;
            }).detach();
            return TRUE;
        }
        if (id == IDC_CURL_IMPORT) {
            std::wstring command;
            if (!ShowCurlImport(hDlg, ctx->hInst, command)) return TRUE;
            curlimport::Result parsed = curlimport::Parse(command);
            if (!parsed.ok) {
                MessageBoxW(hDlg, parsed.error.c_str(), L"无法解析 cURL", MB_ICONWARNING | MB_OK);
                return TRUE;
            }
            SetDlgText(hDlg, IDC_URL, parsed.url);
            SelectMethod(hDlg, parsed.method);
            SetDlgText(hDlg, IDC_HEADERS, LinesToText(parsed.headers));
            SetDlgText(hDlg, IDC_BODY, ToCrLf(parsed.body));
            return TRUE;
        }
        if (id == IDC_FORMAT) {
            std::wstring raw = GetDlgText(hDlg, IDC_BODY);
            if (strutil::Trim(raw).empty()) return TRUE;
            std::wstring pretty;
            if (!FormatBody(raw, pretty)) {
                MessageBoxW(hDlg, L"Body 不是 JSON", L"格式化", MB_ICONWARNING | MB_OK);
                return TRUE;
            }
            SetDlgText(hDlg, IDC_BODY, ToCrLf(pretty));
            return TRUE;
        }
        // 下拉列表的高度就是控件高度。平时收成一行，展开时再拉高，否则会盖住下面的输入框。
        if (id == IDC_METHOD && HIWORD(wp) == CBN_DROPDOWN) {
            HWND cb = GetDlgItem(hDlg, IDC_METHOD);
            RECT r{};
            GetWindowRect(cb, &r);
            MapWindowPoints(nullptr, hDlg, reinterpret_cast<POINT*>(&r), 2);
            SetWindowPos(cb, HWND_TOP, r.left, r.top, r.right - r.left, 200, SWP_NOACTIVATE);
            return TRUE;
        }
        if (id == IDC_METHOD && HIWORD(wp) == CBN_CLOSEUP) {
            LayoutEdit(hDlg);
            return TRUE;
        }
        break;
    }
    case WM_APP + 1: {
        std::wstring* msg = reinterpret_cast<std::wstring*>(lp);
        if (msg) {
            SetDlgText(hDlg, IDC_TEST_RESULT, *msg);
            delete msg;
        }
        EnableWindow(GetDlgItem(hDlg, IDC_TEST), TRUE);
        return TRUE;
    }
    }
    return FALSE;
}

bool ShowEdit(HWND parent, HINSTANCE hInst, ItemConfig& it) {
    EditCtx ctx{ &it, hInst };
    INT_PTR r = DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_EDIT_ITEM), parent,
                                EditProc, (LPARAM)&ctx);
    return r == IDOK;
}

// ---------- main dialog ----------
void RefreshList(HWND list, const PluginConfig& cfg, int selectIdx = -1) {
    ListView_DeleteAllItems(list);
    static thread_local std::vector<std::wstring> cells;
    cells.clear();
    cells.reserve(cfg.items.size() * 3);
    for (size_t i = 0; i < cfg.items.size(); ++i) {
        const auto& it = cfg.items[i];
        cells.push_back(it.method.empty() ? L"GET" : it.method);
        cells.push_back(FormatInterval(it.interval_ms));
        cells.push_back(FormatAddress(it.url));
        LVITEMW lv{};
        lv.mask = LVIF_TEXT;
        lv.iItem = (int)i;
        lv.pszText = (LPWSTR)it.name.c_str();
        ListView_InsertItem(list, &lv);
        ListView_SetItemText(list, (int)i, 1, (LPWSTR)cells[i * 3].c_str());
        ListView_SetItemText(list, (int)i, 2, (LPWSTR)cells[i * 3 + 1].c_str());
        ListView_SetItemText(list, (int)i, 3, (LPWSTR)cells[i * 3 + 2].c_str());
    }
    if (selectIdx >= 0 && selectIdx < (int)cfg.items.size()) {
        ListView_SetItemState(list, selectIdx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, selectIdx, FALSE);
    }
}

int GetSelected(HWND list) {
    return ListView_GetNextItem(list, -1, LVNI_SELECTED);
}

INT_PTR CALLBACK MainProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    static MainCtx* ctx = nullptr;
    switch (msg) {
    case WM_INITDIALOG: {
        ctx = reinterpret_cast<MainCtx*>(lp);
        ApplyHostFont(hDlg);
        SetWindowTextW(hDlg, L"DataRelay");
        SetDlgText(hDlg, IDC_LBL_INTERVAL, L"默认间隔");
        SetDlgText(hDlg, IDC_LBL_ITEMS,    L"毫秒");
        SetDlgText(hDlg, IDC_ADD,    L"新增");
        SetDlgText(hDlg, IDC_DELETE, L"删除");
        SetDlgText(hDlg, IDC_UP,     L"上移");
        SetDlgText(hDlg, IDC_DOWN,   L"下移");
        SetDlgText(hDlg, IDC_HINT,
            L"增删和排序在重启 TrafficMonitor 后才会反映到任务栏。");
        SetDlgText(hDlg, IDOK,       L"确定");
        SetDlgText(hDlg, IDCANCEL,   L"取消");

        SetDlgInt(hDlg, IDC_INTERVAL, ctx->cfg->interval_ms);

        HWND list = GetDlgItem(hDlg, IDC_LIST_ITEMS);
        ListView_SetExtendedListViewStyle(list,
            LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        struct Col { const wchar_t* t; int w; } cols[] = {
            { L"名称", 140 },
            { L"方法",  72 },
            { L"间隔",  80 },
            { L"地址", 240 },
        };
        for (int i = 0; i < 4; ++i) {
            LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH;
            c.pszText = (LPWSTR)cols[i].t; c.cx = cols[i].w;
            ListView_InsertColumn(list, i, &c);
        }
        RefreshList(list, *ctx->cfg, ctx->cfg->items.empty() ? -1 : 0);
        ApplyHostFont(hDlg);
        LayoutMain(hDlg);
        return TRUE;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) LayoutMain(hDlg);
        return TRUE;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = 640;
        mmi->ptMinTrackSize.y = 420;
        return TRUE;
    }
    case WM_NOTIFY: {
        NMHDR* nm = (NMHDR*)lp;
        if (nm->idFrom == IDC_LIST_ITEMS && nm->code == NM_DBLCLK) {
            int sel = GetSelected(GetDlgItem(hDlg, IDC_LIST_ITEMS));
            if (sel >= 0) PostMessageW(hDlg, WM_COMMAND, MAKEWPARAM(IDC_EDIT, BN_CLICKED), 0);
        }
        break;
    }
    case WM_COMMAND: {
        WORD id = LOWORD(wp);
        HWND list = GetDlgItem(hDlg, IDC_LIST_ITEMS);
        PluginConfig& cfg = *ctx->cfg;

        if (id == IDC_ADD) {
            ItemConfig nw;
            nw.name = L"NewItem";
            nw.id   = L"new_item_" + std::to_wstring(cfg.items.size());
            nw.method = L"GET";
            nw.timeout_ms = 8000;
            if (ShowEdit(hDlg, ctx->hInst, nw)) {
                cfg.items.push_back(std::move(nw));
                RefreshList(list, cfg, (int)cfg.items.size() - 1);
            }
            return TRUE;
        }
        if (id == IDC_EDIT) {
            int sel = GetSelected(list);
            if (sel >= 0 && sel < (int)cfg.items.size()) {
                ItemConfig copy = cfg.items[sel];
                if (ShowEdit(hDlg, ctx->hInst, copy)) {
                    cfg.items[sel] = std::move(copy);
                    RefreshList(list, cfg, sel);
                }
            }
            return TRUE;
        }
        if (id == IDC_DELETE) {
            int sel = GetSelected(list);
            if (sel >= 0 && sel < (int)cfg.items.size()) {
                if (MessageBoxW(hDlg, L"确认删除该项目？", L"确认", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                    cfg.items.erase(cfg.items.begin() + sel);
                    int newSel = sel >= (int)cfg.items.size() ? (int)cfg.items.size() - 1 : sel;
                    RefreshList(list, cfg, newSel);
                }
            }
            return TRUE;
        }
        if (id == IDC_UP) {
            int sel = GetSelected(list);
            if (sel > 0) { std::swap(cfg.items[sel], cfg.items[sel-1]); RefreshList(list, cfg, sel-1); }
            return TRUE;
        }
        if (id == IDC_DOWN) {
            int sel = GetSelected(list);
            if (sel >= 0 && sel + 1 < (int)cfg.items.size()) {
                std::swap(cfg.items[sel], cfg.items[sel+1]);
                RefreshList(list, cfg, sel+1);
            }
            return TRUE;
        }
        if (id == IDOK) {
            cfg.interval_ms = GetDlgInt(hDlg, IDC_INTERVAL, 5000);
            if (cfg.interval_ms < 500) cfg.interval_ms = 500;
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) { EndDialog(hDlg, IDCANCEL); return TRUE; }
        break;
    }
    }
    return FALSE;
}

} // namespace

bool ShowOptions(HWND parent, HINSTANCE hInst, PluginConfig& cfg) {
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    MainCtx ctx{ &cfg, hInst };
    INT_PTR r = DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_MAIN_OPTIONS),
                                parent, MainProc, (LPARAM)&ctx);
    return r == IDOK;
}

} // namespace ui
