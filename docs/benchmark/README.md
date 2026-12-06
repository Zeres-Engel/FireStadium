# Benchmarks and sizing

| | |
|---|---|
| [../demo/l4-sizing.md](../demo/l4-sizing.md) | **The L4 sizing results**: 6 cameras of 40 MP per card, 16 tiles per frame, 7 cards for 40 cameras |
| [sizing.md](sizing.md) | the rest of the fleet: core engine summary, Kafka, MinIO |
| [results/l4.json](results/l4.json) | the measured L4 operating point everything is scaled from |
| [charts/](charts/) | cameras per card by resolution, cards for 40 cameras, GPU utilisation vs cameras |

## Where the numbers come from

One operating point was **measured on a real NVIDIA L4 by the project owner**: 6 cameras × 40 MP × 10 fps, 16 tiles per frame, 960 tile inferences/s, 70 % GPU utilisation, 25 minutes sustained.
It is recorded in [results/l4.json](results/l4.json); the run itself is not part of this repository. Every other configuration is **scaled linearly from it in tile inferences per second**
(a camera costs *tiles per frame × fps*), and the pages say so wherever they use it. Message sizes of Kafka and MinIO were measured on this stack.

```bash
python scripts/sizing.py                          # 40 cameras x 40 MP x 10 fps
python scripts/sizing.py --cameras 40 --mp 2      # the same 40 cameras in Full HD
python scripts/sizing.py --cameras 966 --mp 2     # the original 966-camera layout
pip install matplotlib && python scripts/sizing_charts.py     # regenerate the charts
```

## Kernel tools

`fs_cuda_check --selftest` verifies the CUDA pixel-metrics kernels against the CPU reference exactly, and `fs_cuda_check --bench` times them on whatever GPU it runs on:

```bash
docker run --rm --gpus all --entrypoint /opt/core/bin/fs_cuda_check bronze-drum-stadium-core:latest --selftest
docker run --rm --gpus all --entrypoint /opt/core/bin/fs_cuda_check bronze-drum-stadium-core:latest --bench --iters 50
```
