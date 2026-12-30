#include "EyeDetector.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <opencv2/imgproc.hpp>

// ---------------------------------------------------------------------------
//  加载级联分类器
//    主路：frontalface_alt2（正常取景最准，误检最低）
//    回退：frontalface_default（对低头/逆光/下巴出画等困难帧更宽容）
// ---------------------------------------------------------------------------
bool EyeDetector::load(const std::string& cascadeDir)
{
    const bool okFace = faceCascade_.load(cascadeDir + "/haarcascade_frontalface_alt2.xml");

    // 回退分类器加载失败不算致命：只是少了鲁棒性，主路仍然可用
    hasFallback_ = faceFallbackCascade_.load(cascadeDir + "/haarcascade_frontalface_default.xml");

    bool okEye = eyeCascade_.load(cascadeDir + "/haarcascade_eye_tree_eyeglasses.xml");
    if (!okEye)   // 退而求其次：通用眼睛分类器
        okEye = eyeCascade_.load(cascadeDir + "/haarcascade_eye.xml");

    // 补漏用的第二路眼睛分类器：戴眼镜那个常在侧脸/反光时只检出一只眼，
    // 只用一只眼估计视线会明显更抖，所以再用通用分类器补一次
    eyeFallbackCascade_.load(cascadeDir + "/haarcascade_eye.xml");

    loaded_ = okFace && !eyeCascade_.empty();
    faceDnn_.release();
    const std::string faceModelPath = cascadeDir + "/../models/face_detection_yunet_2023mar.onnx";
    if (std::ifstream(faceModelPath, std::ios::binary)) {
        try {
            faceDnn_ = cv::FaceDetectorYN::create(faceModelPath, "", cv::Size(320, 320),
                                                  0.55f, 0.35f, 5000);
            if (faceDnn_) std::cout << "[INFO] YuNet face detector loaded\n" << std::flush;
        } catch (const cv::Exception& error) {
            std::cerr << "[WARN] YuNet face model unavailable: " << error.what() << '\n';
        }
    }
    irisModel_ = {};
    irisFace_ = {};
    const std::string modelPath = cascadeDir + "/../models/face_landmarker.onnx";
    if (useIris_ && std::ifstream(modelPath, std::ios::binary)) {
        try {
            irisModel_ = cv::dnn::readNetFromONNX(modelPath);
        } catch (const cv::Exception& error) {
            std::cerr << "[WARN] iris model unavailable: " << error.what() << '\n';
        }
    }
    return loaded_;
}

void EyeDetector::resetAutoRange()
{
    extX_ = 0.30f;
    extY_ = 0.30f;
    smoothGaze_ = cv::Point2f(0.f, 0.f);
    framesLostEyes_ = 0;
    biasX_ = 0.f;
    biasY_ = 0.f;
    validFrameIdx_ = 0;
    gazeWindow_ = {};
    gazeWindowCount_ = 0;
    gazeWindowNext_ = 0;
}

void EyeDetector::setAutoRange(bool on)
{
    param_.autoRange = on;
    resetAutoRange();
}

// ---------------------------------------------------------------------------
//  瞳孔定位：局部对比度、圆整度和暗度联合评分，再求加权亚像素中心。
// ---------------------------------------------------------------------------
bool EyeDetector::findPupil(const cv::Mat& gray, const cv::Rect& eyeRoi,
                            cv::Point2f& pupilOut, double& outThresh) const
{
    const cv::Rect roi = eyeRoi & cv::Rect(0, 0, gray.cols, gray.rows);
    if (roi.width < 8 || roi.height < 8) return false;

    // 排除眼框上方 20%（多为眉毛，比瞳孔还暗，会把质心带跑）
    cv::Rect inner(roi.x, roi.y + roi.height * 2 / 10, roi.width, roi.height * 8 / 10);
    inner &= cv::Rect(0, 0, gray.cols, gray.rows);
    if (inner.width < 8 || inner.height < 8) return false;

    cv::Mat eye = gray(inner).clone();
    const int k = (param_.blurKernel % 2 == 0) ? param_.blurKernel + 1 : param_.blurKernel;
    if (k >= 3) cv::GaussianBlur(eye, eye, cv::Size(k, k), 0);

    // 闭运算估计局部背景，保留比周围暗的斑块，减弱阴影和光照梯度。
    const int backgroundSize = std::max(7, (inner.width / 3) | 1);
    const cv::Mat backgroundKernel = cv::getStructuringElement(
        cv::MORPH_ELLIPSE, cv::Size(backgroundSize, backgroundSize));
    cv::Mat response, bin;
    cv::morphologyEx(eye, response, cv::MORPH_BLACKHAT, backgroundKernel);
    outThresh = cv::threshold(response, bin, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
    outThresh = std::max(6.0, outThresh);
    cv::threshold(response, bin, outThresh, 255, cv::THRESH_BINARY);

    // 开运算：去掉镜框、睫毛、反光边缘这类"细线/小点"结构，
    // 只留下瞳孔这种实心块（核比原 demo 的 3x3 大）
    const int size = std::clamp((inner.width / 24) | 1, 3, std::max(3, param_.openKernel | 1));
    const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(size, size));
    cv::morphologyEx(bin, bin, cv::MORPH_OPEN, kernel);

    const double darkRatio = cv::countNonZero(bin) / static_cast<double>(bin.rows * bin.cols);
    // 暗像素太少没瞳孔；太多说明阈值把整只眼都判暗了（闭眼/全黑），不可信
    const bool contourUsable = darkRatio >= param_.darkRatioMin && darkRatio <= param_.darkRatioMax;

    // 用局部背景差值筛选瞳孔候选，减少边缘阴影和镜框干扰。
    std::vector<std::vector<cv::Point>> contours;
    if (contourUsable) cv::findContours(bin, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    double bestScore = 0.0;
    for (const auto& contour : contours) {
        const double area = cv::contourArea(contour);
        const cv::Rect bounds = cv::boundingRect(contour);
        if (area < std::max(5.0, param_.minPupilArea * inner.area() / 1400.0) ||
            area > inner.area() * 0.32 || bounds.width < 3 || bounds.height < 3 ||
            bounds.x == 0 || bounds.y == 0 || bounds.br().x == inner.width ||
            bounds.br().y == inner.height) continue;
        const double aspect = static_cast<double>(std::min(bounds.width, bounds.height)) /
                              std::max(bounds.width, bounds.height);
        const double perimeter = cv::arcLength(contour, true);
        const double circularity = 4.0 * CV_PI * area / (perimeter * perimeter);
        if (aspect < 0.38 || circularity < 0.37) continue;

        cv::Mat mask = cv::Mat::zeros(bounds.size(), CV_8UC1);
        cv::drawContours(mask, std::vector<std::vector<cv::Point>>{contour}, 0, 255,
                         cv::FILLED, cv::LINE_8, cv::noArray(), 0, -bounds.tl());
        const double contrast = cv::mean(response(bounds), mask)[0];
        if (contrast < 8.0) continue;

        double wx = 0.0, wy = 0.0, total = 0.0;
        for (int y = 0; y < bounds.height; ++y) {
            const auto* selected = mask.ptr<unsigned char>(y);
            const auto* pixel = response.ptr<unsigned char>(y + bounds.y) + bounds.x;
            for (int x = 0; x < bounds.width; ++x) {
                if (!selected[x]) continue;
                const double w = std::max(1.0, pixel[x] - outThresh + 1.0);
                wx += w * (bounds.x + x);
                wy += w * (bounds.y + y);
                total += w;
            }
        }
        if (total <= 0.0) continue;
        const double cx = wx / total, cy = wy / total;
        const double dy = (cy / inner.height - 0.5) * 2.0;
        const double score = contrast * circularity * aspect * std::sqrt(area) / (1.0 + dy * dy);
        if (score > bestScore) {
            bestScore = score;
            pupilOut = cv::Point2f(static_cast<float>(inner.x + cx), static_cast<float>(inner.y + cy));
        }
    }
    if (bestScore > 0.0) return true;

    // 虹膜被眼睑截断时可能没有完整轮廓。以中心—周围亮度差作为补检。
    const int coreSize = std::max(3, (inner.width / 12) | 1);
    cv::Mat core, surround, dark;
    cv::GaussianBlur(eye, core, cv::Size(coreSize, coreSize), 0);
    cv::GaussianBlur(eye, surround, cv::Size(backgroundSize, backgroundSize), 0);
    cv::subtract(surround, core, dark);
    const int mx = std::max(2, dark.cols / 8), my = std::max(2, dark.rows / 7);
    const cv::Rect search(mx, my, dark.cols - 2 * mx, dark.rows - 2 * my);
    cv::Point position;
    double peak = 0.0;
    cv::minMaxLoc(dark(search), nullptr, &peak, nullptr, &position);
    if (peak < 9.0) return false;
    position += search.tl();
    const int radius = coreSize / 2;
    const cv::Rect local = cv::Rect(position.x - radius, position.y - radius,
                                   coreSize, coreSize) & search;
    cv::Mat weights;
    cv::threshold(dark(local), weights, peak * 0.55, 0, cv::THRESH_TOZERO);
    const cv::Moments moments = cv::moments(weights);
    if (moments.m00 <= 0.0) return false;
    pupilOut = cv::Point2f(static_cast<float>(inner.x + local.x + moments.m10 / moments.m00),
                          static_cast<float>(inner.y + local.y + moments.m01 / moments.m00));
    return true;
}

cv::Point2f EyeDetector::refineIris(const cv::Mat& gray, cv::Point2f seed, float radius)
{
    if (radius < 2.f) return seed;
    const int extent = static_cast<int>(std::ceil(radius * 2.5f));
    const cv::Point center(cvRound(seed.x), cvRound(seed.y));
    const cv::Rect roi(center.x - extent, center.y - extent, 2 * extent + 1, 2 * extent + 1);
    if ((roi & cv::Rect(0, 0, gray.cols, gray.rows)) != roi) return seed;

    cv::Mat eye, core, surround, response;
    gray(roi).convertTo(eye, CV_32F);
    cv::GaussianBlur(eye, core, {}, radius * 0.36f);
    cv::GaussianBlur(eye, surround, {}, radius * 0.86f);
    cv::subtract(surround, core, response);

    // 在模型初值周围做连续加权。亚像素质心随灰度变化连续移动，避免局部峰切换。
    const float spread = radius * 0.48f;
    float support = 0.f;
    cv::Point2f offset{};
    for (int y = 0; y < response.rows; ++y) {
        const auto* row = response.ptr<float>(y);
        for (int x = 0; x < response.cols; ++x) {
            const float dx = roi.x + x - seed.x, dy = roi.y + y - seed.y;
            const float prior = std::exp(-(dx * dx + dy * dy) / (2.f * spread * spread));
            const float weight = prior * std::max(0.f, row[x] - 3.f);
            support += weight;
            offset += cv::Point2f(dx * weight, dy * weight);
        }
    }
    const float regularization = 4.f * static_cast<float>(2.0 * CV_PI) * spread * spread;
    return seed + offset / (support + regularization);
}

bool EyeDetector::measureIris(const cv::Mat& frame, const cv::Mat& gray, const cv::Rect& face,
                              cv::Point2f& gaze)
{
    const cv::Rect2f current(face);
    if (irisFace_.empty() || (irisFace_ & current).area() < current.area() * 0.45f) {
        irisFace_ = current;
    } else {
        constexpr float a = 0.24f;
        irisFace_.x += a * (current.x - irisFace_.x);
        irisFace_.y += a * (current.y - irisFace_.y);
        irisFace_.width += a * (current.width - irisFace_.width);
        irisFace_.height += a * (current.height - irisFace_.height);
    }

    constexpr int inputSize = 256;
    const float side = std::max(irisFace_.width, irisFace_.height) * 1.24f;
    const float x0 = irisFace_.x + irisFace_.width * 0.5f - side * 0.5f;
    const float y0 = irisFace_.y + irisFace_.height * 0.48f - side * 0.5f;
    const float scale = side / inputSize;
    const cv::Matx23f transform(scale, 0.f, x0, 0.f, scale, y0);
    cv::Mat crop;
    cv::warpAffine(frame, crop, transform, {inputSize, inputSize},
                   cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
    irisModel_.setInput(cv::dnn::blobFromImage(crop, 1.0 / 255.0, {}, {}, true));
    std::vector<cv::Mat> outputs;
    irisModel_.forward(outputs, irisModel_.getUnconnectedOutLayersNames());
    const float* landmarks = nullptr;
    float presence = -100.f;
    for (const auto& output : outputs) {
        if (output.total() == 478 * 3) landmarks = output.ptr<float>();
        if (output.total() == 1) presence = output.ptr<float>()[0];
    }
    if (!landmarks || !std::isfinite(presence) || presence < 1.39f) return false;
    const auto point = [&](int index) {
        return cv::Point2f(x0 + scale * landmarks[3 * index], y0 + scale * landmarks[3 * index + 1]);
    };

    // 各眼分别取左右眼角、上下眼睑和虹膜圆心。眼角向量作局部坐标轴。
    constexpr std::array<std::array<int, 5>, 2> indices{{
        {{33, 133, 159, 145, 468}}, {{362, 263, 386, 374, 473}}
    }};
    gaze = {};
    int validEyes = 0;
    for (const auto& index : indices) {
        const auto left = point(index[0]), right = point(index[1]);
        const auto upper = point(index[2]), lower = point(index[3]);
        const cv::Point2f axis = right - left;
        const float width = static_cast<float>(cv::norm(axis));
        if (!std::isfinite(width) || width < 10.f || width > side * 0.25f) continue;
        const cv::Point2f u = axis / width, v(-u.y, u.x);
        const float opening = (lower - upper).dot(v);
        const cv::Point2f middle = (left + right) * 0.5f;
        const cv::Point2f iris = point(index[4]);
        const float radius = static_cast<float>(cv::norm(point(index[4] + 1) - point(index[4] + 3))) * 0.5f;
        if (!std::isfinite(upper.x) || !std::isfinite(upper.y) ||
            !std::isfinite(lower.x) || !std::isfinite(lower.y)) continue;
        const cv::Rect box = cv::boundingRect(std::vector<cv::Point2f>{left, right, upper, lower});
        trace_.eyeBoxes.push_back(box);
        ++trace_.eyeCount;
        if (opening < width * 0.11f || opening > width * 0.65f || !std::isfinite(iris.x) ||
            !std::isfinite(iris.y) || !std::isfinite(radius) ||
            radius < 1.4f || radius > width * 0.37f) continue;

        const cv::Point2f refined = refineIris(gray, iris, radius);
        const cv::Point2f delta = refined - middle;
        const float x = 2.f * delta.dot(u) / width;
        // 竖直视线的物理位移受眼睛开合高度限制。用眼睑开合归一化，
        // 避免直接除以眼宽导致上下三格的量程被压扁。
        const float verticalScale = std::max(width * 0.18f, opening * 0.72f);
        const float y = delta.dot(v) / verticalScale;
        if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 0.99f || std::abs(y) > 0.95f) continue;
        trace_.pupils.push_back(refined);
        gaze += cv::Point2f(x, y);
        ++validEyes;
    }
    if (validEyes != 2) return false;
    gaze *= 0.5f;
    return true;
}

// ---------------------------------------------------------------------------
//  核心行为：一帧 -> 归一化注视点
// ---------------------------------------------------------------------------
bool EyeDetector::detectGaze(const cv::Mat& frame, GazePoint& outPoint)
{
    outPoint = GazePoint{};
    if (!loaded_ || frame.empty()) {
        status_ = "no model";
        return false;
    }

    cv::Mat gray;
    cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);

    // 主路预处理（参数 preprocess）：实测逆光场景下不做全局均衡反而更稳
    switch (param_.preprocess) {
    case 1: {
        cv::Mat eq;
        cv::equalizeHist(gray, eq);
        gray = eq;
        break;
    }
    case 2: {
        cv::Mat cl;
        cv::Ptr<cv::CLAHE> clahe = cv::createCLAHE(2.0, cv::Size(8, 8));
        clahe->apply(gray, cl);
        gray = cl;
        break;
    }
    default:
        break;   // 0 = 原始灰度
    }

    // 每帧重置内部调试数据
    trace_ = EyeTrace{};

    // ---------- 性能：级联只在缩小图上跑（粗定位）----------
    // 瞳孔仍在原分辨率 gray 上精定位，所以精度不损失
    double scale = 1.0;
    if (param_.detectWidth > 0 && gray.cols > param_.detectWidth)
        scale = static_cast<double>(param_.detectWidth) / gray.cols;

    cv::Mat det;                                   // 检测用小图
    if (scale < 0.999) cv::resize(gray, det, cv::Size(), scale, scale, cv::INTER_AREA);
    else               det = gray;

    const int minPx = std::max(20, static_cast<int>(param_.minFaceSize * scale));
    const cv::Size minFace(minPx, minPx);

    // ---------- 任务2：人脸检测（主路 -> 缓存复用 -> 回退级联）----------
    // 顺序很关键：缓存复用排在回退之前。稳定跟踪时"上一帧的框"通常仍然有效，
    // 复用它就能跳过全部级联计算，这是帧率提升最明显的一处。
    const double invScale = (scale > 0.0) ? (1.0 / scale) : 1.0;

    cv::Rect faceFull;
    bool     haveFace = false;
    bool     freshFaceDetection = false;
    lastFacePath_ = 0;
    ++lastFaceAge_;

    std::vector<cv::Rect> faces;
    const bool canReuseBox = hasLastFace_ && (lastFaceAge_ < param_.detectInterval);

    cv::Mat dnnFaces;
    if (faceDnn_) {
        faceDnn_->setInputSize(frame.size());
        faceDnn_->detect(frame, dnnFaces);
    }

    if (dnnFaces.rows > 0) {
        int best = 0;
        for (int i = 1; i < dnnFaces.rows; ++i) {
            if (dnnFaces.at<float>(i, 2) * dnnFaces.at<float>(i, 3) >
                dnnFaces.at<float>(best, 2) * dnnFaces.at<float>(best, 3)) best = i;
        }
        const auto& row = dnnFaces.row(best);
        faceFull = cv::Rect(cvRound(row.at<float>(0)), cvRound(row.at<float>(1)),
                            cvRound(row.at<float>(2)), cvRound(row.at<float>(3))) &
                   cv::Rect(0, 0, frame.cols, frame.rows);
        haveFace = faceFull.width > 20 && faceFull.height > 20;
        lastFacePath_ = 3; // YuNet
        freshFaceDetection = haveFace;
    } else if (canReuseBox) {
        // 隔帧跳检：这一帧连级联都不跑，直接用上次的框
        faceFull = lastFaceBox_;
        haveFace = true;
        lastFacePath_ = 2;
    } else {
        faceCascade_.detectMultiScale(det, faces, 1.1, param_.faceMinNeighbors, 0, minFace);
    }

    if (!haveFace && !faces.empty()) {
        const cv::Rect fSmall = *std::max_element(faces.begin(), faces.end(),
            [](const cv::Rect& a, const cv::Rect& b) { return a.area() < b.area(); });
        faceFull = cv::Rect(static_cast<int>(fSmall.x * invScale),
                            static_cast<int>(fSmall.y * invScale),
                            static_cast<int>(fSmall.width  * invScale),
                            static_cast<int>(fSmall.height * invScale));
        haveFace = true;
        lastFacePath_ = 0;
        freshFaceDetection = true;
    } else if (!haveFace && hasLastFace_ && lastFaceAge_ <= param_.reuseFaceFrames) {
        // 复用上一帧的人脸框：跳过级联，省掉绝大部分计算
        faceFull = lastFaceBox_;
        haveFace = true;
        lastFacePath_ = 2;
    } else if (!haveFace && hasFallback_ && param_.useFallbackCascade) {
        // 回退级联：实测对"低头看屏幕 / 逆光 / 下巴出画"这类困难帧有效
        // 每 3 帧才试一次，避免"完全没人"时每帧都白跑一遍
        cv::Mat detClahe;
        const cv::Mat* fb = &det;
        if (param_.useFallbackClahe) {
            cv::Ptr<cv::CLAHE> clahe = cv::createCLAHE(2.0, cv::Size(8, 8));
            clahe->apply(det, detClahe);
            fb = &detClahe;
        }
        std::vector<cv::Rect> f2;
        faceFallbackCascade_.detectMultiScale(*fb, f2, 1.1, param_.faceMinNeighbors, 0, minFace);
        if (!f2.empty()) {
            const cv::Rect fSmall = *std::max_element(f2.begin(), f2.end(),
                [](const cv::Rect& a, const cv::Rect& b) { return a.area() < b.area(); });
            faceFull = cv::Rect(static_cast<int>(fSmall.x * invScale),
                                static_cast<int>(fSmall.y * invScale),
                                static_cast<int>(fSmall.width  * invScale),
                                static_cast<int>(fSmall.height * invScale));
            haveFace = true;
            lastFacePath_ = 1;
            freshFaceDetection = true;
        }
    }

    if (haveFace && freshFaceDetection) {
        lastFaceBox_ = faceFull;
        lastFaceAge_ = 0;
        hasLastFace_ = true;
    }

    float gx = 0.f, gy = 0.f;
    int   n  = 0;

    if (!haveFace) irisFace_ = {};
    if (haveFace && usesIris()) {
        trace_.faceFound = true;
        trace_.faceBox = faceFull;
        cv::Point2f irisGaze;
        if (measureIris(frame, gray, faceFull, irisGaze)) {
            gx = irisGaze.x * 2.f;
            gy = irisGaze.y * 2.f;
            n = 2;
        }
    } else if (haveFace) {
        trace_.faceFound = true;
        trace_.faceBox   = faceFull;

        // ---------- 任务3：人眼检测（只在上半脸找，提速 + 降误检）----------
        // 眼睛在检测小图上找，瞳孔再回到原分辨率算 -> 速度与精度兼顾
        cv::Rect faceS(static_cast<int>(faceFull.x * scale), static_cast<int>(faceFull.y * scale),
                       static_cast<int>(faceFull.width * scale), static_cast<int>(faceFull.height * scale));
        faceS &= cv::Rect(0, 0, det.cols, det.rows);

        cv::Rect upperS(faceS.x, faceS.y, faceS.width, faceS.height * 55 / 100);
        upperS &= cv::Rect(0, 0, det.cols, det.rows);

        std::vector<cv::Rect> eyesS;
        if (upperS.width > 8 && upperS.height > 8) {
            eyeCascade_.detectMultiScale(det(upperS), eyesS, 1.1, param_.eyeMinNeighbors, 0,
                cv::Size(std::max(6, faceS.width / 12), std::max(6, faceS.height / 14)));

            // 只检出一只眼时，用通用分类器再补一次（双眼平均比单眼稳得多）
            if (eyesS.size() < 2 && !eyeFallbackCascade_.empty()) {
                std::vector<cv::Rect> extra;
                eyeFallbackCascade_.detectMultiScale(det(upperS), extra, 1.1,
                    param_.eyeMinNeighbors, 0,
                    cv::Size(std::max(6, faceS.width / 12), std::max(6, faceS.height / 14)));
                for (const auto& e : extra) {
                    const cv::Point c(e.x + e.width / 2, e.y + e.height / 2);
                    bool dup = false;
                    for (const auto& o : eyesS) {
                        const cv::Point oc(o.x + o.width / 2, o.y + o.height / 2);
                        if (std::abs(c.x - oc.x) < e.width / 2 &&
                            std::abs(c.y - oc.y) < e.height / 2) { dup = true; break; }
                    }
                    if (!dup) eyesS.push_back(e);
                }
            }
        }

        // 按人脸左右半区各保留一只眼，排除重复框和眉毛误检。
        std::array<cv::Rect, 2> bestEyes{};
        std::array<double, 2> bestScores{};
        for (const auto& e : eyesS) {
            const double x = (e.x + e.width * 0.5) / upperS.width;
            const double y = (e.y + e.height * 0.5) / faceS.height;
            if (x < 0.11 || x > 0.89 || y < 0.17 || y > 0.55 ||
                e.width > faceS.width * 0.43) continue;
            const int side = x < 0.5 ? 0 : 1;
            const double dx = x - (side == 0 ? 0.29 : 0.71);
            const double dy = y - 0.37;
            const double score = e.area() / (1.0 + 22.0 * (dx * dx + dy * dy));
            if (score > bestScores[side]) {
                bestEyes[side] = e;
                bestScores[side] = score;
            }
        }

        for (const auto& e : bestEyes) {
            if (e.empty()) continue;
            // 眼框映射回原图，瞳孔在原分辨率上算（精度不损失）
            const cv::Rect box(
                static_cast<int>((upperS.x + e.x) * invScale),
                static_cast<int>((upperS.y + e.y) * invScale),
                static_cast<int>(e.width  * invScale),
                static_cast<int>(e.height * invScale));
            trace_.eyeBoxes.push_back(box);
            ++trace_.eyeCount;

            cv::Point2f pupil;
            double thresh = 0.0;
            if (findPupil(gray, box, pupil, thresh)) {
                trace_.pupils.push_back(pupil);

                // ---------- 任务4：眼球相对眼框的偏移 ~ 视线方向 ----------
                if (box.width >= 8) {
                    const float nx = (pupil.x - (box.x + box.width  * 0.5f)) / (box.width  * 0.5f);
                    const float ny = (pupil.y - (box.y + box.height * 0.5f)) / (box.height * 0.5f);
                    gx += nx; gy += ny; ++n;
                }
            }
        }
    }

    // ---------- 有瞳孔：平滑后输出 ----------
    // 标定与使用标定文件时，双眼平均必须采用一致的坐标基准。
    if (n == 2 || (n == 1 && param_.autoRange)) {
        framesLostEyes_ = 0;
        cv::Point2f raw(gx / n, gy / n);
        raw.x = std::max(-1.f, std::min(1.f, raw.x));
        raw.y = std::max(-1.f, std::min(1.f, raw.y));

        // 自动量程（简化版标定）：跟踪各轴历史极值，把实际范围拉伸到接近 [-1,1]
        // 增益 param_.gain 决定"敢放大多少"：太小则边缘格子够不到，太大则抖
        if (param_.autoRange) {
            extX_ = std::max(std::fabs(raw.x), extX_ * 0.9995f);
            extY_ = std::max(std::fabs(raw.y), extY_ * 0.9995f);
            const float ax = std::max(extX_, 0.10f);
            const float ay = std::max(extY_, 0.10f);
            const float g  = static_cast<float>(std::max(0.2, std::min(5.0, param_.gain)));
            raw.x = std::max(-1.f, std::min(1.f, raw.x / ax * g));
            raw.y = std::max(-1.f, std::min(1.f, raw.y / ay * g));
        }

        gazeWindow_[gazeWindowNext_] = raw;
        gazeWindowNext_ = (gazeWindowNext_ + 1) % static_cast<int>(gazeWindow_.size());
        gazeWindowCount_ = std::min(gazeWindowCount_ + 1, static_cast<int>(gazeWindow_.size()));
        std::array<float, 5> xs{};
        std::array<float, 5> ys{};
        for (int i = 0; i < gazeWindowCount_; ++i) {
            xs[i] = gazeWindow_[i].x;
            ys[i] = gazeWindow_[i].y;
        }
        std::sort(xs.begin(), xs.begin() + gazeWindowCount_);
        std::sort(ys.begin(), ys.begin() + gazeWindowCount_);
        raw.x = xs[gazeWindowCount_ / 2];
        raw.y = ys[gazeWindowCount_ / 2];

        // 指数滑动平均：压掉单帧瞳孔抖动
        const float a = static_cast<float>(std::max(0.05, std::min(0.95, param_.smoothAlpha)));
        smoothGaze_ = validFrameIdx_ == 0 && !legacyCalibration_ ? raw
                    : smoothGaze_ * (1.f - a) + raw * a;

        // ---------- 直流分量去除 ----------
        // 实测问题：用户坐在笔记本前时眼睛自然向下看，y 长期是 +0.02~+0.33，
        // 从来不为负 —— 于是"顶行"三个格子在物理上永远够不到。
        // 做法：用一个很慢的 EMA 估计"中性位置"并减掉它。
        //   预热期（前 90 个有效帧）用较快系数，快速找到中性点；
        //   之后切到极慢系数，保证停留 1 秒的注视不会被当成偏置吸收掉。
        // 标定与读回共用原始坐标基准，因此关掉自动量程时也停止动态减偏。
        if (param_.autoRange || legacyCalibration_) {
            const float bAlpha = (validFrameIdx_ < 90) ? 0.05f : 0.002f;
            biasX_ = biasX_ * (1.f - bAlpha) + smoothGaze_.x * bAlpha;
            biasY_ = biasY_ * (1.f - bAlpha) + smoothGaze_.y * bAlpha;
        }
        ++validFrameIdx_;

        outPoint.x     = std::max(-1.f, std::min(1.f, smoothGaze_.x - biasX_));
        outPoint.y     = std::max(-1.f, std::min(1.f, smoothGaze_.y - biasY_));
        outPoint.valid = true;

        status_ = trace_.faceFound
                ? ("eyes=" + std::to_string(trace_.eyeCount) +
                   " pupil=" + std::to_string(trace_.pupils.size()) +
                   (usesIris() ? " iris" : (lastFacePath_ == 3 ? " yunet" : (lastFacePath_ ? " fb" : ""))))
                : "eyes=0 pupil=0";
        return true;
    }

    // ---------- 没瞳孔：短时保持上次视线，超时才判丢眼 ----------
    ++framesLostEyes_;
    const bool withinHold = validFrameIdx_ > 0 && framesLostEyes_ <= param_.holdFrames;
    if (!withinHold) smoothGaze_ *= 0.85f;   // 慢慢回中

    status_ = trace_.faceFound
            ? ("eyes=" + std::to_string(trace_.eyeCount) + " pupil=" +
               std::to_string(trace_.pupils.size()) + (usesIris() ? " iris" : ""))
            : "no face";

    if (withinHold) {
        // 保持期内仍给出上次视线（避免准星乱跳），但标记 degraded：
        // 追踪器看到它就会冻结停留计时，不允许凭这个值完成选中
        outPoint.x        = std::max(-1.f, std::min(1.f, smoothGaze_.x - biasX_));
        outPoint.y        = std::max(-1.f, std::min(1.f, smoothGaze_.y - biasY_));
        outPoint.valid    = true;
        outPoint.degraded = true;
        status_ += "  (hold)";
        return true;
    }

    outPoint.valid = false;
    return false;
}

// ---------------------------------------------------------------------------
//  自绘：把人脸框、眼框、瞳孔、视线十字画到画布上
//  外部拿不到这些坐标 —— 只有检测器自己知道
// ---------------------------------------------------------------------------
void EyeDetector::paintTrace(cv::Mat& canvas) const
{
    if (canvas.empty() || !trace_.faceFound) return;

    // 黄框 = 人脸
    cv::rectangle(canvas, trace_.faceBox, cv::Scalar(0, 255, 255), 2);
    // 蓝框 = 眼睛
    for (const auto& b : trace_.eyeBoxes)
        cv::rectangle(canvas, b, cv::Scalar(255, 0, 0), 1);
    // 红点 = 瞳孔
    for (const auto& p : trace_.pupils)
        cv::circle(canvas, p, 3, cv::Scalar(0, 0, 255), cv::FILLED);

    // 绿色十字 = 估计的视线方向
    const cv::Point center(canvas.cols / 2, canvas.rows / 2);
    const cv::Point tip = center + cv::Point(static_cast<int>(smoothGaze_.x * 80),
                                             static_cast<int>(smoothGaze_.y * 80));
    cv::line(canvas, center, tip, cv::Scalar(0, 255, 0), 2);
    cv::circle(canvas, tip, 6, cv::Scalar(0, 255, 0), 2);

    // 调试文字：期望 eyes=2 pupil=2（绿色），不足为橙色
    const bool perfect = (trace_.eyeCount >= 2 && trace_.pupils.size() >= 2);
    cv::putText(canvas, status_, cv::Point(10, 58), cv::FONT_HERSHEY_SIMPLEX, 0.6,
                perfect ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 165, 255), 2);
}

std::string EyeDetector::statusText() const
{
    return status_;
}
