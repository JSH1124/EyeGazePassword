# 微位移对照实验

在 Visual Studio 的 x64 Native Tools 命令行中运行。先准备与 OpenCV 4.12.0 源码仓库 samples/data/lena.jpg 相同的 512×512 测试图，并设置 OPENCV_DIR。项目只记录实验结果，可从 OpenCV 仓库取得原图。


测试由 micro_shift.cpp 生成两种图像序列。第一种对双眼局部施加 −1、−0.5、0、+0.5、+1 像素位移。第二种还加入整图的平移和旋转，模拟轻微头动。两种算法收到相同的图像序列，均关闭自动量程。每组运行 30 帧，略过前 5 帧，统计有效点的均值和标准差。结果在 micro_shift_results.csv。

在 tests 目录编译，以下以 OpenCV 4.12 的 vc16 目录为例。运行时应能在 PATH 找到 opencv_world4120.dll。

~~~bat
cl /nologo /std:c++17 /EHsc /utf-8 /O2 /I"%OPENCV_DIR%\include" micro_shift.cpp ..\src\EyeDetector.cpp /Fe:micro_shift.exe /link /LIBPATH:"%OPENCV_DIR%\x64\vc16\lib" opencv_world4120.lib
micro_shift.exe path\to\lena.jpg ..\data\haarcascades
~~~

单图合成对照反映算法对该测试输入的响应与波动。真人选中率需要独立测试。
