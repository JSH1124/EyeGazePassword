// ============================================================================
//  App.h —— 应用主逻辑（尽量"薄"）
// ----------------------------------------------------------------------------
//  老师 docx 第五节的要求：主循环只调用高层接口，不碰底层算法细节。
//  这个类里**不会出现** cvtColor / threshold / moments / cv::Rect 之一 ——
//  它只负责"编排"：
//      EyeFrameSource → IGazeDetector → GazeMapper → GazeStateTracker
//                                              ↘ EyePassword
//                                              ↘ UIProvider
//  状态机、计时、防抖、分区边界、密码存储全在各自类里，App 一概不知。
// ============================================================================
#pragma once

#include <memory>
#include <string>

#include "EyeFrameSource.h"
#include "GazeMapper.h"
#include "GazeStateTracker.h"
#include "EyePassword.h"
#include "IGazeDetector.h"
#include "UIProvider.h"

class App
{
public:
    App();
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int run(int argc, char** argv);

private:
    struct Options
    {
        int         camera   = -1;          // -1 = 自动挑选
        std::string videoPath;              // 非空 = 用视频文件（测试/无摄像头）
        std::string password = "1234";      // 演示密码（指导书指定 1234）
        int         holdMs   = 600;         // 停留多久算确认选中
        // 视线灵敏度调参（真机上调出来的默认值）
        double      gain     = 1.6;         // 自动量程增益：太小够不到边缘，太大则抖
        double      smooth   = 0.30;        // EMA 新值权重：越小越平滑
        double      dead     = 0.30;        // 三段分界线
        double      idle     = 0.14;        // 正中央待机区半径
        bool        noMirror = false;
        bool        showHelp = false;
        bool        simulate = false;       // 假检测器演示/回归（不需要摄像头）
        bool        headless = false;       // 视频和模拟模式可不打开窗口
        int         maxFrames = 0;          // >0 时跑满指定帧数自动退出（自动化测试）
        bool        startPasswordMode = false;  // 启动即进入密码模式（便于演示/自动化）
        std::string dumpFramePath;          // 非空 = 每次确认选中时把画面存成图片
        int         dumpEvery = 0;          // >0 = 每隔 N 帧存一张诊断图
        bool        dumpUi    = false;      // true = 存带界面的画布，false = 存原始帧
        bool        fullscreen = false;     // --fullscreen 全屏显示

        // ---- E1 九点标定 ----
        bool        calibrate   = false;    // --calibrate 启动即进入九点标定
        int         calibSamples = 15;      // 每个点采样帧数
        std::string loadCalib;              // --load-calib  读入已有标定
        std::string saveCalib;              // --save-calib  标定完成后保存
    };

    bool        parseArgs(int argc, char** argv, Options& opt) const;
    static std::string findCascadeDir();
    void        handleConfirmedZone(GazeZone z);
    void        toggleMode();
    void        resetPin();
    void        beginCalibration();
    std::string buildStatusLine() const;

    // ---- 组合关系：App 只持有接口/抽象类的引用 ----
    EyeFrameSource                 source_;
    std::unique_ptr<IGazeDetector> detector_;   // 只认接口，不认识 EyeDetector
    GazeMapper                     mapper_;
    GazeStateTracker               tracker_;
    EyePassword                    password_;
    UIProvider                     ui_;

    bool passwordMode_ = false;
    // PIN 输满后自动清空的两个触发条件（不依赖键盘焦点，方便反复演示）：
    //   1) 视线离开满 2 秒  2) 结果已经显示了 6 秒
    // 为什么要有第 2 条：真机上用户输错后继续盯着同一格，永远不"离开"，
    // 结果卡在"PIN 已满、按什么都没反应"的死状态（日志里连刷 10 条 ignored）。
    int           idleAfterFullMs_ = 0;
    std::int64_t  fullEpochMs_     = -1;
    std::uint64_t lastNowMs_       = 0;
};
