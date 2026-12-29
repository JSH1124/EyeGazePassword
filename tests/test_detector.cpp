// ============================================================================
//  test_detector.cpp —— 真实检测器（EyeDetector）集成测试
// ----------------------------------------------------------------------------
//  用一张固定的正面人脸图反复喂给 EyeDetector，验证"移植后的检测器"仍能：
//    1) 检到人脸        2) 检到双眼        3) 算出瞳孔
//    4) 输出合法范围 [-1,1] 的 GazePoint    5) 经 GazeMapper 映射出合理分区
//  不需要摄像头，也不需要真人配合，可重复执行。
//
//  用法：test_detector.exe <image> <cascadeDir>
// ============================================================================
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include <opencv2/imgcodecs.hpp>

#include "../src/EyeDetector.h"
#include "../src/GazeMapper.h"

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::printf("usage: test_detector <image> <cascadeDir>\n");
        return 2;
    }
    const std::string imgPath = argv[1];
    const std::string cascDir = argv[2];

    EyeDetector det;
    if (!det.load(cascDir)) {
        std::printf("[FAIL] cannot load cascades from %s\n", cascDir.c_str());
        return 1;
    }
    std::printf("[ OK ] cascades loaded from %s\n", cascDir.c_str());

    cv::Mat img = cv::imread(imgPath);
    if (img.empty()) {
        std::printf("[FAIL] cannot read image %s\n", imgPath.c_str());
        return 1;
    }
    std::printf("[ OK ] image %dx%d\n", img.cols, img.rows);

    GazeMapper mapper(3, 3);

    bool anyFace = false, anyValid = false, anyPupil = false;
    double minX = 9, maxX = -9, minY = 9, maxY = -9;
    int validFrames = 0;
    const int kFrames = 40;

    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) {
        GazePoint gp;
        const bool ok = det.detectGaze(img, gp);
        const std::string st = det.statusText();
        if (st.find("no face") == std::string::npos) anyFace = true;
        if (st.find("pupil=0") == std::string::npos && st.find("pupil=") != std::string::npos)
            anyPupil = true;

        if (ok && gp.valid) {
            ++validFrames;
            anyValid = true;
            minX = std::min(minX, gp.x); maxX = std::max(maxX, gp.x);
            minY = std::min(minY, gp.y); maxY = std::max(maxY, gp.y);
        }
        if (i < 3 || i == kFrames - 1)
            std::printf("       frame %2d: valid=%d gaze=(%.3f, %.3f) zone=%s  [%s]\n",
                        i, (ok && gp.valid) ? 1 : 0, gp.x, gp.y,
                        zoneText(mapper.mapToZone(gp)), st.c_str());
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double msPerFrame =
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count() / 1000.0 / kFrames;

    std::printf("\n--- summary ---\n");
    std::printf("  检测耗时           : %.1f ms/frame  (约 %.1f fps)\n", msPerFrame,
                msPerFrame > 0 ? 1000.0 / msPerFrame : 0.0);
    std::printf("  face detected      : %s\n", anyFace  ? "YES" : "NO");
    std::printf("  pupil found        : %s\n", anyPupil ? "YES" : "NO");
    std::printf("  valid gaze frames  : %d / %d\n", validFrames, kFrames);
    if (validFrames > 0)
        std::printf("  gaze range         : x[%.3f, %.3f] y[%.3f, %.3f]\n", minX, maxX, minY, maxY);

    int fail = 0;
    if (!anyFace)  { std::printf("[FAIL] 没检出人脸\n"); ++fail; }
    if (!anyPupil) { std::printf("[FAIL] 没算出瞳孔\n"); ++fail; }
    if (!anyValid) { std::printf("[FAIL] 没有有效的 GazePoint\n"); ++fail; }
    if (validFrames > 0 && (minX < -1.001 || maxX > 1.001 || minY < -1.001 || maxY > 1.001)) {
        std::printf("[FAIL] GazePoint 越界，未夹到 [-1,1]\n"); ++fail;
    }
    if (fail == 0) std::printf("\n=== DETECTOR TEST PASSED ===\n");
    else           std::printf("\n=== DETECTOR TEST FAILED (%d) ===\n", fail);

    // ------------------------------------------------------------------
    //  附加实验：降采样宽度对"主路命中率 + 耗时"的影响
    //  detectWidth=0 表示不缩放（全分辨率）
    //  主要看两件事：耗时要低；主路(alt2)命中要多（靠回退说明参数不对）
    // ------------------------------------------------------------------
    std::printf("\n--- 降采样宽度对照实验（每档 20 帧）---\n");
    std::printf("  %-10s %-12s %-10s\n", "detectWidth", "ms/frame", "主路命中率");
    const int widths[] = { 0, 480, 400, 320, 256 };
    for (int w : widths) {
        EyeDetector::CalibParam p;
        p.detectWidth = w;
        det.setCalibParam(p);

        int fbUsed = 0;
        const int nFrames = 20;
        const auto s0 = std::chrono::steady_clock::now();
        for (int i = 0; i < nFrames; ++i) {
            GazePoint gp;
            det.detectGaze(img, gp);
            if (det.statusText().find(" fb") != std::string::npos) ++fbUsed;
        }
        const auto s1 = std::chrono::steady_clock::now();
        const double ms =
            std::chrono::duration_cast<std::chrono::microseconds>(s1 - s0).count() / 1000.0 / nFrames;
        std::printf("  %-10d %-12.1f %d/%d\n", w, ms, nFrames - fbUsed, nFrames);
    }
    return fail == 0 ? 0 : 1;
}
