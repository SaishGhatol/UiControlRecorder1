#include "OpenCvMatcher.h"
#include "WinHelpers.h"

#ifdef USE_OPENCV_FALLBACK
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <vector>

namespace {

    bool CaptureWindowToBgr(HWND hwnd, cv::Mat& out) {
        if (!IsWindow(hwnd)) return false;
        RECT wr{};
        if (!GetWindowRect(hwnd, &wr)) return false;
        const int width  = wr.right  - wr.left;
        const int height = wr.bottom - wr.top;
        if (width <= 0 || height <= 0) return false;

        HDC screen = GetDC(nullptr);
        if (!screen) return false;
        HDC    memdc = CreateCompatibleDC(screen);
        HBITMAP bmp  = CreateCompatibleBitmap(screen, width, height);
        if (!memdc || !bmp) {
            if (memdc) DeleteDC(memdc);
            ReleaseDC(nullptr, screen);
            return false;
        }
        HGDIOBJ oldBmp = SelectObject(memdc, bmp);
        BOOL captured = FALSE;
        if (PrintWindow(hwnd, memdc, PW_RENDERFULLCONTENT))  captured = TRUE;
        else if (PrintWindow(hwnd, memdc, 0))                 captured = TRUE;
        else if (BitBlt(memdc, 0, 0, width, height,
                        screen, wr.left, wr.top, SRCCOPY | CAPTUREBLT)) captured = TRUE;

        if (captured) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth       = width;
            bi.bmiHeader.biHeight      = -height;
            bi.bmiHeader.biPlanes      = 1;
            bi.bmiHeader.biBitCount    = 24;
            bi.bmiHeader.biCompression = BI_RGB;
            cv::Mat img(height, width, CV_8UC3);
            if (!GetDIBits(memdc, bmp, 0, height, img.data, &bi, DIB_RGB_COLORS))
                captured = FALSE;
            else
                out = img;
        }
        SelectObject(memdc, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memdc);
        ReleaseDC(nullptr, screen);
        return captured && !out.empty();
    }

    cv::Mat LoadTemplateImage(const std::wstring& path) {
        if (path.empty()) return {};
        FILE* fp = nullptr;
        _wfopen_s(&fp, path.c_str(), L"rb");
        if (!fp) return {};
        fseek(fp, 0, SEEK_END);
        const long sz = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (sz <= 0) { fclose(fp); return {}; }
        std::vector<uchar> buf(static_cast<size_t>(sz));
        if (fread(buf.data(), 1, buf.size(), fp) != buf.size()) { fclose(fp); return {}; }
        fclose(fp);
        return cv::imdecode(buf, cv::IMREAD_COLOR);
    }

    bool MatchSingleScale(const cv::Mat& src, const cv::Mat& templ,
                           double threshold,
                           cv::Point& bestLoc, double& bestScore) {
        if (src.empty() || templ.empty()) return false;
        if (templ.cols > src.cols || templ.rows > src.rows) return false;

        cv::Mat srcGray, templGray;
        cv::cvtColor(src, srcGray, cv::COLOR_BGR2GRAY);
        cv::cvtColor(templ, templGray, cv::COLOR_BGR2GRAY);

        cv::Mat result;
        cv::matchTemplate(srcGray, templGray, result, cv::TM_CCOEFF_NORMED);
        double minVal = 0.0, maxVal = 0.0;
        cv::Point minLoc, maxLoc;
        cv::minMaxLoc(result, &minVal, &maxVal, &minLoc, &maxLoc);
        bestLoc   = maxLoc;
        bestScore = maxVal;
        return maxVal >= threshold;
    }

} // namespace
#endif // USE_OPENCV_FALLBACK

bool OpenCvMatcher::FindOnWindow(HWND hwnd,
                                  const std::wstring& templatePath,
                                  POINT& outTopLeft,
                                  double threshold) const {
#ifdef USE_OPENCV_FALLBACK
    if (!IsWindow(hwnd) || templatePath.empty()) return false;

    cv::Mat windowImg;
    if (!CaptureWindowToBgr(hwnd, windowImg) || windowImg.empty()) return false;

    const cv::Mat templOriginal = LoadTemplateImage(templatePath);
    if (templOriginal.empty()) return false;

    const double scales[] = { 1.00, 0.98, 1.02, 0.95, 1.05, 0.92, 1.08, 0.90, 1.10, 0.85, 1.15 };
    double    bestScore = -1.0;
    cv::Point bestLoc{};
    bool      matched   = false;

    for (int pass = 0; pass < 3 && !matched; ++pass) {
        if (pass > 0) {
            SleepMs(120);
            if (!CaptureWindowToBgr(hwnd, windowImg) || windowImg.empty()) break;
        }
        for (double scale : scales) {
            cv::Mat templ;
            if (scale == 1.00) {
                templ = templOriginal;
            } else {
                const int sw = static_cast<int>(templOriginal.cols * scale);
                const int sh = static_cast<int>(templOriginal.rows * scale);
                if (sw < 8 || sh < 8) continue;
                cv::resize(templOriginal, templ, cv::Size(sw, sh), 0, 0, cv::INTER_LINEAR);
            }
            if (templ.cols > windowImg.cols || templ.rows > windowImg.rows) continue;
            cv::Point loc{};
            double    score = -1.0;
            const bool hit  = MatchSingleScale(windowImg, templ, threshold, loc, score);
            if (score > bestScore) {
                bestScore = score;
                bestLoc = loc;
            }
            if (hit) {
                matched = true;
                break;
            }
        }
    }

    if (!matched) return false;

    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    outTopLeft.x = wr.left + bestLoc.x;
    outTopLeft.y = wr.top  + bestLoc.y;
    return true;
#else
    (void)hwnd; (void)templatePath; (void)outTopLeft; (void)threshold;
    return false;
#endif
}
