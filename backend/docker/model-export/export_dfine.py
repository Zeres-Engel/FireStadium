#!/usr/bin/env python3
"""Export a D-FINE checkpoint (HuggingFace transformers format) to ONNX matching the core's "model contract",
then VERIFY it numerically against PyTorch. Deviation above the threshold => failure (a broken model must not enter the system).

This is a one-time model conversion tool (PyTorch). It is NOT part of the C++ backend at run time:
fs_core/DeepStream only reads the ONNX file + labels.txt produced by this tool.

Output contract (see models/README.md):
  input  pixel_values [B,3,H,W] float32, RGB 0..1
  output logits [B,Q,C] (before sigmoid), pred_boxes [B,Q,4] (cx,cy,w,h normalised)
  + labels.txt: one class per line, in the model's id order.

Why it exists: the prebuilt ONNX file onnx-community/dfine_n_coco-ONNX deviates VERY far from the original model (measured
max|logits ONNX-PyTorch| ≈ 8.8; COCO image with two cats: PyTorch gives cat 0.96/0.93, ONNX misses both).

Usage:
  export_dfine.py --source /models/dfine_n_coco/hf --out /models/dfine_n_coco
  export_dfine.py --source /path/to/fine_tuned_checkpoint --out /models/fire_flare_v1
"""
import argparse
import json
import os
import sys

import numpy as np
import torch

# FP32 tolerance between ONNX Runtime and PyTorch (same input). FP32 typically deviates by ~1e-4..1e-3.
TOL_LOGITS = 5e-2
TOL_BOXES = 5e-3


class RawDFine(torch.nn.Module):
    """Exposes only the two raw tensors, no post-processing: exactly what the C++ parser in the core expects."""

    def __init__(self, model):
        super().__init__()
        self.model = model

    def forward(self, pixel_values):
        out = self.model(pixel_values=pixel_values)
        return out.logits, out.pred_boxes


def parse_args():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--source", required=True, help="HF checkpoint directory or repo id (e.g. ustc-community/dfine-nano-coco)")
    p.add_argument("--out", required=True, help="output directory: model.onnx + labels.txt are written here")
    p.add_argument("--size", type=int, default=640, help="side of the square image fed to the model (default 640)")
    p.add_argument("--opset", type=int, default=17)
    p.add_argument("--dynamic-hw", action="store_true", help="make H/W dynamic (default: fixed, only batch is dynamic)")
    p.add_argument("--force", action="store_true", help="overwrite an existing model.onnx")
    return p.parse_args()


def main():
    a = parse_args()
    onnx_path = os.path.join(a.out, "model.onnx")
    labels_path = os.path.join(a.out, "labels.txt")
    if os.path.exists(onnx_path) and not a.force:
        print(f"[export] {onnx_path} already exists — skipping (use --force to re-export)")
        return 0
    os.makedirs(a.out, exist_ok=True)

    from transformers import DFineForObjectDetection

    print(f"[export] loading {a.source}")
    model = DFineForObjectDetection.from_pretrained(a.source).eval()
    cfg = model.config
    id2label = {int(k): v for k, v in cfg.id2label.items()}
    n = len(id2label)
    if sorted(id2label) != list(range(n)):
        print(f"[export] ERROR: class ids are not contiguous 0..{n-1}: {sorted(id2label)[:10]}...", file=sys.stderr)
        return 2
    labels = [id2label[i] for i in range(n)]
    print(f"[export] {n} classes: {', '.join(labels[:8])}{'...' if n > 8 else ''}")

    raw = RawDFine(model).eval()
    dummy = torch.rand(1, 3, a.size, a.size)
    dyn = {"pixel_values": {0: "batch"}, "logits": {0: "batch"}, "pred_boxes": {0: "batch"}}
    if a.dynamic_hw:
        dyn["pixel_values"] = {0: "batch", 2: "height", 3: "width"}

    tmp = onnx_path + ".part"
    with torch.no_grad():
        torch.onnx.export(
            raw, (dummy,), tmp,
            input_names=["pixel_values"], output_names=["logits", "pred_boxes"],
            dynamic_axes=dyn, opset_version=a.opset, do_constant_folding=True, dynamo=False,
        )
    print(f"[export] exported {tmp} ({os.path.getsize(tmp):,} bytes)")

    # ---- Numerical verification: ONNX Runtime (CPU) vs PyTorch, several inputs, batch 1 and 2 ----
    import onnxruntime as ort

    sess = ort.InferenceSession(tmp, providers=["CPUExecutionProvider"])
    rng = np.random.default_rng(0)
    worst_l = worst_b = 0.0
    for batch in (1, 2):
        # structured image (fine noise + colour block) instead of white noise: closer to the real image distribution
        x = rng.random((batch, 3, a.size, a.size), dtype=np.float32) * 0.3
        x[:, :, a.size // 4: a.size // 2, a.size // 4: a.size // 2] += 0.6
        x = np.clip(x, 0, 1)
        with torch.no_grad():
            ref = raw(torch.from_numpy(x))
        lg, bx = sess.run(None, {"pixel_values": x})
        dl = float(np.abs(lg - ref[0].numpy()).max())
        db = float(np.abs(bx - ref[1].numpy()).max())
        worst_l, worst_b = max(worst_l, dl), max(worst_b, db)
        print(f"[verify] batch={batch}: max|Δlogits|={dl:.5f}  max|Δboxes|={db:.5f}")

    if worst_l > TOL_LOGITS or worst_b > TOL_BOXES:
        os.remove(tmp)
        print(f"[verify] FAILED: deviation exceeds tolerance (logits>{TOL_LOGITS} or boxes>{TOL_BOXES}). "
              "This ONNX is not faithful to the original model — DO NOT use it.", file=sys.stderr)
        return 3

    os.replace(tmp, onnx_path)
    with open(labels_path, "w", encoding="utf-8") as f:
        f.write("\n".join(labels) + "\n")
    with open(os.path.join(a.out, "EXPORT.json"), "w", encoding="utf-8") as f:
        json.dump({"source": a.source, "size": a.size, "opset": a.opset, "classes": n,
                   "verify_max_dlogits": worst_l, "verify_max_dboxes": worst_b,
                   "torch": torch.__version__}, f, indent=2)
    print(f"[export] OK: {onnx_path}, {labels_path} ({n} classes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
