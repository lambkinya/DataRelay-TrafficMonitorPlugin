#pragma once
#include <string>
#include <vector>

namespace curlimport {

// Parse a pasted curl command into the fields the options dialog already edits.
// The command is not executed.
struct Result {
    bool ok = false;
    std::wstring error;
    std::wstring method; // upper-case; POST when a body is present and -X is absent
    std::wstring url;
    std::vector<std::wstring> headers; // "Key: Value"
    std::wstring body;
};

Result Parse(const std::wstring& command);

} // namespace curlimport
