# 眼控密码系统

基于 C++17 与 OpenCV 的 Windows 桌面课程设计。程序从摄像头或视频读取画面，定位人脸、双眼和瞳孔，将注视映射到 3×3 九宫格，并验证四位演示 PIN。

## 运行

Windows x64。用 Visual Studio 2022/2026 打开 EyeGazePassword.sln，选择 x64。安装 OpenCV 4.x 后设置 OPENCV_DIR。完整构建步骤见 [README_BUILD.md](README_BUILD.md)。

第一次运行，用全屏和自己的坐姿完成标定。依次凝视黄色圆点，每次保持到圆点移动。标定结束后按 M 进入密码模式，注视 1、2、3、4，每格等进度条走满。R 重置，Esc 退出。

~~~powershell
.\EyeGazePassword.exe --fullscreen --calibrate --save-calib gaze-profile.txt --idle 0
.\EyeGazePassword.exe --fullscreen --load-calib gaze-profile.txt --idle 0
~~~

调整窗口位置、摄像头或坐姿后应重新标定。标定采集需要双眼清楚入画。程序默认保留中心待机区。上面的命令关闭待机区，使数字 5 可在格心选中。

## 桌面改进

- E1 九点标定。用每格观测的二维中值表示该格，按实测横纵量程缩放距离。标定检查目标间距与采样波动，选格拒绝边界附近和远离标定范围的观测。
- E2 瞳孔定位。按左右半脸各选择一只眼，原分辨率下用局部暗度与轮廓评分定位瞳孔。完整轮廓缺失时使用中心与周围的亮度差补检。
- E4 凝视判定。默认约一秒并满足至少三帧。短时保持值不推进停留计时，持续凝视同一格只触发一次。

## 可复现检查

~~~powershell
.\tests\build_test.bat
.\EyeGazePassword.exe --simulate --headless --password-mode --frames 180
.\EyeGazePassword.exe --simulate --headless --password-mode --password 9876 --frames 180
.\EyeGazePassword.exe --headless --video data\test.avi
~~~

参考起始工程为[庞志勇老师提供的 EyeGazePassword Demo](https://github.com/zhiyongpang88888/EyeGazePassword)。
