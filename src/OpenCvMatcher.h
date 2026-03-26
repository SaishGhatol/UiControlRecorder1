#pragma once
#include <string>
#include <windows.h>

class OpenCvMatcher {
public:
    // Searches the window for the template image and, on success, writes the
    // screen-space TOP-LEFT corner of the best match to outTopLeft.
    // Returns false when USE_OPENCV_FALLBACK is not defined, or no match found.
    bool FindOnWindow(HWND hwnd,
                      const std::wstring& templatePath,
                      POINT& outTopLeft,
                      double threshold = 0.85) const;
};
