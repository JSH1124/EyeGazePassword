# Iris landmark model

The desktop iris pipeline uses the MediaPipe Face Landmarker weights in the ONNX format exported by the mediapipe-face-mesh-onnx project. Weights are used as provided by that project.

- Model and conversion: https://github.com/yakhyo/mediapipe-face-mesh-onnx
- Versioned model asset: https://github.com/yakhyo/mediapipe-face-mesh-onnx/releases/download/weights/face_landmarker_Nx3x256x256.onnx
- Original MediaPipe project: https://github.com/google-ai-edge/mediapipe
- License: Apache 2.0, see LICENSE-MediaPipe.txt.
- SHA-256: 111795f8703cdeb6d0c68a9f3cc966a0f23f8786bb00f4577a11f461fc4276ac

Input is RGB float32 NCHW with 256 by 256 pixels scaled to [0,1]. The landmarks output has 478 triples, and score is a face-presence logit. Inference runs locally using OpenCV DNN.
