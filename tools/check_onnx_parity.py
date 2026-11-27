# -*- coding: utf-8 -*-
r"""用 v5 样例 .nde 验证 ai_models/*.onnx 与 v5 predict_single_file 的一致性。

运行（cscan_env）：
  F:\Users\aaron\anaconda3\envs\cscan_env\python.exe tools\check_onnx_parity.py
"""
import importlib.util
import json
import os
import sys

import h5py
import numpy as np
import onnxruntime as ort

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
V5 = r"F:\Learn\learn_torch\test\Mini_myHDF5_v5"
V5_MODELS = os.path.join(V5, "backend", "storage", "ascan", "models")
AI = os.path.join(PROJ, "ai_models")
DEEP = "deep_Cp_Db_Dl_OK_Po_0.906_20260822_092759"
RF = "rf_Cp_Db_Dl_OK_Po_0.879_20260819_002303"


def load_trainer():
    path = os.path.join(V5, "backend", "ascan", "trainer.py")
    spec = importlib.util.spec_from_file_location("v5trainer", path)
    m = importlib.util.module_from_spec(spec)
    sys.modules["v5trainer"] = m
    spec.loader.exec_module(m)
    return m


def load_nde(path):
    with h5py.File(path, "r") as f:
        ds = "Public/Groups/0/Datasets/0-AScanAmplitude"
        data = np.squeeze(f[ds][()]) if ds in f else np.squeeze(f["0-AScanAmplitude"][()])
        label_obj = (json.loads(f["Private/GlobalLabel"][()].decode("utf-8"))
                     if "Private/GlobalLabel" in f else {})
        material_obj = (json.loads(f["Private/MaterialInfo"][()].decode("utf-8"))
                        if "Private/MaterialInfo" in f else {})
    return data.astype(np.float32), label_obj, material_obj


def deep_probs(sess, data):
    x = np.zeros((64, 2000), dtype=np.float32)
    rows = min(data.shape[0], 64)
    cols = min(data.shape[1], 2000)
    x[:rows, :cols] = data[:rows, :cols]
    x = (x - x.mean()) / (x.std() + 1e-8)
    logits = sess.run(None, {"ascan": x[None, ...]})[0]
    e = np.exp(logits - logits.max(axis=1, keepdims=True))
    return (e / e.sum(axis=1, keepdims=True))[0]


def main():
    tr = load_trainer()
    meta_rf = json.load(open(os.path.join(V5_MODELS, RF + ".json"), encoding="utf-8"))
    classes = meta_rf["class_names"]
    deep_sess = ort.InferenceSession(os.path.join(AI, "deep.onnx"),
                                     providers=["CPUExecutionProvider"])
    rf_sess = ort.InferenceSession(os.path.join(AI, "rf.onnx"),
                                   providers=["CPUExecutionProvider"])
    rf_names = [o.name for o in rf_sess.get_outputs()]

    samples = [
        os.path.join(V5, "dataset", "ascan_dataset", "Dl",
                     "CF_EP_Plate_WRUT_Dl_Z109_20260528105642_ZT9H_1316.nde"),
        os.path.join(V5, "dataset", "ascan_dataset", "OK",
                     "CF_EP_BondPP_WRUT_OK_Z109_20260526151937_ZT9H_1316.nde"),
    ]

    for p in samples:
        print("=" * 72)
        print(os.path.basename(p))
        data, label_obj, material_obj = load_nde(p)

        ref_deep = tr.predict_single_file(p, DEEP)
        ref_rf = tr.predict_single_file(p, RF)

        mine_deep = deep_probs(deep_sess, data)
        ref_d = np.array([ref_deep["probabilities"][c] for c in classes])
        print("deep  v5:", ref_deep["prediction"], f"{ref_deep['confidence']:.4f}",
              "| onnx:", classes[int(np.argmax(mine_deep))], f"{mine_deep.max():.4f}",
              "| max prob diff:", f"{np.max(np.abs(ref_d - mine_deep)):.2e}")

        feats = tr.extract_features(data)
        if meta_rf.get("use_metadata", True):
            feats = np.concatenate(
                [feats, tr.encode_metadata(label_obj, material_obj,
                                           meta_rf["meta_categories"])])
        X = feats.reshape(1, -1).astype(np.float32)
        prob = rf_sess.run(None, {"features": X})[rf_names.index("probabilities")][0]
        ref_r = np.array([ref_rf["probabilities"][c] for c in classes])
        print("rf    v5:", ref_rf["prediction"], f"{ref_rf['confidence']:.4f}",
              "| onnx:", classes[int(np.argmax(prob))], f"{prob.max():.4f}",
              "| max prob diff:", f"{np.max(np.abs(ref_r - prob)):.2e}")


if __name__ == "__main__":
    main()
