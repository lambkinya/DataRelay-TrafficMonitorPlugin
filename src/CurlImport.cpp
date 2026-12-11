#include "CurlImport.h"
#include "StringUtil.h"
#include <cwctype>

namespace curlimport {

namespace {

std::wstring Upper(std::wstring s) {
    for (wchar_t& c : s) c = (wchar_t)towupper(c);
    return s;
}

bool EndsWithIgnoreCase(const std::wstring& s, const wchar_t* suffix) {
    const size_t n = wcslen(suffix);
    if (s.size() < n) return false;
    return strutil::IEquals(s.substr(s.size() - n), suffix);
}

Result Fail(const wchar_t* msg) {
    Result r;
    r.error = msg;
    return r;
}

bool IsCurlProgram(const std::wstring& t) {
    if (strutil::IEquals(t, L"curl")) return true;
    if (EndsWithIgnoreCase(t, L"curl.exe")) return true;
    if (EndsWithIgnoreCase(t, L"/curl") || EndsWithIgnoreCase(t, L"\\curl")) return true;
    return false;
}

bool IsCmdCopy(const std::wstring& in) {
    if (in.find(L"^\"") != std::wstring::npos) return true;
    size_t i = 0;
    while (i < in.size()) {
        size_t eol = in.find_first_of(L"\r\n", i);
        if (eol == std::wstring::npos) eol = in.size();
        size_t end = eol;
        while (end > i && (in[end - 1] == L' ' || in[end - 1] == L'\t')) --end;
        if (end > i && in[end - 1] == L'^') return true;
        if (eol >= in.size()) break;
        if (in[eol] == L'\r') ++eol;
        if (eol < in.size() && in[eol] == L'\n') ++eol;
        i = eol;
    }
    return false;
}

// cmd.exe uses ^ to escape the next character, including quotes written as ^".
std::wstring UnescapeCmdCarets(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'^' && i + 1 < s.size()) {
            out.push_back(s[++i]);
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

int HexVal(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

// Bash ANSI-C quotes: $'...'. i points at the first character inside the quotes.
bool ReadAnsiC(const std::wstring& s, size_t& i, std::wstring& tok, Result& err) {
    while (i < s.size()) {
        wchar_t c = s[i++];
        if (c == L'\'') return true;
        if (c != L'\\') {
            tok.push_back(c);
            continue;
        }
        if (i >= s.size()) break;
        wchar_t e = s[i++];
        switch (e) {
        case L'n': tok.push_back(L'\n'); break;
        case L'r': tok.push_back(L'\r'); break;
        case L't': tok.push_back(L'\t'); break;
        case L'a': tok.push_back(L'\a'); break;
        case L'b': tok.push_back(L'\b'); break;
        case L'f': tok.push_back(L'\f'); break;
        case L'v': tok.push_back(L'\v'); break;
        case L'\\':
        case L'\'':
        case L'"':
            tok.push_back(e);
            break;
        case L'u':
        case L'U': {
            const int digits = e == L'u' ? 4 : 8;
            unsigned cp = 0;
            bool ok = i + (size_t)digits <= s.size();
            for (int d = 0; ok && d < digits; ++d) {
                int h = HexVal(s[i + d]);
                if (h < 0) ok = false;
                else cp = (cp << 4) | (unsigned)h;
            }
            if (!ok) {
                tok.push_back(e);
                break;
            }
            i += digits;
            tok.push_back(cp <= 0xFFFF ? (wchar_t)cp : L'?');
            break;
        }
        case L'x': {
            unsigned cp = 0;
            int n = 0;
            while (n < 2 && i < s.size()) {
                int h = HexVal(s[i]);
                if (h < 0) break;
                cp = (cp << 4) | (unsigned)h;
                ++i;
                ++n;
            }
            if (n == 0) tok.push_back(L'x');
            else tok.push_back((wchar_t)cp);
            break;
        }
        default:
            tok.push_back(e);
            break;
        }
    }
    err = Fail(L"引号没有闭合");
    return false;
}

std::wstring JoinContinuations(const std::wstring& in) {
    std::wstring out;
    out.reserve(in.size());
    size_t i = 0;
    while (i < in.size()) {
        size_t eol = in.find_first_of(L"\r\n", i);
        if (eol == std::wstring::npos) eol = in.size();
        std::wstring line = in.substr(i, eol - i);
        size_t end = line.size();
        while (end > 0 && (line[end - 1] == L' ' || line[end - 1] == L'\t')) --end;
        bool cont = end > 0 && (line[end - 1] == L'\\' || line[end - 1] == L'^');
        if (cont) --end;
        out.append(line, 0, end);
        out.push_back(L' ');
        if (eol < in.size() && in[eol] == L'\r') ++eol;
        if (eol < in.size() && in[eol] == L'\n') ++eol;
        i = eol;
    }
    return out;
}

bool Tokenize(const std::wstring& s, std::vector<std::wstring>& toks, Result& err) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        wchar_t c = s[i];
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') { ++i; continue; }
        if (c == L'$' && i + 1 < n && s[i + 1] == L'\'') {
            i += 2;
            std::wstring tok;
            if (!ReadAnsiC(s, i, tok, err)) return false;
            toks.push_back(std::move(tok));
            continue;
        }
        if (c == L'\'') {
            ++i;
            size_t start = i;
            while (i < n && s[i] != L'\'') ++i;
            if (i >= n) { err = Fail(L"引号没有闭合"); return false; }
            toks.push_back(s.substr(start, i - start));
            ++i;
            continue;
        }
        if (c == L'"') {
            ++i;
            std::wstring tok;
            while (i < n && s[i] != L'"') {
                if (s[i] == L'\\' && i + 1 < n) {
                    wchar_t e = s[++i];
                    switch (e) {
                    case L'n': tok.push_back(L'\n'); break;
                    case L'r': tok.push_back(L'\r'); break;
                    case L't': tok.push_back(L'\t'); break;
                    default: tok.push_back(e); break;
                    }
                    ++i;
                    continue;
                }
                tok.push_back(s[i++]);
            }
            if (i >= n) { err = Fail(L"引号没有闭合"); return false; }
            ++i;
            toks.push_back(std::move(tok));
            continue;
        }
        size_t start = i;
        while (i < n && s[i] != L' ' && s[i] != L'\t' && s[i] != L'\r' && s[i] != L'\n') ++i;
        toks.push_back(s.substr(start, i - start));
    }
    return true;
}

// Lower-case flag name, without a glued "=value".
std::wstring FlagName(const std::wstring& tok) {
    std::wstring t = tok;
    if (t.size() >= 2 && t[0] == L'-' && t[1] == L'-') {
        size_t eq = t.find(L'=');
        if (eq != std::wstring::npos) t.resize(eq);
    }
    for (wchar_t& c : t) c = (wchar_t)towlower(c);
    return t;
}

bool EqValue(const std::wstring& tok, std::wstring& value) {
    if (tok.size() < 2 || tok[0] != L'-' || tok[1] != L'-') return false;
    size_t eq = tok.find(L'=');
    if (eq == std::wstring::npos) return false;
    value = tok.substr(eq + 1);
    return true;
}

bool IsDataFlag(const std::wstring& name) {
    return name == L"--data" || name == L"--data-raw" || name == L"--data-ascii" ||
           name == L"--data-binary" || name == L"--data-urlencode" || name == L"-d";
}

} // namespace

// Chrome 的两种「复制为 cURL」自动分辨，不执行命令。
// cmd 复制件用 ^" 和行尾 ^；必须先还原 ^，引号才真正存在，后面才能按空格切词。
// bash 复制件的 $'...' 在 Tokenize 里按 ANSI-C 引号读取。
Result Parse(const std::wstring& command) {
    std::vector<std::wstring> toks;
    Result err;
    std::wstring text = JoinContinuations(command);
    if (IsCmdCopy(command)) text = UnescapeCmdCarets(text);
    if (!Tokenize(text, toks, err)) return err;
    if (toks.empty()) return Fail(L"命令为空");

    size_t i = 0;
    if (toks[i] == L"$") ++i;
    if (i < toks.size() && IsCurlProgram(toks[i])) ++i;
    if (i >= toks.size()) return Fail(L"命令为空");

    Result r;
    bool sawData = false;

    auto nextValue = [&](std::wstring& dest, const wchar_t* missing) -> bool {
        if (i >= toks.size()) {
            err = Fail(missing);
            return false;
        }
        dest = toks[i++];
        return true;
    };

    while (i < toks.size()) {
        std::wstring tok = toks[i++];
        std::wstring inlineValue;
        bool hasInline = false;
        // -XPOST, -HAccept: a, -d{...}
        if (tok.size() > 2 && tok[0] == L'-' && tok[1] != L'-') {
            wchar_t f = (wchar_t)towlower(tok[1]);
            if (wcschr(L"xhdaeb", f)) {
                inlineValue = tok.substr(2);
                hasInline = true;
                tok = std::wstring(L"-") + f;
            }
        }

        const std::wstring name = FlagName(tok);
        std::wstring eq;
        const bool hasEq = EqValue(tok, eq);

        auto valueOf = [&](std::wstring& v, const wchar_t* missing) -> bool {
            if (hasInline) { v = std::move(inlineValue); return true; }
            if (hasEq) { v = eq; return true; }
            return nextValue(v, missing);
        };

        if (name == L"-x" || name == L"--request") {
            std::wstring v;
            if (!valueOf(v, L"-X 缺少方法")) return err;
            r.method = Upper(strutil::Trim(v));
            continue;
        }
        if (name == L"-h" || name == L"--header") {
            std::wstring v;
            if (!valueOf(v, L"-H 缺少请求头")) return err;
            v = strutil::Trim(v);
            if (!v.empty()) r.headers.push_back(std::move(v));
            continue;
        }
        if (IsDataFlag(name)) {
            std::wstring v;
            if (!valueOf(v, L"请求体参数缺少内容")) return err;
            if (!v.empty() && v[0] == L'@') return Fail(L"不支持从文件读取请求体");
            if (!sawData) r.body = std::move(v);
            else { r.body += L"&"; r.body += v; }
            sawData = true;
            continue;
        }
        if (name == L"-a" || name == L"--user-agent") {
            std::wstring v;
            if (!valueOf(v, L"-A 缺少 User-Agent")) return err;
            r.headers.push_back(L"User-Agent: " + v);
            continue;
        }
        if (name == L"-e" || name == L"--referer" || name == L"--referrer") {
            std::wstring v;
            if (!valueOf(v, L"-e 缺少 Referer")) return err;
            r.headers.push_back(L"Referer: " + v);
            continue;
        }
        if (name == L"-b" || name == L"--cookie") {
            std::wstring v;
            if (!valueOf(v, L"-b 缺少 Cookie")) return err;
            r.headers.push_back(L"Cookie: " + v);
            continue;
        }
        if (name == L"--url") {
            std::wstring v;
            if (!valueOf(v, L"--url 缺少地址")) return err;
            r.url = std::move(v);
            continue;
        }
        if (!tok.empty() && tok[0] == L'-') continue;
        if (r.url.empty()) {
            r.url = std::move(tok);
            continue;
        }
        return Fail(L"无法识别的参数");
    }

    if (r.url.empty()) return Fail(L"未找到 URL");
    if (r.method.empty()) r.method = sawData ? L"POST" : L"GET";
    r.ok = true;
    return r;
}

} // namespace curlimport
