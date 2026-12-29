// ============================================================================
//  EyeFrameSource.h —— 图像源抽象
// ----------------------------------------------------------------------------
//  数据抽象：底层 cv::VideoCapture 句柄、相机编号、分辨率全部 private；
//            外部**拿不到** cap，也就无法绕过本类去操作摄像头。
//  行为抽象：调用者只知道"打开 / 拿一帧 / 关闭"，不知道里面是 USB 相机、
//            笔记本内置相机，还是离线的 test.avi 视频文件。
//
//  可替换性：因为 openFile() 与 openCamera() 走同一套 grabFrame() 接口，
//            App 主循环对"摄像头还是视频"完全无感知 —— 这正好用于无摄像头
//            时的自动化测试（对应老师 docx 第七节"可替换性"）。
//
//  额外做对的一件事：把镜像翻转（cv::flip）收进来。原先 demo 在 main 里翻，
//  那是"底层细节漏到了应用层"，现在只输出"已经处理好、可直接显示"的帧。
// ============================================================================
#pragma once

#include <string>
#include <cstdint>
#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>

class EyeFrameSource
{
public:
    EyeFrameSource() = default;
    ~EyeFrameSource();

    // 禁止拷贝：内部持有独占的相机句柄，复制会产生两个所有者
    EyeFrameSource(const EyeFrameSource&) = delete;
    EyeFrameSource& operator=(const EyeFrameSource&) = delete;

    // ---- 行为抽象 ----
    bool openCamera(int camId = 0);
    bool openFile(const std::string& path);
    bool grabFrame(cv::Mat& outFrame);   // 输出镜像后的 BGR 帧
    void close();

    // ---- 状态查询（不含任何底层句柄）----
    bool isOpened() const;
    bool isFileSource() const { return fileSource_; }
    int  width() const;
    int  height() const;
    std::string describe() const;
    std::uint64_t playbackTimeMs(int frameIndex) const;

    void setMirror(bool on) { mirror_ = on; }

    // 不加参数时，逐个试摄像头，挑第一个"画面不黑"的
    // （笔记本 0 号常是红外/虚拟摄像头，取到的帧接近全黑）
    static int autoPickCamera(int maxProbe = 4, double brightnessThreshold = 30.0);

private:
    // ---- 内部数据，外部不可见 ----
    cv::VideoCapture cap_;
    int         camId_      = -1;
    bool        fileSource_ = false;
    bool        mirror_     = true;
    double      framesPerSecond_ = 30.0;
    cv::Size    preferSize_{ 1280, 720 };
    std::string sourceName_;
};
