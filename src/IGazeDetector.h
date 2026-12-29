// ============================================================================
//  IGazeDetector.h —— 检测器的纯抽象接口（老师 docx 第八节"接口级抽象"）
// ----------------------------------------------------------------------------
//  App 只持有 IGazeDetector*，完全不认识 EyeDetector 这个具体类。
//  带来的实际好处（写进报告）：
//    1) 单元测试可以写一个 FakeDetector，直接返回固定注视点，不用开摄像头；
//    2) 以后换成 dlib / MediaPipe / 商用眼动仪版本，App 一行不改；
//    3) 编译期解耦：业务层不 #include 任何算法实现。
// ============================================================================
#pragma once

#include <string>
#include <opencv2/core.hpp>
#include "GazeTypes.h"

class IGazeDetector
{
public:
    virtual ~IGazeDetector() = default;

    // 加载检测所需的模型/级联文件
    virtual bool load(const std::string& cascadeDir) = 0;

    // 核心行为：输入一帧，输出【是否检测成功 + 归一化注视点】
    // 注意签名里只有帧和 GazePoint —— 不吐轮廓、不吐阈值、不吐 ROI
    virtual bool detectGaze(const cv::Mat& frame, GazePoint& outPoint) = 0;

    // 把检测器"自己"的中间结果画到画布上。
    // 为什么画图也放在检测器里？因为只有它知道人脸框/眼框/瞳孔坐标；
    // 如果把这些坐标吐给 UI，就等于把原始数据泄露出去、打破抽象。
    // 让检测器自绘，是"数据抽象不破"与"验收要求画框"之间的正解。
    virtual void paintTrace(cv::Mat& canvas) const = 0;

    // 一行调试文字（如 eyes=2 pupil=2），同样不泄露坐标
    virtual std::string statusText() const = 0;

    // 当前帧有没有看到人脸（高层布尔语义，不涉及框坐标）。
    // UI 用它决定要不要显示"请把脸放进框里"的取景引导。
    virtual bool faceVisible() const { return true; }

    // 是否启用"自动量程"（把历史极值拉伸到 ±1 的简化标定）。
    // 为什么这条要放进接口：九点标定必须在【稳定的归一化基准】上采集，
    // 否则量程在标定过程中持续变化，同一个眼位会算出不同数值，标定必然失败
    // （真机上就是这么失败的：gaze 在 0.46 / 0.56 / -0.18 之间乱跳）。
    // 默认空实现，不需要这功能的实现类可以不管。
    virtual void setAutoRange(bool /*on*/) {}
    virtual void setLegacyCalibration(bool /*on*/) {}
};
