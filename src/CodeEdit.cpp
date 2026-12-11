#include "CodeEdit.h"
#include "StringUtil.h"
#include <Scintilla.h>
#include <string>
#include <vector>

namespace codeedit {

namespace {

constexpr wchar_t kKindProp[] = L"DataRelayEditKind";
constexpr wchar_t kPendingProp[] = L"DataRelayRestyle";

constexpr unsigned char kDefault = 0;
constexpr unsigned char kString = 1;
constexpr unsigned char kNumber = 2;
constexpr unsigned char kKeyword = 3;
constexpr unsigned char kPunct = 4;
constexpr unsigned char kTemplate = 5;
constexpr unsigned char kKey = 6;

void Paint(std::vector<unsigned char>& style, size_t from, size_t to, unsigned char s) {
    if (to > style.size()) to = style.size();
    for (size_t i = from; i < to; ++i) style[i] = s;
}

bool IsWs(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool IsIdent(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool WordAt(const std::string& text, size_t i, const char* word) {
    const size_t n = strlen(word);
    if (i + n > text.size() || text.compare(i, n, word) != 0) return false;
    if (i > 0 && IsIdent((unsigned char)text[i - 1])) return false;
    if (i + n < text.size() && IsIdent((unsigned char)text[i + n])) return false;
    return true;
}

// {{ ... }} 单独上色，包在字符串里也认。
void PaintTemplates(const std::string& text, std::vector<unsigned char>& style) {
    for (size_t i = 0; i + 1 < text.size();) {
        if (text[i] != '{' || text[i + 1] != '{') { ++i; continue; }
        size_t end = i + 2;
        while (end + 1 < text.size() && !(text[end] == '}' && text[end + 1] == '}')) ++end;
        if (end + 1 < text.size()) end += 2;
        Paint(style, i, end, kTemplate);
        i = end;
    }
}

void StyleJson(const std::string& text, std::vector<unsigned char>& style) {
    style.assign(text.size(), kDefault);
    const size_t n = text.size();
    size_t i = 0;
    while (i < n) {
        const unsigned char c = (unsigned char)text[i];
        if (IsWs(c) || c >= 0x80) { ++i; continue; }
        if (c == '"') {
            const size_t start = i++;
            while (i < n) {
                if (text[i] == '\\' && i + 1 < n) { i += 2; continue; }
                if (text[i] == '"') { ++i; break; }
                ++i;
            }
            size_t look = i;
            while (look < n && IsWs((unsigned char)text[look])) ++look;
            const unsigned char sty = (look < n && text[look] == ':') ? kKey : kString;
            Paint(style, start, i, sty);
            continue;
        }
        if (WordAt(text, i, "true") || WordAt(text, i, "false") || WordAt(text, i, "null")) {
            const size_t len = (text[i] == 'f') ? 5 : (text[i] == 't' ? 4 : 4);
            Paint(style, i, i + len, kKeyword);
            i += len;
            continue;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t j = i;
            if (text[j] == '-') ++j;
            bool digit = false;
            while (j < n && text[j] >= '0' && text[j] <= '9') { digit = true; ++j; }
            if (j < n && text[j] == '.') {
                ++j;
                while (j < n && text[j] >= '0' && text[j] <= '9') { digit = true; ++j; }
            }
            if (digit && j < n && (text[j] == 'e' || text[j] == 'E')) {
                size_t e = j + 1;
                if (e < n && (text[e] == '+' || text[e] == '-')) ++e;
                while (e < n && text[e] >= '0' && text[e] <= '9') ++e;
                j = e;
            }
            if (digit) {
                Paint(style, i, j, kNumber);
                i = j;
                continue;
            }
        }
        if (c == '{' || c == '}' || c == '[' || c == ']' || c == ':' || c == ',') {
            Paint(style, i, i + 1, kPunct);
            ++i;
            continue;
        }
        ++i;
    }
    PaintTemplates(text, style);
}

void StyleHeader(const std::string& text, std::vector<unsigned char>& style) {
    style.assign(text.size(), kDefault);
    size_t i = 0;
    while (i < text.size()) {
        const size_t line = i;
        while (i < text.size() && text[i] != '\n') ++i;
        const size_t lineEnd = i;
        size_t name = line;
        while (name < lineEnd && IsWs((unsigned char)text[name])) ++name;
        const size_t colon = text.find(':', name);
        if (colon != std::string::npos && colon < lineEnd && name < colon) {
            Paint(style, name, colon, kKey);
            Paint(style, colon, colon + 1, kPunct);
        }
        if (i < text.size() && text[i] == '\n') ++i;
    }
}

int PointSize(HWND dlg) {
    HFONT font = (HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0);
    LOGFONTW lf{};
    if (!font || !GetObjectW(font, sizeof(lf), &lf) || lf.lfHeight == 0) return 9;
    HDC dc = GetDC(dlg);
    const int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(dlg, dc);
    const int px = lf.lfHeight < 0 ? -lf.lfHeight : lf.lfHeight;
    int pt = MulDiv(px, 72, dpi > 0 ? dpi : 96);
    if (pt < 8) pt = 8;
    if (pt > 18) pt = 18;
    return pt;
}

const char* MonoFace() {
    static const char* face = nullptr;
    if (face) return face;
    const wchar_t* names[] = { L"Cascadia Mono", L"Consolas", L"Courier New" };
    HDC dc = GetDC(nullptr);
    face = "Consolas";
    for (const wchar_t* name : names) {
        HFONT created = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, name);
        if (!created) continue;
        HFONT old = (HFONT)SelectObject(dc, created);
        wchar_t got[80] = {};
        GetTextFaceW(dc, 80, got);
        SelectObject(dc, old);
        DeleteObject(created);
        if (lstrcmpiW(got, name) == 0) {
            if (name == names[0]) face = "Cascadia Mono";
            else if (name == names[1]) face = "Consolas";
            else face = "Courier New";
            break;
        }
    }
    ReleaseDC(nullptr, dc);
    return face;
}

void ApplyColors(HWND editor, HWND dlg) {
    const int pt = PointSize(dlg);
    SendMessageW(editor, SCI_STYLESETFONT, STYLE_DEFAULT, (LPARAM)MonoFace());
    SendMessageW(editor, SCI_STYLESETSIZE, STYLE_DEFAULT, pt);
    SendMessageW(editor, SCI_STYLESETFORE, STYLE_DEFAULT, RGB(32, 32, 32));
    SendMessageW(editor, SCI_STYLECLEARALL, 0, 0);
    SendMessageW(editor, SCI_STYLESETFORE, kString, RGB(22, 120, 70));
    SendMessageW(editor, SCI_STYLESETFORE, kNumber, RGB(20, 90, 170));
    SendMessageW(editor, SCI_STYLESETFORE, kKeyword, RGB(130, 60, 150));
    SendMessageW(editor, SCI_STYLESETFORE, kPunct, RGB(110, 110, 110));
    SendMessageW(editor, SCI_STYLESETFORE, kTemplate, RGB(0, 120, 140));
    SendMessageW(editor, SCI_STYLESETFORE, kKey, RGB(18, 78, 150));
    SendMessageW(editor, SCI_SETCARETFORE, RGB(20, 20, 20), 0);
    SendMessageW(editor, SCI_SETSELBACK, 1, RGB(173, 214, 255));
}

Kind EditorKind(HWND editor) {
    return (Kind)(INT_PTR)GetPropW(editor, kKindProp);
}

} // namespace

bool IsScintilla(HWND hwnd) {
    wchar_t cls[32] = {};
    return GetClassNameW(hwnd, cls, 32) > 0 && lstrcmpW(cls, L"Scintilla") == 0;
}

std::wstring GetText(HWND editor) {
    const LRESULT bytes = SendMessageW(editor, SCI_GETTEXTLENGTH, 0, 0);
    if (bytes <= 0) return L"";
    std::string utf8((size_t)bytes + 1, '\0');
    SendMessageW(editor, SCI_GETTEXT, (WPARAM)(bytes + 1), (LPARAM)utf8.data());
    utf8.resize((size_t)bytes);
    return strutil::Utf8ToWide(utf8);
}

void SetText(HWND editor, const std::wstring& text) {
    const std::string utf8 = strutil::WideToUtf8(text);
    SendMessageW(editor, SCI_SETTEXT, 0, (LPARAM)utf8.c_str());
}

void Restyle(HWND editor) {
    if (!editor || !IsScintilla(editor)) return;
    RemovePropW(editor, kPendingProp);
    const LRESULT bytes = SendMessageW(editor, SCI_GETLENGTH, 0, 0);
    if (bytes <= 0) return;
    std::string utf8((size_t)bytes + 1, '\0');
    SendMessageW(editor, SCI_GETTEXT, (WPARAM)(bytes + 1), (LPARAM)utf8.data());
    utf8.resize((size_t)bytes);
    std::vector<unsigned char> style;
    if (EditorKind(editor) == Kind::Header) StyleHeader(utf8, style);
    else StyleJson(utf8, style);
    if (style.empty()) return;
    SendMessageW(editor, SCI_STARTSTYLING, 0, 0);
    SendMessageW(editor, SCI_SETSTYLINGEX, (WPARAM)style.size(), (LPARAM)style.data());
}

void HandleNotify(NMHDR* hdr) {
    if (!hdr || hdr->code != SCN_MODIFIED || !IsScintilla(hdr->hwndFrom)) return;
    const auto* scn = reinterpret_cast<const SCNotification*>(hdr);
    const int mod = scn->modificationType;
    if ((mod & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) == 0) return;
    if (GetPropW(hdr->hwndFrom, kPendingProp)) return;
    SetPropW(hdr->hwndFrom, kPendingProp, (HANDLE)1);
    PostMessageW(GetParent(hdr->hwndFrom), WM_APP + 2, 0, (LPARAM)hdr->hwndFrom);
}

void Replace(HWND dlg, int id, Kind kind) {
    HWND old = GetDlgItem(dlg, id);
    if (!old) return;
    static bool registered = false;
    const HINSTANCE inst = (HINSTANCE)GetWindowLongPtrW(dlg, GWLP_HINSTANCE);
    if (!registered) {
        Scintilla_RegisterClasses(inst);
        registered = true;
    }
    RECT rc{};
    GetWindowRect(old, &rc);
    MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT*>(&rc), 2);
    const int x = rc.left;
    const int y = rc.top;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    DestroyWindow(old);
    HWND editor = CreateWindowExW(WS_EX_CLIENTEDGE, L"Scintilla", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL,
        x, y, w, h, dlg, (HMENU)(INT_PTR)id, inst, nullptr);
    if (!editor) return;
    SetPropW(editor, kKindProp, (HANDLE)(INT_PTR)kind);
    SendMessageW(editor, SCI_SETCODEPAGE, SC_CP_UTF8, 0);
    SendMessageW(editor, SCI_SETWRAPMODE, SC_WRAP_WORD, 0);
    SendMessageW(editor, SCI_SETHSCROLLBAR, 0, 0);
    SendMessageW(editor, SCI_SETTABWIDTH, kind == Kind::Json ? 2 : 4, 0);
    SendMessageW(editor, SCI_SETMARGINWIDTHN, 0, 0);
    SendMessageW(editor, SCI_SETMARGINWIDTHN, 1, 0);
    ApplyColors(editor, dlg);
}

} // namespace codeedit
