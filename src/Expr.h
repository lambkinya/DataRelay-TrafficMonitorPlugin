#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace expr {

// Fixed-offset clocks are used for tests and for TimeZone=+08:00.
// use_local_tz asks Windows for the machine zone, including DST.
struct Clock {
    int64_t unix_ms = 0;
    bool use_local_tz = true;
    int offset_min = 0; // local = UTC + offset_min; ignored when use_local_tz
};

// Empty or "local" -> machine zone. Also accepts Z, UTC, +08:00, +0800, +08.
bool ParseTimeZone(const std::wstring& tz, bool& use_local_tz, int& offset_min,
                   std::wstring& error);

bool MakeClock(const std::wstring& timeZone, Clock& clock, std::wstring& error);

// Empty spec means all day. Otherwise HH:MM-HH:MM (end exclusive). 24:00 is a valid end.
bool ValidateActiveHours(const std::wstring& spec, std::wstring& error);

// error is set only when the timezone or the window text is invalid.
// A valid window that does not contain "now" returns false with an empty error.
bool IsActiveNow(const std::wstring& activeHours, const std::wstring& timeZone,
                 std::wstring& error);
bool IsActiveAt(const std::wstring& activeHours, const Clock& clock, std::wstring& error);

// Replace {{ ... }} calls. On failure `error` explains why and `out` is unchanged.
bool ExpandWide(const std::wstring& in, const Clock& clock,
                std::wstring& out, std::wstring& error);
bool ExpandUtf8(const std::string& in, const Clock& clock,
                std::string& out, std::wstring& error);

bool ExpandRequest(const std::wstring& url,
                   const std::vector<std::wstring>& headers,
                   const std::string& bodyUtf8,
                   const Clock& clock,
                   std::wstring& outUrl,
                   std::vector<std::wstring>& outHeaders,
                   std::string& outBody,
                   std::wstring& error);

} // namespace expr
