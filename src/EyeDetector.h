// ============================================================================
//  EyeDetector.h —— 人脸 + 人眼 + 瞳孔 + 视线估计（IGazeDetector 的 Haar 实现）
// ----------------------------------------------------------------------------
//  私有内部（隐藏实现细节）：
//    * 两个 Haar 级联分类器
//    * 二值化参数、暗像素占比上下限、模糊核、形态学核
//    * 原始眼部 ROI、瞳孔像素坐标、上一帧检测框
//    * 指数滑动平均状态、自动量程极值、丢眼保持计数
//  公开抽象行为：load / detectGaze / paintTrace / statusText
//    * detectGaze 只输出 GazePoint（归一化，不是像素）
//    * 想让外部调算法参数，只能走 setCalibParam()，不能直接改成员
// ============================================================================
#pragma once

#include <string>
#include <vector>
#include <opencv2/core.hpp>
#include <opencv2/dnn.hpp>
#include <opencv2/objdetect.hpp>
#include "IGazeDetector.h"

class EyeDetector : public IGazeDetector
{
public:
    // 算法参数包：集中暴露"可调项"，而不是把成员变量开成 public
    struct CalibParam
    {
        double darkRatioMin = 0.02;   // 暗像素占比下限（太少没瞳孔）
        double darkRatioMax = 0.60;   // 暗像素占比上限（太多=闭眼/全黑，不可信）
        int    blurKernel   = 5;      // 高斯模糊核
        double smoothAlpha  = 0.40;   // 指数滑动平均：新值权重
        int    holdFrames   = 15;     // 丢眼后保持上次视线的帧数
        double minFaceSize  = 80.0;   // 人脸最小尺寸
        bool   autoRange    = true;   // 自动量程（简化版标定）

        // 瞳孔连通域筛选（戴眼镜场景的关键参数）
        // 原来是"所有暗像素求质心"，但眼镜框是暗的且形成一圈，
        // 会把质心钉在镜框中心，视线几乎不动 —— 真机上就是这么失效的。
        int    openKernel   = 5;      // 开运算核：消掉镜框这类细线结构
        int    minPupilArea = 12;     // 连通域最小面积

        // 增益：自动量程归一化后的放大倍数。
        // 实测问题：瞳孔在眼框内的实际位移只有 ±0.1 量级，除以 0.30 的基准
        // 再乘 0.9，归一化结果只到 ±0.30，刚好卡在 0.35 死区以下，
        // 于是"永远选中 5 号格、别的格够不到"。把增益提到 1.6 后边缘格子才可达。
        double gain         = 1.6;

        // ---- 以下三项由"真实抓拍帧对照实验"定出来（详见 tests/tune_face.cpp）----
        // 原 demo 用 minNeighbors=5，在"低头看屏幕 + 逆光"场景下几乎检不出脸；
        // 实测 minNeighbors=3 时 4/4 张真实帧都能检出
        int    faceMinNeighbors = 2;
        int    eyeMinNeighbors  = 3;   // 眼睛同样放宽（原 demo 为 4）
        // 预处理：0=原始灰度  1=equalizeHist  2=CLAHE
        // 实测在逆光场景下 equalizeHist 反而降低检出率，原始灰度最好
        int    preprocess = 0;

        // ---- 级联回退链（真实数据驱动的鲁棒性改造）----
        // 实测：正常取景时 alt2 + 原始灰度 4/4 命中；
        //       但"低头看屏幕 / 逆光 / 下巴出画"时 alt2 全部漏检，
        //       而 frontalface_default + CLAHE 能 4/4 命中。
        // 所以做成两级回退：主路检不出时自动换分类器+预处理再试一次。
        bool   useFallbackCascade = true;
        bool   useFallbackClahe   = true;

        // ---- 性能（实测 640x480 跑两个级联只有约 1 fps，必须先降采样）----
        // 级联只在缩小的图上跑（粗定位），瞳孔仍在【原分辨率】图上精定位，
        // 这样速度提升 4 倍而瞳孔精度不损失。
        int    detectWidth = 480;     // 0 或 >= 原宽 表示不缩放

        // ---- 人脸框复用（检测+跟踪的轻量替代，显著提速）----
        // 主路检不出脸时，若上一次检到的框还很新（<= reuseFaceFrames 帧），
        // 直接复用那个框，跳过所有级联；这样稳定跟踪时能省掉绝大部分计算。
        int    reuseFaceFrames = 6;

        // 隔帧跳检：每 N 帧才真的跑一次人脸级联，中间帧复用上次的框。
        // 实测人脸级联占单帧耗时的大头，跳检 1/3 后帧率明显上升，
        // 而人脸的帧间位移通常很小，不影响眼睛/瞳孔的逐帧精定位。
        int    detectInterval = 3;
    };

    EyeDetector() = default;

    // ---- IGazeDetector ----
    bool load(const std::string& cascadeDir) override;
    bool detectGaze(const cv::Mat& frame, GazePoint& outPoint) override;
    void paintTrace(cv::Mat& canvas) const override;
    std::string statusText() const override;

    // ---- 高层参数配置 ----
    void setCalibParam(const CalibParam& p) { param_ = p; }
    const CalibParam& calibParam() const { return param_; }
    void setUseIris(bool enabled) { useIris_ = enabled; }
    bool usesIris() const { return !irisModel_.empty(); }

    // IGazeDetector：开关自动量程（九点标定期间必须关掉）
    void setAutoRange(bool on) override;
    void setLegacyCalibration(bool on) override { legacyCalibration_ = on; }
    bool faceVisible() const override { return trace_.faceFound; }

private:
    // 内部调试数据：只在类内流转，任何 public 接口都不会把它交出去
    struct EyeTrace
    {
        bool                     faceFound = false;
        cv::Rect                 faceBox;
        std::vector<cv::Rect>    eyeBoxes;
        std::vector<cv::Point2f> pupils;
        int                      eyeCount = 0;
    };

    // 无关键点模型时，以局部对比度定位瞳孔。
    bool findPupil(const cv::Mat& gray, const cv::Rect& eyeRoi, cv::Point2f& pupilOut,
                   double& outThresh) const;
    void resetAutoRange();
    bool measureIris(const cv::Mat& frame, const cv::Mat& gray, const cv::Rect& face,
                     cv::Point2f& gaze);
    static cv::Point2f refineIris(const cv::Mat& gray, cv::Point2f seed, float radius);

    // ---- 私有数据 ----
    cv::CascadeClassifier faceCascade_;          // 主路：frontalface_alt2
    cv::CascadeClassifier faceFallbackCascade_;  // 回退：frontalface_default
    cv::CascadeClassifier eyeCascade_;           // 戴眼镜专用眼睛分类器
    cv::CascadeClassifier eyeFallbackCascade_;   // 通用眼睛分类器（补漏用）
    cv::Ptr<cv::FaceDetectorYN> faceDnn_;
    cv::dnn::Net irisModel_;
    bool useIris_ = true;
    cv::Rect2f irisFace_;
    CalibParam  param_;
    bool        hasFallback_ = false;            // 回退分类器是否加载成功
    bool        legacyCalibration_ = false;      // v1 文件沿用采样时的动态减偏基准
    int         lastFacePath_ = 0;               // 0=主路 1=回退 2=复用缓存

    // 人脸框缓存（用于"检测+复用"提速）
    cv::Rect    lastFaceBox_;
    int         lastFaceAge_ = 1 << 20;          // 距上次成功检测的帧数
    bool        hasLastFace_ = false;

    // 平滑与丢眼保持
    cv::Point2f smoothGaze_{ 0.f, 0.f };
    std::array<cv::Point2f, 7> gazeWindow_{};
    int gazeWindowCount_ = 0;
    int gazeWindowNext_ = 0;
    int         framesLostEyes_ = 0;

    // 自动量程（简化版标定，E1 的改进对象）
    float extX_ = 0.30f;
    float extY_ = 0.30f;

    // 直流分量（中性位置）估计：见 EyeDetector.cpp 里 detectGaze 的注释。
    // 用户自然坐姿下视线本来就不在正中（笔记本偏低就整体偏下），
    // 不减掉这个偏置，顶行/左列在物理上永远够不着。
    float biasX_ = 0.f;
    float biasY_ = 0.f;
    int   validFrameIdx_ = 0;   // 有效注视帧计数，用于区分"预热期"和"稳定期"

    // 最近一帧的中间结果（自绘用）
    EyeTrace    trace_;
    std::string status_;
    bool        loaded_ = false;
};
