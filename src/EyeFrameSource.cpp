#include "EyeFrameSource.h"

#include <iostream>
#include <cmath>
#include <opencv2/imgproc.hpp>

EyeFrameSource::~EyeFrameSource()
{
    close();
}

bool EyeFrameSource::openCamera(int camId)
{
    close();
    camId_      = camId;
    fileSource_ = false;
    cap_.open(camId);
    if (cap_.isOpened()) {
        // 请求更高采集分辨率，增加瞳孔在原始图像中的有效像素位移。
        // 摄像头或驱动不支持时，VideoCapture 会回退到它能提供的尺寸。
        cap_.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
        cap_.set(cv::CAP_PROP_FRAME_WIDTH,  preferSize_.width);
        cap_.set(cv::CAP_PROP_FRAME_HEIGHT, preferSize_.height);
        sourceName_ = "camera " + std::to_string(camId);
    }
    return cap_.isOpened();
}

bool EyeFrameSource::openFile(const std::string& path)
{
    close();
    camId_      = -1;
    fileSource_ = true;
    cap_.open(path);
    if (cap_.isOpened()) {
        sourceName_ = "video " + path;
        const double fps = cap_.get(cv::CAP_PROP_FPS);
        framesPerSecond_ = std::isfinite(fps) && fps >= 0.1 ? fps : 30.0;
    }
    return cap_.isOpened();
}

bool EyeFrameSource::grabFrame(cv::Mat& outFrame)
{
    if (!cap_.isOpened()) return false;
    cv::Mat raw;
    cap_ >> raw;
    if (raw.empty()) return false;
    // 镜像：符合照镜子的直觉（这里做，应用层就不必关心）
    if (mirror_) cv::flip(raw, outFrame, 1);
    else        outFrame = raw;
    return true;
}

void EyeFrameSource::close()
{
    if (cap_.isOpened()) cap_.release();
    sourceName_.clear();
}

bool EyeFrameSource::isOpened() const
{
    return cap_.isOpened();
}

int EyeFrameSource::width() const
{
    return cap_.isOpened() ? static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_WIDTH))  : 0;
}

int EyeFrameSource::height() const
{
    return cap_.isOpened() ? static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_HEIGHT)) : 0;
}

std::string EyeFrameSource::describe() const
{
    if (!cap_.isOpened()) return "(not opened)";
    return sourceName_ + "  " + std::to_string(width()) + "x" + std::to_string(height());
}

std::uint64_t EyeFrameSource::playbackTimeMs(int frameIndex) const
{
    return static_cast<std::uint64_t>(frameIndex * 1000.0 / framesPerSecond_);
}

int EyeFrameSource::autoPickCamera(int maxProbe, double brightnessThreshold)
{
    for (int i = 0; i < maxProbe; ++i) {
        cv::VideoCapture probe(i);
        if (!probe.isOpened()) continue;
        cv::Mat f;
        for (int k = 0; k < 10; ++k) probe >> f;   // 丢掉前几帧再判断（曝光未收敛）
        if (f.empty()) continue;
        const cv::Scalar m = cv::mean(f);
        const double avg = (m[0] + m[1] + m[2]) / 3.0;
        std::cout << "[INFO] camera " << i << " mean=" << avg
                  << (avg > brightnessThreshold ? "  <- use" : "  (dark, skip)") << "\n";
        probe.release();
        if (avg > brightnessThreshold) return i;
    }
    std::cout << "[WARN] no bright camera found, fallback to 0\n";
    return 0;
}
