#include "UIProvider.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX   // 防止 windows.h 的 min/max 宏吃掉 std::min/std::max
#endif
#include <windows.h>
#endif

// ===========================================================================
//  Win32 菜单：给 OpenCV 窗口挂真正的菜单栏
//  OpenCV 自带窗口过程不认识菜单命令，所以子类化它：收到 WM_COMMAND 时只
//  记下命令码，真正的业务动作交给 pollAction() 在主循环里执行（同一 UI 线程）。
//  这些是 UIProvider 的实现细节，放在匿名命名空间里，外部完全看不到。
// ===========================================================================
#ifdef _WIN32
namespace {

bool    g_menuQuit = false;
int     g_menuCmd  = 0;          // 1=重置密码  2=切换模式  3=关于
WNDPROC g_origWndProc = nullptr;

enum MenuId
{
    IDM_EXIT  = 1001,
    IDM_RESET = 1002,
    IDM_MODE  = 1003,
    IDM_ABOUT = 1004
};

LRESULT CALLBACK g_menuWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_COMMAND) {
        switch (LOWORD(wParam)) {
        case IDM_EXIT:  g_menuQuit = true; break;
        case IDM_RESET: g_menuCmd  = 1;    break;
        case IDM_MODE:  g_menuCmd  = 2;    break;
        case IDM_ABOUT: g_menuCmd  = 3;    break;
        default: break;
        }
        return 0;
    }
    return CallWindowProcW(g_origWndProc, hWnd, msg, wParam, lParam);
}

void installMenu(const std::string& title)
{
    HWND hWnd = FindWindowW(NULL, std::wstring(title.begin(), title.end()).c_str());
    if (!hWnd) return;

    HMENU hBar  = CreateMenu();
    HMENU hFile = CreatePopupMenu();
    HMENU hMode = CreatePopupMenu();
    HMENU hHelp = CreatePopupMenu();

    AppendMenuW(hFile, MF_STRING, IDM_EXIT,  L"退出(&X)\tAlt+F4");
    AppendMenuW(hMode, MF_STRING, IDM_MODE,  L"切换 视线/密码 模式(&M)");
    AppendMenuW(hMode, MF_STRING, IDM_RESET, L"重置密码(&R)");
    AppendMenuW(hHelp, MF_STRING, IDM_ABOUT, L"关于(&A)...");

    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hFile), L"文件(&F)");
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hMode), L"模式(&M)");
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hHelp), L"帮助(&H)");

    SetMenu(hWnd, hBar);
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_menuWndProc)));
    DrawMenuBar(hWnd);
}

} // anonymous namespace
#endif // _WIN32

// ===========================================================================

UIProvider::~UIProvider()
{
    close();
}

void UIProvider::open(const std::string& title)
{
    if (isOpen_) return;
    title_ = title;

    // 用 WINDOW_NORMAL 而不是 AUTOSIZE：
    // AUTOSIZE 会把窗口死死钉在 640x480，演示时字太小；
    // NORMAL 允许放大显示，图像会被拉伸到窗口大小。
    cv::namedWindow(title_, cv::WINDOW_NORMAL);
    cv::resizeWindow(title_, 1200, 900);

#ifdef _WIN32
    installMenu(title_);
    // 挪到左上角固定位置，避免被 IDE / 浏览器盖住后找不到
    cv::moveWindow(title_, 40, 40);
#endif
    isOpen_ = true;
}

void UIProvider::setFullscreen(bool on)
{
    if (!isOpen_) return;
    cv::setWindowProperty(title_, cv::WND_PROP_FULLSCREEN,
                          on ? cv::WINDOW_FULLSCREEN : cv::WINDOW_NORMAL);
}

void UIProvider::logWindowRect(const char* tag) const
{
#ifdef _WIN32
    const std::wstring wt(title_.begin(), title_.end());
    HWND h = FindWindowW(NULL, wt.c_str());
    if (!h) {
        std::cout << "[WINDOW] " << tag << ": FindWindow FAILED (title='" << title_ << "')\n" << std::flush;
        return;
    }
    RECT r{};
    GetWindowRect(h, &r);
    std::cout << "[WINDOW] " << tag << ": visible=" << (IsWindowVisible(h) ? 1 : 0)
              << " rect=(" << r.left << "," << r.top << ")-(" << r.right << "," << r.bottom << ")"
              << "  " << (r.right - r.left) << "x" << (r.bottom - r.top)
              << "  iconified=" << (IsIconic(h) ? 1 : 0) << "\n" << std::flush;
#else
    (void)tag;
#endif
}

void UIProvider::close()
{
    if (!isOpen_) return;
    cv::destroyWindow(title_);
    isOpen_ = false;
}

void UIProvider::layoutGrid(const cv::Rect& area)
{
    gridArea_ = area;
    const int w = area.width / 3;
    const int h = area.height / 3;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            cells_[r][c] = cv::Rect(area.x + c * w, area.y + r * h, w, h);
}

void UIProvider::drawGrid(cv::Mat& canvas, const UIState& state)
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const GazeZone z = static_cast<GazeZone>(r * 3 + c);
            const bool hot    = (state.aimingZone    == z);
            const bool justConfirmed = (state.confirmedZone == z);

            const cv::Rect cr = cells_[r][c];

            // 半透明底色：人脸与检测框仍能透出来
            cv::Mat roi = canvas(cr);
            cv::Mat layer(roi.size(), CV_8UC3,
                          hot ? cv::Scalar(0, 150, 0) : cv::Scalar(50, 50, 50));
            cv::addWeighted(layer, hot ? 0.55 : 0.40, roi, hot ? 0.45 : 0.60, 0, roi);
            cv::rectangle(canvas, cr,
                          justConfirmed ? cv::Scalar(0, 255, 255)
                                        : (hot ? cv::Scalar(0, 220, 0) : cv::Scalar(90, 90, 90)),
                          justConfirmed ? 3 : 2);

            // 停留进度条
            if (hot && showProgress_) {
                const double p = std::max(0.0, std::min(1.0, state.holdProgress));
                cv::rectangle(canvas,
                              cv::Rect(cr.x + 2, cr.y + 2,
                                       static_cast<int>((cr.width - 4) * p), 6),
                              cv::Scalar(0, 255, 255), cv::FILLED);
            }

            // 数字标签
            int baseline = 0;
            const cv::Size ts = cv::getTextSize(zoneText(z), cv::FONT_HERSHEY_SIMPLEX,
                                                1.6, 3, &baseline);
            const cv::Point org(cr.x + (cr.width - ts.width) / 2,
                                cr.y + (cr.height + ts.height) / 2);
            cv::putText(canvas, zoneText(z), org, cv::FONT_HERSHEY_SIMPLEX, 1.6,
                        hot ? cv::Scalar(0, 255, 0) : cv::Scalar(230, 230, 230),
                        3, cv::LINE_AA);
        }
    }
}

void UIProvider::drawCalibrationMarker(cv::Mat& canvas, const UIState& state)
{
    if (!isZone(state.calibTarget)) return;
    const int idx = zoneIndex(state.calibTarget);
    const cv::Rect cr = cells_[idx / 3][idx % 3];
    const cv::Point ctr(cr.x + cr.width / 2, cr.y + cr.height / 2);

    // 明显的黄色光点 —— 用户只要盯着它看
    cv::circle(canvas, ctr, 24, cv::Scalar(0, 255, 255), cv::FILLED);
    cv::circle(canvas, ctr, 32, cv::Scalar(255, 255, 255), 2);

    char buf[96];
    std::snprintf(buf, sizeof(buf), "CALIBRATE %d/%d  --  hold gaze on the dot  (%d%%)",
                  state.calibDone + 1, state.calibTotal, static_cast<int>(state.calibProgress * 100));
    cv::putText(canvas, buf, cv::Point(10, 20), cv::FONT_HERSHEY_SIMPLEX, 0.55,
                cv::Scalar(0, 255, 255), 2);
}

// 取景引导：没检到人脸时，把画面压暗并给出大号提示。
// 注意：宫格仍然照常画（用户抱怨过"没检到脸时界面空空的看不到格子"），
// 只是压暗 + 提示，让人一眼看出当前没在跟踪。
void UIProvider::drawFramingGuide(cv::Mat& canvas, const UIState& state)
{
    if (state.faceFound || canvas.empty()) return;

    // 压暗但不遮住宫格
    cv::Mat dim(canvas.size(), canvas.type(), cv::Scalar(0, 0, 0));
    cv::addWeighted(canvas, 0.70, dim, 0.30, 0, canvas);

    const char* msg = "NO FACE -- sit up, add light, keep your whole face in the picture";
    int baseline = 0;
    const double scale = 0.52;
    const cv::Size ts = cv::getTextSize(msg, cv::FONT_HERSHEY_SIMPLEX, scale, 2, &baseline);
    cv::Point org((canvas.cols - ts.width) / 2, 34);
    if (org.x < 6) org.x = 6;
    cv::putText(canvas, msg, org, cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(0, 0, 0), 5);
    cv::putText(canvas, msg, org, cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(0, 165, 255), 2);
    const cv::Rect guide(canvas.cols / 5, canvas.rows / 7,
                         canvas.cols * 3 / 5, canvas.rows * 5 / 7);
    cv::rectangle(canvas, guide, cv::Scalar(0, 165, 255), 2, cv::LINE_AA);
    cv::putText(canvas, "include eyes and chin inside this frame",
                cv::Point(guide.x + 10, guide.y + guide.height - 12),
                cv::FONT_HERSHEY_SIMPLEX, 0.52, cv::Scalar(0, 165, 255), 2);
}

void UIProvider::render(cv::Mat& canvas, const UIState& state)
{
    if (canvas.empty()) return;

    // 版式：顶部调试信息区 | 中部九宫格 | 底部状态栏
    // （原 demo 把宫格直接压在画面正中，会盖住调试文字和人脸框，这里分开）
    const int availH = canvas.rows - statusBarH_ - topStripH_;
    const int gridWidth = std::min(canvas.cols * 78 / 100, availH * 165 / 100);
    const int gridHeight = availH * 85 / 100;
    layoutGrid(cv::Rect((canvas.cols - gridWidth) / 2,
                       topStripH_ + (availH - gridHeight) / 2, gridWidth, gridHeight));

    // 宫格永远画出来（用户反馈"没检到脸时看不到格子"）；没人脸时压暗并提示
    drawGrid(canvas, state);
    drawFramingGuide(canvas, state);

    if (state.calibrating) {
        // 标定期间压暗整体，突出目标光点
        cv::Mat dim(canvas.size(), canvas.type(), cv::Scalar(0, 0, 0));
        cv::addWeighted(canvas, 0.65, dim, 0.35, 0, canvas);
        drawCalibrationMarker(canvas, state);
    }

    // 调试行：视线数值 + 目标格（画在顶部信息区，不压宫格）
    if (!state.debugLine.empty()) {
        int baseline = 0;
        const int textWidth = cv::getTextSize(state.debugLine, cv::FONT_HERSHEY_SIMPLEX,
                                              0.5, 1, &baseline).width;
        const double textScale = 0.5 * std::clamp((canvas.cols - 20.0) / textWidth, 0.1, 1.0);
        cv::putText(canvas, state.debugLine, cv::Point(10, 84),
                    cv::FONT_HERSHEY_SIMPLEX, textScale, cv::Scalar(255, 255, 0), 1);
    }

    // 底部状态栏
    cv::putText(canvas, state.statusLine, cv::Point(10, canvas.rows - 38),
                cv::FONT_HERSHEY_SIMPLEX, 0.55, cv::Scalar(255, 255, 255), 2);
    cv::putText(canvas, "PIN: " + state.pinMask, cv::Point(10, canvas.rows - 10),
                cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(0, 255, 255), 2);

    // ===== 最后一步：真正把画面送到窗口 =====
    // 这一行曾经被漏掉，导致窗口一直是纯灰色、什么都看不到，
    // 而程序其他部分（检测、判定、日志）全都正常 —— 极难发现。
    // 渲染与显示都归 UIProvider 管，所以 imshow 必须放在这里，且只放这里。
    if (isOpen_) {
        cv::imshow(title_, canvas);
    }
}

UIEvent UIProvider::pollAction(int waitMs)
{
    UIEvent ev;
    const int key = cv::waitKey(waitMs);

#ifdef _WIN32
    if (g_menuQuit)    { g_menuQuit = false; ev.action = UIAction::QUIT;        return ev; }
    if (g_menuCmd == 1) { g_menuCmd = 0;     ev.action = UIAction::RESET_PIN;   return ev; }
    if (g_menuCmd == 2) { g_menuCmd = 0;     ev.action = UIAction::TOGGLE_MODE; return ev; }
    if (g_menuCmd == 3) { g_menuCmd = 0;     ev.action = UIAction::ABOUT;       return ev; }
#endif

    if (key == 27 || key == 'q' || key == 'Q') { ev.action = UIAction::QUIT;        return ev; }
    if (key == 'm' || key == 'M')              { ev.action = UIAction::TOGGLE_MODE; return ev; }
    if (key == 'r' || key == 'R')              { ev.action = UIAction::RESET_PIN;   return ev; }
    if (key == 'c' || key == 'C')              { ev.action = UIAction::CALIBRATE;   return ev; }
    // 键盘数字路：与眼控同一入口，便于对照测试（指导书 4.3 第 6 条）
    if (key >= '1' && key <= '9')              { ev.digit = key - '0';              return ev; }
    return ev;
}
