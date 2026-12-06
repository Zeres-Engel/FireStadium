# GitHub "About" of this repository

Paste into **Settings → (gear next to About)**, or run the commands below after `gh auth login`.

**Description** (350 characters max)

```
Scaling detection models to multi-camera fleets: dynamic tiling (up to 16 tiles for 40 MP), CUDA analytics, fire/smoke trackers with HMM, DeepStream + TensorRT, Kafka + MinIO. 40 cameras x 40 MP x 10 FPS on 7 NVIDIA L4. C++, Apache-2.0.
```

**Website:** leave empty, or `https://github.com/Zeres-Engel/FireStadium/tree/main/docs`

**Topics** (GitHub allows 20; lowercase, hyphens)

```
object-detection small-object-detection multi-camera dynamic-tiling sliced-inference deepstream tensorrt cuda kafka minio
fire-detection smoke-detection computer-vision video-analytics cpp nvidia-l4 d-fine inference-serving object-tracking fire-safety
```

**Commands**

```bash
gh repo edit Zeres-Engel/FireStadium \
  --description "Scaling detection models to multi-camera fleets: dynamic tiling (up to 16 tiles for 40 MP), CUDA analytics, fire/smoke trackers with HMM, DeepStream + TensorRT, Kafka + MinIO. 40 cameras x 40 MP x 10 FPS on 7 NVIDIA L4. C++, Apache-2.0." \
  --add-topic object-detection --add-topic small-object-detection --add-topic multi-camera --add-topic dynamic-tiling --add-topic sliced-inference \
  --add-topic deepstream --add-topic tensorrt --add-topic cuda --add-topic kafka --add-topic minio \
  --add-topic fire-detection --add-topic smoke-detection --add-topic computer-vision --add-topic video-analytics --add-topic cpp \
  --add-topic nvidia-l4 --add-topic d-fine --add-topic inference-serving --add-topic object-tracking --add-topic fire-safety
gh release create v1.0.0 -t "Trống Đồng Stadium 1.0.0" -F docs/release/v1.0.0.md
```

Also useful: **Settings → Social preview** (upload a 1280×640 image; `docs/media/banner.svg` exported to PNG works).
