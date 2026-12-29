#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "../src/EyeDetector.h"

cv::Mat shiftEyes(const cv::Mat& image, float dx, float dy)
{
    cv::Mat output = image.clone();
    for (const cv::Point center : {cv::Point(264, 266), cv::Point(330, 268)}) {
        constexpr int side = 34;
        const cv::Rect region(center.x - side / 2, center.y - side / 2, side, side);
        cv::Mat shifted;
        cv::warpAffine(image(region), shifted, cv::Matx23f(1, 0, dx, 0, 1, dy),
                       region.size(), cv::INTER_CUBIC, cv::BORDER_REFLECT101);
        for (int y=0; y<side; ++y) {
            for (int x=0; x<side; ++x) {
                const float distance = std::hypot(x - side * 0.5f, y - side * 0.5f);
                const float blend = std::clamp((16.f - distance) / 8.f, 0.f, 1.f);
                const auto original = image.at<cv::Vec3b>(region.y + y, region.x + x);
                const auto moved = shifted.at<cv::Vec3b>(y,x);
                output.at<cv::Vec3b>(region.y+y,region.x+x) = original * (1.f - blend) + moved * blend;
            }
        }
    }
    return output;
}

cv::Mat moveHead(const cv::Mat& frame, int sample)
{
    cv::Mat moved;
    const double dx = 2.2 * std::sin(sample * 0.86);
    const double dy = 1.9 * std::cos(sample * 0.63);
    auto transform = cv::getRotationMatrix2D({256, 256}, 1.3 * std::sin(0.49 * sample), 1.0);
    transform.at<double>(0, 2) += dx;
    transform.at<double>(1, 2) += dy;
    cv::warpAffine(frame, moved, transform, frame.size(), cv::INTER_CUBIC, cv::BORDER_REFLECT101);
    return moved;
}

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    const auto image = cv::imread(argv[1]);
    if (image.size() != cv::Size(512, 512)) return 2;
    std::cout << std::fixed << std::setprecision(5);
    std::cout << "method,condition,axis,shift,mean,sd,valid\n";
    for (const bool iris : {false, true}) {
        for (const bool movement : {false, true}) {
            for (const bool vertical : {false, true}) {
                for (const float shift : {-1.f, -0.5f, 0.f, 0.5f, 1.f}) {
                    EyeDetector detector;
                    detector.setUseIris(iris);
                    if (!detector.load(argv[2]) || detector.usesIris() != iris) return 3;
                    detector.setAutoRange(false);
                    const auto target = shiftEyes(image, vertical ? 0.f : shift, vertical ? shift : 0.f);
                    std::vector<double> samples;
                    for (int n=0; n<30; ++n) {
                        GazePoint point;
                        const cv::Mat f = movement ? moveHead(target, n) : target;
                        if (detector.detectGaze(f, point) && point.valid && !point.degraded && n>=5)
                            samples.push_back(vertical ? point.y : point.x);
                    }
                    double mean = 0.0, sd = 0.0;
                    if (!samples.empty()) {
                        mean = std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size();
                        for (const auto x : samples) sd += (x - mean) * (x - mean);
                        sd = std::sqrt(sd / samples.size());
                    }
                    std::cout << (iris ? "iris" : "haar") << ',' << (movement ? "motion" : "fixed")
                              << ',' << (vertical ? 'y' : 'x') << ',' << shift << ',' << mean << ',' << sd
                              << ',' << samples.size() << '\n';
                }
            }
        }
    }
}
