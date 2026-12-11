#pragma once
#include <Windows.h>
#include <string>

namespace codeedit {

enum class Kind { Header, Json };

// 用 Scintilla 换掉原来的多行输入框，控件 ID 保持不变。
void Replace(HWND dlg, int id, Kind kind);

bool IsScintilla(HWND hwnd);
std::wstring GetText(HWND editor);
void SetText(HWND editor, const std::wstring& text);

// 文本变化后重新着色。在编辑对话框的 WM_NOTIFY / 延迟消息里调用。
void HandleNotify(NMHDR* hdr);
void Restyle(HWND editor);

} // namespace codeedit
