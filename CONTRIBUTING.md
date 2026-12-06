# Contributing

Thanks for looking. This is a personal reference project, so please open an issue to discuss a change before a large pull request.

## Ground rules

- **The backend is 100 % C++ and the bus is Kafka**; inference is DeepStream. Python is allowed only for isolated, offline tools (model export).
- Everything is **English** (code comments, logs, docs, UI). The brand name "Trống Đồng" is the only Vietnamese left.
- **Numbers need a basis.** A figure is either measured (say where and how), scaled from a measured one (say it is scaled) or an assumption (say so). Do not publish a
  benchmark you did not run. See [docs/benchmark/README.md](docs/benchmark/README.md).
- Keep it tested: a behaviour change needs a test in the layer where it lives ([docs/test/testing.md](docs/test/testing.md)).

## Build and test

There is no C++ toolchain on the host: everything builds and tests inside Docker.

```bash
bash tests/run-all.sh --skip-gpu        # static, unit (ctest inside docker build), frontend, end-to-end
bash tests/run-all.sh                   # also the CUDA self-test and the golden model tests (needs an NVIDIA GPU and runtime)
python tests/check-docs-links.py        # documentation links and anchors
```

## Pull requests

1. Branch from `main`, keep the change focused, update the docs that describe it.
2. Describe what changed and how you tested it. Say so when a layer could not be run.
3. By contributing you agree that your contribution is licensed under the [Apache License 2.0](LICENSE).
