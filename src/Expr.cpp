// 请求里的 {{ }} 时间函数，以及运行时段判断。
// 显示模板的 $( ) 不在这里，见 JsonPath.cpp。
#include "Expr.h"
#include "StringUtil.h"
#include <cmath>
#include <Windows.h>
#include <cwctype>

namespace expr {

namespace {

constexpr int64_t kFileTimeEpochMs = 11644473600000LL; // 1601-01-01 -> 1970-01-01

int64_t FileTimeToUnixMs(const FILETIME& ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000ULL) - kFileTimeEpochMs;
}

FILETIME UnixMsToFileTime(int64_t ms) {
    ULARGE_INTEGER u;
    u.QuadPart = (uint64_t)(ms + kFileTimeEpochMs) * 10000ULL;
    FILETIME ft;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    return ft;
}

int64_t NowUnixMs() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return FileTimeToUnixMs(ft);
}

struct Civil {
    int y = 1970;
    int m = 1;
    int d = 1;
    int hh = 0;
    int mm = 0;
    int ss = 0;
    int ms = 0;
};

// Howard Hinnant, public domain. Days since 1970-01-01.
int64_t DaysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

Civil CivilFromDays(int64_t z) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)yoe + (int)era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += (m <= 2);
    Civil c;
    c.y = y;
    c.m = (int)m;
    c.d = (int)d;
    return c;
}

int64_t FloorDiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    int64_t r = a % b;
    if (r < 0) --q;
    return q;
}

Civil ToCivilOffset(int64_t unixMs, int offsetMin) {
    const int64_t local = unixMs + (int64_t)offsetMin * 60 * 1000;
    const int64_t days = FloorDiv(local, 86400000LL);
    int64_t rem = local - days * 86400000LL;
    Civil c = CivilFromDays(days);
    c.hh = (int)(rem / 3600000);
    rem %= 3600000;
    c.mm = (int)(rem / 60000);
    rem %= 60000;
    c.ss = (int)(rem / 1000);
    c.ms = (int)(rem % 1000);
    return c;
}

int64_t FromCivilOffset(const Civil& c, int offsetMin) {
    const int64_t days = DaysFromCivil(c.y, c.m, c.d);
    const int64_t local = days * 86400000LL
        + ((int64_t)c.hh * 3600 + (int64_t)c.mm * 60 + c.ss) * 1000
        + c.ms;
    return local - (int64_t)offsetMin * 60 * 1000;
}

// 固定时区用上面的公历换算。本机时区交给 Windows，这样才能带上夏令时。
bool ToLocal(const Clock& clock, int64_t unixMs, SYSTEMTIME& local, std::wstring& error) {
    if (!clock.use_local_tz) {
        Civil c = ToCivilOffset(unixMs, clock.offset_min);
        local = SYSTEMTIME{};
        local.wYear = (WORD)c.y;
        local.wMonth = (WORD)c.m;
        local.wDay = (WORD)c.d;
        local.wHour = (WORD)c.hh;
        local.wMinute = (WORD)c.mm;
        local.wSecond = (WORD)c.ss;
        local.wMilliseconds = (WORD)c.ms;
        return true;
    }
    FILETIME ft = UnixMsToFileTime(unixMs);
    SYSTEMTIME utc{};
    if (!FileTimeToSystemTime(&ft, &utc)) {
        error = L"时间转换失败";
        return false;
    }
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
        error = L"时间转换失败";
        return false;
    }
    return true;
}

bool FromLocal(const Clock& clock, const SYSTEMTIME& local, int64_t& unixMs, std::wstring& error) {
    if (!clock.use_local_tz) {
        Civil c;
        c.y = local.wYear;
        c.m = local.wMonth;
        c.d = local.wDay;
        c.hh = local.wHour;
        c.mm = local.wMinute;
        c.ss = local.wSecond;
        c.ms = local.wMilliseconds;
        unixMs = FromCivilOffset(c, clock.offset_min);
        return true;
    }
    SYSTEMTIME utc{};
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc)) {
        error = L"时间转换失败";
        return false;
    }
    FILETIME ft{};
    if (!SystemTimeToFileTime(&utc, &ft)) {
        error = L"时间转换失败";
        return false;
    }
    unixMs = FileTimeToUnixMs(ft);
    return true;
}

std::wstring FormatUtcIso(int64_t unixMs) {
    FILETIME ft = UnixMsToFileTime(unixMs);
    SYSTEMTIME st{};
    if (!FileTimeToSystemTime(&ft, &st)) return L"";
    wchar_t buf[64];
    _snwprintf_s(buf, _TRUNCATE, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                 (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                 (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                 (unsigned)st.wMilliseconds);
    return buf;
}

bool ParseIntW(const std::wstring& s, int& out) {
    if (s.empty()) return false;
    int v = 0;
    for (wchar_t c : s) {
        if (c < L'0' || c > L'9') return false;
        v = v * 10 + (c - L'0');
    }
    out = v;
    return true;
}

bool ParseHM(const std::wstring& text, int& minutes, bool allow24) {
    const std::wstring s = strutil::Trim(text);
    const size_t colon = s.find(L':');
    if (colon == std::wstring::npos) return false;
    int hh = 0, mm = 0;
    if (!ParseIntW(s.substr(0, colon), hh)) return false;
    if (!ParseIntW(s.substr(colon + 1), mm)) return false;
    if (allow24 && hh == 24 && mm == 0) {
        minutes = 24 * 60;
        return true;
    }
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return false;
    minutes = hh * 60 + mm;
    return true;
}

struct Window {
    bool allDay = true;
    int startMin = 0;
    int endMin = 0;
};

bool ParseWindow(const std::wstring& spec, Window& w, std::wstring& error) {
    const std::wstring s = strutil::Trim(spec);
    if (s.empty()) {
        w.allDay = true;
        return true;
    }
    const size_t dash = s.find(L'-');
    if (dash == std::wstring::npos) {
        error = L"运行时段格式应为 08:00-18:00";
        return false;
    }
    int start = 0, end = 0;
    if (!ParseHM(s.substr(0, dash), start, false) || !ParseHM(s.substr(dash + 1), end, true)) {
        error = L"运行时段格式应为 08:00-18:00";
        return false;
    }
    if (start == end) {
        error = L"运行时段的开始和结束不能相同";
        return false;
    }
    w.allDay = false;
    w.startMin = start;
    w.endMin = end;
    return true;
}

// 结束时刻不包含在内。开始大于结束表示跨夜，例如 22:00-06:00。
bool ContainsMinute(const Window& w, int minute) {
    if (w.allDay) return true;
    if (w.startMin < w.endMin) return minute >= w.startMin && minute < w.endMin;
    return minute >= w.startMin || minute < w.endMin;
}

struct Value {
    enum Type { Time, Str, Num, Err } type = Err;
    int64_t time_ms = 0;
    double num = 0;
    std::wstring text;
};

Value OkTime(int64_t ms) {
    Value v;
    v.type = Value::Time;
    v.time_ms = ms;
    return v;
}

Value OkStr(std::wstring s) {
    Value v;
    v.type = Value::Str;
    v.text = std::move(s);
    return v;
}

Value OkNum(double n) {
    Value v;
    v.type = Value::Num;
    v.num = n;
    return v;
}

Value Fail(std::wstring e) {
    Value v;
    v.type = Value::Err;
    v.text = std::move(e);
    return v;
}

bool NearlyInt(double n, long long& out) {
    if (n != n || n > 9e15 || n < -9e15) return false; // NaN or out of range
    long long r = (long long)std::llround(n);
    double tol = 1e-6 * (std::fabs(n) > 1.0 ? std::fabs(n) : 1.0);
    if (std::fabs(n - (double)r) > tol) return false;
    out = r;
    return true;
}

class Parser {
public:
    // s_ 是引用。调用方必须传入生命周期盖过 Parse() 的字符串，不能传临时量。
    Parser(const std::wstring& s, const Clock& clock) : s_(s), clock_(clock) {}

    Value Parse() {
        Value v = ParseExpr();
        if (v.type == Value::Err) return v;
        Skip();
        if (i_ != s_.size()) return Fail(L"表达式无效");
        return v;
    }

private:
    const std::wstring& s_;
    const Clock& clock_;
    size_t i_ = 0;
    int depth_ = 0;

    void Skip() {
        while (i_ < s_.size()) {
            wchar_t c = s_[i_];
            if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n') break;
            ++i_;
        }
    }

    bool IsIdentStart(wchar_t c) const {
        return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_';
    }

    bool IsDigit(wchar_t c) const { return c >= L'0' && c <= L'9'; }

    Value ParseExpr() {
        if (++depth_ > 32) return Fail(L"表达式嵌套过深");
        Value v = ParseCallOrNumber();
        --depth_;
        return v;
    }

    Value ParseCallOrNumber() {
        Skip();
        if (i_ >= s_.size()) return Fail(L"表达式为空");
        if (IsDigit(s_[i_]) || (s_[i_] == L'-' && i_ + 1 < s_.size() && IsDigit(s_[i_ + 1]))) {
            return ParseNumber();
        }
        if (!IsIdentStart(s_[i_])) return Fail(L"表达式无效");
        size_t start = i_;
        ++i_;
        while (i_ < s_.size()) {
            wchar_t c = s_[i_];
            if (!IsIdentStart(c) && !IsDigit(c)) break;
            ++i_;
        }
        std::wstring name = s_.substr(start, i_ - start);
        Skip();
        if (i_ >= s_.size() || s_[i_] != L'(') return Fail(L"表达式无效");
        ++i_;
        std::vector<Value> args;
        Skip();
        if (i_ < s_.size() && s_[i_] == L')') {
            ++i_;
        } else {
            for (;;) {
                Value arg = ParseExpr();
                if (arg.type == Value::Err) return arg;
                args.push_back(std::move(arg));
                Skip();
                if (i_ < s_.size() && s_[i_] == L',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == L')') { ++i_; break; }
                return Fail(L"括号不配对");
            }
        }
        return Call(name, args);
    }

    Value ParseNumber() {
        Skip();
        size_t start = i_;
        if (i_ < s_.size() && s_[i_] == L'-') ++i_;
        bool any = false;
        while (i_ < s_.size() && IsDigit(s_[i_])) { any = true; ++i_; }
        if (i_ < s_.size() && s_[i_] == L'.') {
            ++i_;
            while (i_ < s_.size() && IsDigit(s_[i_])) { any = true; ++i_; }
        }
        if (!any) return Fail(L"表达式无效");
        try {
            return OkNum(std::stod(s_.substr(start, i_ - start)));
        } catch (...) {
            return Fail(L"数字无效");
        }
    }

    Value Call(const std::wstring& name, const std::vector<Value>& args) {
        auto arity = [&](size_t n) -> Value {
            if (args.size() != n) return Fail(name + L" 的参数数量不正确");
            return OkNum(0);
        };

        if (name == L"now") {
            Value a = arity(0);
            if (a.type == Value::Err) return a;
            return OkTime(clock_.unix_ms);
        }
        if (name == L"start_of_day" || name == L"end_of_day") {
            Value a = arity(0);
            if (a.type == Value::Err) return a;
            SYSTEMTIME local{};
            std::wstring err;
            if (!ToLocal(clock_, clock_.unix_ms, local, err)) return Fail(err);
            if (name == L"start_of_day") {
                local.wHour = 0;
                local.wMinute = 0;
                local.wSecond = 0;
                local.wMilliseconds = 0;
            } else {
                local.wHour = 23;
                local.wMinute = 59;
                local.wSecond = 59;
                local.wMilliseconds = 999;
            }
            int64_t ms = 0;
            if (!FromLocal(clock_, local, ms, err)) return Fail(err);
            return OkTime(ms);
        }
        // 按本地日期加减整天，不按 86400000 毫秒，避免夏令时把钟点挪走。
        if (name == L"add_days") {
            Value a = arity(2);
            if (a.type == Value::Err) return a;
            if (args[0].type != Value::Time) return Fail(L"add_days 的第一个参数需要时间");
            if (args[1].type != Value::Num) return Fail(L"add_days 的第二个参数需要整数");
            long long days = 0;
            if (!NearlyInt(args[1].num, days)) return Fail(L"add_days 的第二个参数需要整数");
            SYSTEMTIME local{};
            std::wstring err;
            if (!ToLocal(clock_, args[0].time_ms, local, err)) return Fail(err);
            int64_t serial = DaysFromCivil(local.wYear, local.wMonth, local.wDay) + days;
            Civil c = CivilFromDays(serial);
            local.wYear = (WORD)c.y;
            local.wMonth = (WORD)c.m;
            local.wDay = (WORD)c.d;
            int64_t ms = 0;
            if (!FromLocal(clock_, local, ms, err)) return Fail(err);
            return OkTime(ms);
        }
        if (name == L"utc" || name == L"unix_ms" || name == L"unix_s") {
            Value a = arity(1);
            if (a.type == Value::Err) return a;
            if (args[0].type != Value::Time) return Fail(name + L" 需要时间参数");
            if (name == L"utc") return OkStr(FormatUtcIso(args[0].time_ms));
            if (name == L"unix_ms") return OkStr(std::to_wstring(args[0].time_ms));
            return OkStr(std::to_wstring(args[0].time_ms / 1000));
        }
        return Fail(L"未知函数: " + name);
    }
};

// 函数结果如果还是时间，最外层默认格式化成 utc()。
std::wstring FormatTop(const Value& v) {
    if (v.type == Value::Str) return v.text;
    if (v.type == Value::Time) return FormatUtcIso(v.time_ms);
    if (v.type == Value::Num) {
        long long n = 0;
        if (NearlyInt(v.num, n)) return std::to_wstring(n);
        return std::to_wstring(v.num);
    }
    return L"";
}

} // namespace

bool ParseTimeZone(const std::wstring& tz, bool& use_local_tz, int& offset_min, std::wstring& error) {
    const std::wstring t = strutil::Trim(tz);
    if (t.empty() || strutil::IEquals(t, L"local")) {
        use_local_tz = true;
        offset_min = 0;
        return true;
    }
    if (strutil::IEquals(t, L"Z") || strutil::IEquals(t, L"UTC")) {
        use_local_tz = false;
        offset_min = 0;
        return true;
    }
    if (t[0] != L'+' && t[0] != L'-') {
        error = L"时区请使用 +08:00，或留空表示本机";
        return false;
    }
    const int sign = t[0] == L'+' ? 1 : -1;
    const std::wstring rest = t.substr(1);
    int hh = 0, mm = 0;
    bool ok = false;
    if (rest.size() == 5 && rest[2] == L':') {
        ok = ParseIntW(rest.substr(0, 2), hh) && ParseIntW(rest.substr(3, 2), mm);
    } else if (rest.size() == 4) {
        ok = ParseIntW(rest.substr(0, 2), hh) && ParseIntW(rest.substr(2, 2), mm);
    } else if (rest.size() == 1 || rest.size() == 2) {
        ok = ParseIntW(rest, hh);
        mm = 0;
    }
    if (!ok || hh > 14 || mm > 59) {
        error = L"时区请使用 +08:00，或留空表示本机";
        return false;
    }
    use_local_tz = false;
    offset_min = sign * (hh * 60 + mm);
    return true;
}

bool MakeClock(const std::wstring& timeZone, Clock& clock, std::wstring& error) {
    clock.unix_ms = NowUnixMs();
    return ParseTimeZone(timeZone, clock.use_local_tz, clock.offset_min, error);
}

bool ValidateActiveHours(const std::wstring& spec, std::wstring& error) {
    Window w;
    return ParseWindow(spec, w, error);
}

bool IsActiveAt(const std::wstring& activeHours, const Clock& clock, std::wstring& error) {
    Window w;
    if (!ParseWindow(activeHours, w, error)) return false;
    if (w.allDay) return true;
    SYSTEMTIME local{};
    if (!ToLocal(clock, clock.unix_ms, local, error)) return false;
    const int minute = (int)local.wHour * 60 + (int)local.wMinute;
    return ContainsMinute(w, minute);
}

bool IsActiveNow(const std::wstring& activeHours, const std::wstring& timeZone, std::wstring& error) {
    Clock clock;
    if (!MakeClock(timeZone, clock, error)) return false;
    return IsActiveAt(activeHours, clock, error);
}

bool ExpandWide(const std::wstring& in, const Clock& clock, std::wstring& out, std::wstring& error) {
    std::wstring built;
    built.reserve(in.size() + 32);
    size_t i = 0;
    while (i < in.size()) {
        size_t open = in.find(L"{{", i);
        if (open == std::wstring::npos) {
            built.append(in, i, std::wstring::npos);
            break;
        }
        built.append(in, i, open - i);
        size_t close = in.find(L"}}", open + 2);
        if (close == std::wstring::npos) {
            error = L"括号不配对";
            return false;
        }
        // 必须先落到具名变量上。Parser 保存的是 const wstring&，临时量会在 Parse() 前析构。
        const std::wstring expr = in.substr(open + 2, close - (open + 2));
        Parser p(expr, clock);
        Value v = p.Parse();
        if (v.type == Value::Err) {
            error = v.text.empty() ? L"表达式无效" : v.text;
            return false;
        }
        built += FormatTop(v);
        i = close + 2;
    }
    out = std::move(built);
    return true;
}

bool ExpandUtf8(const std::string& in, const Clock& clock, std::string& out, std::wstring& error) {
    std::wstring wideIn = strutil::Utf8ToWide(in);
    std::wstring wideOut;
    if (!ExpandWide(wideIn, clock, wideOut, error)) return false;
    out = strutil::WideToUtf8(wideOut);
    return true;
}

// 展开 URL、请求头和 Body。任一处失败时调用方不得发请求。
bool ExpandRequest(const std::wstring& url,
                   const std::vector<std::wstring>& headers,
                   const std::string& bodyUtf8,
                   const Clock& clock,
                   std::wstring& outUrl,
                   std::vector<std::wstring>& outHeaders,
                   std::string& outBody,
                   std::wstring& error) {
    if (!ExpandWide(url, clock, outUrl, error)) return false;
    outHeaders.clear();
    outHeaders.reserve(headers.size());
    for (const auto& h : headers) {
        std::wstring eh;
        if (!ExpandWide(h, clock, eh, error)) return false;
        outHeaders.push_back(std::move(eh));
    }
    return ExpandUtf8(bodyUtf8, clock, outBody, error);
}

} // namespace expr
