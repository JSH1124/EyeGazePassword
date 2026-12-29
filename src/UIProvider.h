// ============================================================================
//  UIProvider.h —— 界面反馈抽象
// ----------------------------------------------------------------------------
//  数据抽象：窗口句柄、菜单句柄、九宫格矩形布局、进度条参数全部 private。
//  行为抽象：外部只交一份"视图模型" UIState（全是高层语义：当前瞄准哪格、
//            进度多少、掩码是什么），根本不接触 cv::Rect / HWND / 像素坐标。
//
//  这样一来，想换成 Qt 或 ImGui 重写界面（扩展项 E6），只要另写一个
//  UIProvider2 实现同样的 render/pollAction，App 主循环不用改。
// ============================================================================
#pragma once

#include <string>
#include <opencv2/core.hpp>
#include "GazeTypes.h"

// 界面动作：把"键盘/菜单事件"翻译成高层业务动作，
// 让 App 不必认识 ESC / 'M' / 'R' / 菜单命令码这些细节
enum class UIAction
{
    NONE,
    QUIT,          // ESC / Q / 文件→退出
    TOGGLE_MODE,   // M / 模式→切换
    RESET_PIN,     // R / 模式→重置密码
    CALIBRATE,     // C：开始或取消九点标定
    ABOUT
};

// 一次界面事件：动作 + 可选的数字键（1~9）
// 数字键走"与眼控完全相同的入口"，便于对照测试（指导书 4.3 第 6 条）
struct UIEvent
{
    UIAction action = UIAction::NONE;
    int      digit  = 0;    // 0 = 无数字键；1~9 = 键盘直输
};

// 视图模型：界面渲染所需的全部高层信息（不含任何底层坐标）
struct UIState
{
    bool        passwordMode  = false;
    GazeZone    aimingZone    = GazeZone::NONE;   // 当前注视格（画高亮）
    double      holdProgress  = 0.0;              // 0~1，画进度条
    GazeZone    confirmedZone = GazeZone::NONE;   // 刚确认的格（闪一下）
    std::string pinMask;                          // "**_" 只显示长度
    std::string statusLine;                       // 模式 + 校验结果
    std::string debugLine;                        // gaze=(x,y) cell=(r,c)

    // 九点标定（E1）时的引导信息
    bool        calibrating = false;
    GazeZone    calibTarget = GazeZone::NONE;     // 这一轮该注视哪一格
    int         calibDone   = 0;                  // 已采完几个点
    int         calibTotal  = 9;
    double      calibProgress = 0.0;

    // 取景引导：false 时在画面上画出"请把脸放进这个框"的提示。
    // 真机上加这个是因为：用户低头看屏幕时脸常被切在画面下缘，
    // 而原来只有左上角一行小红字，根本注意不到。
    bool        faceFound   = true;
};

class UIProvider
{
public:
    UIProvider() = default;
    ~UIProvider();

    UIProvider(const UIProvider&) = delete;
    UIProvider& operator=(const UIProvider&) = delete;

    // ---- 行为抽象 ----
    void open(const std::string& title);
    void render(cv::Mat& canvas, const UIState& state);
    UIEvent pollAction(int waitMs);
    void close();
    // 全屏显示：既保证窗口一定可见（全屏会强制置前并切换显示模式），
    // 也让宫格更大、演示时更好看。
    void setFullscreen(bool on);
    // 把窗口的真实位置/尺寸打到日志，用于排查"窗口看不见"的问题
    void logWindowRect(const char* tag) const;

    void setDwellProgressEnabled(bool on) { showProgress_ = on; }

private:
    void layoutGrid(const cv::Rect& area);
    void drawGrid(cv::Mat& canvas, const UIState& state);
    void drawCalibrationMarker(cv::Mat& canvas, const UIState& state);
    void drawFramingGuide(cv::Mat& canvas, const UIState& state);

    // ---- 内部数据 ----
    std::string title_;
    bool        isOpen_      = false;
    bool        showProgress_ = true;
    cv::Rect    gridArea_;
    cv::Rect    cells_[3][3];
    int         statusBarH_  = 56;   // 底部状态栏高度
    int         topStripH_   = 92;   // 顶部调试信息区高度（避免与宫格重叠）
};
