# syntax=docker/dockerfile:1.7
#
# Tool that exports the D-FINE model -> ONNX matching the core's contract, with a numerical check against PyTorch.
# THIS IS A ONE-TIME CONVERSION TOOL (Python/PyTorch), completely separate from the C++ backend at run time:
# fs_core/DeepStream only reads the model.onnx + labels.txt that this tool produces. It works for both the original model
# and your fine-tuned checkpoints (HuggingFace transformers format).
#
#   Build context : ./backend/docker/model-export
#   docker build -t bronze-drum-stadium-model-export ./backend/docker/model-export
#   docker run --rm -v ./models:/models bronze-drum-stadium-model-export \
#       --source /models/dfine_n_coco/hf --out /models/dfine_n_coco
#
# CPU only (no GPU needed). Library versions are pinned in requirements.txt so re-exports give the same result.
ARG PYTHON_VERSION=3.12
FROM python:${PYTHON_VERSION}-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    PIP_NO_CACHE_DIR=1 \
    PIP_DISABLE_PIP_VERSION_CHECK=1 \
    HF_HUB_OFFLINE=0

WORKDIR /app
COPY requirements.txt .
# CPU build of torch (much smaller than the CUDA build); the remaining packages come from PyPI.
RUN pip install --index-url https://download.pytorch.org/whl/cpu --extra-index-url https://pypi.org/simple \
        -r requirements.txt

COPY export_dfine.py .
RUN python -m py_compile export_dfine.py \
 && useradd --uid 10001 --no-create-home --shell /usr/sbin/nologin exporter

# Same uid as core/model-fetch so that the core can write the generated files (engine cache).
USER 10001:10001
ENV HOME=/tmp
ENTRYPOINT ["python", "-I", "/app/export_dfine.py"]
