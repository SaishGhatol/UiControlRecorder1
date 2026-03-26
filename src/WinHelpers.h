#pragma once
#ifndef _HAS_STD_BYTE
#define _HAS_STD_BYTE 0
#endif
#include <windows.h>
#include <string>
#include <vector>

std::wstring GetWindowTextString(HWND hwnd);
std::wstring GetClassNameString(HWND hwnd);
std::wstring GetProcessName(HWND hwnd);

RECT  ToWindowRelativeRect(HWND hwnd, const RECT& screenRect);
RECT  NormalizeRect(const RECT& rc);
POINT RectCenter(const RECT& rc);

bool BringWindowToFront(HWND hwnd);
void SleepMs(DWORD ms);

bool  IsPointInsideRect(const RECT& rc, POINT pt);
bool  IsWindowOrDescendant(HWND root, HWND candidate);
bool  IsTopLevelWindowAtPoint(HWND expectedRoot, POINT pt);
bool  WaitForStableRect(HWND hwnd, const RECT& expectedRect, DWORD stableMs, int tolerancePx);

std::wstring GetExeDirectory();
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);

std::wstring Escape(const std::wstring& s);
std::wstring Unescape(const std::wstring& s);
std::vector<std::wstring> Split(const std::wstring& s, wchar_t delim);
std::wstring Trim(const std::wstring& s);

bool CreateDirectoryRecursive(const std::wstring& path);
std::wstring MakeSafePathComponent(const std::wstring& s);

std::string  WstrToUtf8(const std::wstring& ws);
std::wstring Utf8ToWstr(const std::string& s);

std::wstring GetTimestampString();
std::wstring DoubleToWstr(double v);

bool SaveRectAsBmp(const std::wstring& path, const RECT& screenRect,
                   HWND hwndHint = nullptr);
