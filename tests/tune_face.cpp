// ============================================================================
//  tune_face.cpp —— 人脸检测参数调优（用真实抓拍画面做对照实验）
// ----------------------------------------------------------------------------
//  现象：真实摄像头画面里人脸清晰可见，但 haarcascade_frontalface_alt2 检不出。
//  怀疑因素：
//    1) 分类器本身（alt2 对姿态较严格）
//    2) 逆光导致的对比度问题 -> 预处理（equalizeHist vs CLAHE）
//    3) minNeighbors 过严
//  做法：把 4 个分类器 x 3 种预处理 x 3 档 minNeighbors 全部跑一遍，
//        看哪种组合能在真实画面上检出，用数据而不是猜测来决定。
// ============================================================================
#include <cstdio>
#include <string>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect.hpp>

static cv::Mat prepare(const cv::Mat& gray, int mode)
{
    cv::Mat out;
    switch (mode) {
    case 0: out = gray; break;                                  // 原样
    case 1: cv::equalizeHist(gray, out); break;                 // 全局直方图均衡（当前做法）
    case 2: {                                                   // CLAHE 局部对比度增强
        cv::Ptr<cv::CLAHE> clahe = cv::createCLAHE(2.0, cv::Size(8, 8));
        clahe->apply(gray, out);
        break;
    }
    case 3: {                                                   // 先模糊再 CLAHE（压噪点）
        cv::Mat b;
        cv::GaussianBlur(gray, b, cv::Size(3, 3), 0);
        cv::Ptr<cv::CLAHE> clahe = cv::createCLAHE(2.0, cv::Size(8, 8));
        clahe->apply(b, out);
        break;
    }
    default: out = gray; break;
    }
    return out;
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::printf("usage: tune_face <cascadeDir> <image1> [image2 ...]\n");
        return 2;
    }
    const std::string dir = argv[1];

    struct Casc { const char* name; const char* file; };
    const Casc cascs[] = {
        { "frontalface_alt2   ", "haarcascade_frontalface_alt2.xml" },
        { "frontalface_alt    ", "haarcascade_frontalface_alt.xml" },
        { "frontalface_default", "haarcascade_frontalface_default.xml" },
        { "profileface        ", "haarcascade_profileface.xml" },
    };
    const char* prepName[] = { "raw    ", "equaliz", "CLAHE  ", "blur+CLAHE" };

    std::vector<cv::Mat> grays;
    for (int i = 2; i < argc; ++i) {
        cv::Mat img = cv::imread(argv[i]);
        if (img.empty()) { std::printf("skip %s\n", argv[i]); continue; }
        cv::Mat g;
        cv::cvtColor(img, g, cv::COLOR_BGR2GRAY);
        grays.push_back(g);
        std::printf("image %s  %dx%d\n", argv[i], g.cols, g.rows);
    }
    if (grays.empty()) return 1;

    for (const auto& c : cascs) {
        cv::CascadeClassifier cc;
        if (!cc.load(dir + "/" + c.file)) {
            std::printf("%s : LOAD FAIL\n", c.name);
            continue;
        }
        std::printf("\n=== %s ===\n", c.name);
        for (int p = 0; p < 4; ++p) {
            for (int mn = 3; mn <= 5; ++mn) {
                std::printf("  %s  minNeighbors=%d :", prepName[p], mn);
                for (std::size_t k = 0; k < grays.size(); ++k) {
                    cv::Mat g = prepare(grays[k], p);
                    std::vector<cv::Rect> faces;
                    cc.detectMultiScale(g, faces, 1.1, mn, 0, cv::Size(60, 60));
                    std::printf("  img%zu=%d", k, static_cast<int>(faces.size()));
                }
                std::printf("\n");
            }
        }
    }
    return 0;
}
