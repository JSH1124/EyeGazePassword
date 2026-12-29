// ============================================================================
//  FakeDetector.h —— 假检测器（演示 / 回归测试用）
// ----------------------------------------------------------------------------
//  老师 docx 第八节原话："单元测试时可以写一个模拟检测器，直接返回固定注视点，
//  不用开摄像头。"
//
//  这个类就是那句话的落地：
//    * 完全实现 IGazeDetector 接口，不看图像内容，按脚本吐固定的注视点序列；
//    * 因为 App 只持有 IGazeDetector*，把 EyeDetector 换成 FakeDetector 时，
//      App / GazeMapper / GazeStateTracker / EyePassword **一行都不用改**；
//    * 用途：无摄像头环境下的整链路回归、夜间无法真人演示时的兜底演示。
//
//  注意：真机摄像头 + 真人演示才是课程验收口径，本模式只是辅助手段。
// ============================================================================
#pragma once

#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "IGazeDetector.h"

class FakeDetector : public IGazeDetector
{
public:
    FakeDetector()
    {
        usePasswordScript();
    }

    // 脚本 A：依次注视 1(左上) 2(上中) 3(右上) 4(中左)，正好是演示密码 1234
    // 每格停留 holdFrames 帧；之后停在正中央待机区不再产生输入
    void usePasswordScript()
    {
        script_.clear();
        script_.push_back({ -0.70, -0.70 });
        script_.push_back({  0.00, -0.70 });
        script_.push_back({  0.70, -0.70 });
        script_.push_back({ -0.70,  0.00 });
        script_.push_back({  0.00,  0.00 });   // 回待机区
        frameIndex_ = 0;
    }

    // 脚本 B：按九宫格顺序走完 9 个格心，用于自动化验证 E1 九点标定
    void useCalibrationScript()
    {
        script_.clear();
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                script_.push_back({ (c - 1) * 0.60, (r - 1) * 0.60 });
        frameIndex_ = 0;
    }

    bool load(const std::string& /*cascadeDir*/) override
    {
        loaded_ = true;
        return true;
    }

    bool detectGaze(const cv::Mat& /*frame*/, GazePoint& outPoint) override
    {
        if (!loaded_) { outPoint = GazePoint{}; return false; }

        const std::size_t idx = static_cast<std::size_t>(frameIndex_) / holdFrames_;
        if (idx >= script_.size()) {
            // 脚本走完后停在待机区（ZONE_NONE → IDLE），不再产生按键
            outPoint.x = 0.0;
            outPoint.y = 0.0;
            outPoint.valid = false;
            ++frameIndex_;
            return false;
        }

        outPoint.x     = script_[idx].x;
        outPoint.y     = script_[idx].y;
        outPoint.valid = true;
        ++frameIndex_;
        return true;
    }

    void paintTrace(cv::Mat& canvas) const override
    {
        if (canvas.empty()) return;
        cv::putText(canvas, "*** SIMULATION MODE (FakeDetector) ***",
                    cv::Point(10, canvas.rows - 70),
                    cv::FONT_HERSHEY_SIMPLEX, 0.55, cv::Scalar(0, 200, 255), 1);

        const std::size_t idx = frameIndex_ > 0
                              ? static_cast<std::size_t>(frameIndex_ - 1) / holdFrames_
                              : script_.size();
        if (idx < script_.size()) {
            const cv::Point center(canvas.cols / 2, canvas.rows / 2);
            const cv::Point tip = center + cv::Point(static_cast<int>(script_[idx].x * 80),
                                                     static_cast<int>(script_[idx].y * 80));
            cv::line(canvas, center, tip, cv::Scalar(0, 255, 0), 2);
            cv::circle(canvas, tip, 6, cv::Scalar(0, 255, 0), 2);
        }
    }

    std::string statusText() const override
    {
        return "simulated frame " + std::to_string(frameIndex_);
    }

    void setHoldFrames(int n) { holdFrames_ = (n > 0) ? n : 45; }

private:
    struct WayPoint
    {
        double x;
        double y;
    };

    std::vector<WayPoint> script_;
    int frameIndex_ = 0;
    int holdFrames_ = 45;      // 每格停留帧数：30fps 下约 1.5s，足够 600ms 判定
    bool loaded_ = false;
};
