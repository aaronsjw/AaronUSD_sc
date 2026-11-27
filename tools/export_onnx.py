# -*- coding: utf-8 -*-
r"""把 v5 的 AScan 双模型导出为 ONNX（开发机一次性工具，Pi 不运行）。

运行（用有 torch 的 conda 环境）：
  F:\Users\aaron\anaconda3\envs\cscan_env\python.exe tools\export_onnx.py

输出：ai_models/deep.onnx、rf.onnx、models.json
"""
import argparse
import json
import os

import numpy as np
import torch
import torch.nn as nn

DEFAULT_MODELS_DIR = r"F:\Learn\learn_torch\test\Mini_myHDF5_v5\backend\storage\ascan\models"
DEEP_NAME = "deep_Cp_Db_Dl_OK_Po_0.906_20260822_092759"
RF_NAME = "rf_Cp_Db_Dl_OK_Po_0.879_20260819_002303"
CLASS_NAME_ZH = {"OK": "好区", "Dl": "分层", "Db": "脱粘", "Po": "孔隙", "Cp": "耦合不良"}


class DeepNDEClassifier(nn.Module):
    """与 v5 backend/ascan/trainer.py:455 完全一致。"""

    def __init__(self, n_classes, cnn_dim=64, lstm_hidden=128,
                 tf_heads=4, tf_layers=1, dropout=0.3):
        super().__init__()
        self.inst_norm = nn.InstanceNorm1d(2000, affine=True)
        self.cnn = nn.Sequential(
            nn.Conv1d(1, 32, kernel_size=7, stride=2, padding=3),
            nn.BatchNorm1d(32), nn.ReLU(),
            nn.Conv1d(32, 64, kernel_size=5, stride=2, padding=2),
            nn.BatchNorm1d(64), nn.ReLU(),
            nn.Conv1d(64, cnn_dim, kernel_size=3, stride=2, padding=1),
            nn.BatchNorm1d(cnn_dim), nn.ReLU(),
            nn.AdaptiveAvgPool1d(1),
        )
        self.lstm = nn.LSTM(input_size=cnn_dim, hidden_size=lstm_hidden,
                            num_layers=1, batch_first=True, bidirectional=True, dropout=0)
        lstm_out = lstm_hidden * 2
        tf_layer = nn.TransformerEncoderLayer(
            d_model=lstm_out, nhead=tf_heads, dim_feedforward=lstm_out * 2,
            dropout=dropout, batch_first=True, activation="gelu")
        self.transformer = nn.TransformerEncoder(tf_layer, num_layers=tf_layers)
        self.classifier = nn.Sequential(
            nn.LayerNorm(lstm_out), nn.Dropout(dropout), nn.Linear(lstm_out, n_classes))

    def forward(self, x):
        if x.dim() == 4:
            x = x.squeeze(1)
        B, S, L = x.shape
        x = self.inst_norm(x.permute(0, 2, 1)).permute(0, 2, 1)
        x = self.cnn(x.reshape(B * S, 1, L)).reshape(B, S, -1)
        x, _ = self.lstm(x)
        x = self.transformer(x)
        return self.classifier(x.mean(dim=1))


def softmax(a):
    a = a - a.max(axis=1, keepdims=True)
    e = np.exp(a)
    return e / e.sum(axis=1, keepdims=True)


class ManualTransformerLayer(nn.Module):
    """等价实现 nn.TransformerEncoderLayer(norm_first=False, dropout→eval 失效)。

    torch 2.0.1 的 MultiheadAttention 内部会调用 aten::unflatten，而其 ONNX
    导出器不支持该算子（报 UnsupportedOperatorError）。这里用 reshape/matmul
    重写同一层前向，权重与原层共享，数值等价，导出器可正常转换。
    """

    def __init__(self, layer):
        super().__init__()
        self.linear1 = layer.linear1
        self.linear2 = layer.linear2
        self.norm1 = layer.norm1
        self.norm2 = layer.norm2
        self.in_proj_weight = layer.self_attn.in_proj_weight
        self.in_proj_bias = layer.self_attn.in_proj_bias
        self.out_proj = layer.self_attn.out_proj
        self.nhead = layer.self_attn.num_heads
        self.head_dim = layer.self_attn.head_dim
        self.scale = float(self.head_dim) ** -0.5

    def forward(self, x):  # [B, S, D]
        B, S, D = x.shape
        qkv = torch.nn.functional.linear(x, self.in_proj_weight, self.in_proj_bias)
        q, k, v = qkv.chunk(3, dim=-1)
        q = q.view(B, S, self.nhead, self.head_dim).transpose(1, 2)
        k = k.view(B, S, self.nhead, self.head_dim).transpose(1, 2)
        v = v.view(B, S, self.nhead, self.head_dim).transpose(1, 2)
        attn = torch.softmax(q @ k.transpose(-2, -1) * self.scale, dim=-1)
        out = (attn @ v).transpose(1, 2).contiguous().view(B, S, D)
        out = torch.nn.functional.linear(out, self.out_proj.weight, self.out_proj.bias)
        x = self.norm1(x + out)
        ff = self.linear2(torch.nn.functional.gelu(self.linear1(x)))
        return self.norm2(x + ff)


class ExportDeepNDE(nn.Module):
    """导出用的包装：CNN/LSTM/分类头沿用原模块，Transformer 层换成等价实现。"""

    def __init__(self, model):
        super().__init__()
        self.m = model
        self.tf = ManualTransformerLayer(model.transformer.layers[0])

    def forward(self, x):
        if x.dim() == 4:
            x = x.squeeze(1)
        B, S, L = x.shape
        x = self.m.inst_norm(x.permute(0, 2, 1)).permute(0, 2, 1)
        x = self.m.cnn(x.reshape(B * S, 1, L)).reshape(B, S, -1)
        x, _ = self.m.lstm(x)
        x = self.tf(x)
        return self.m.classifier(x.mean(dim=1))


def export_deep(models_dir, out_path, opset):
    import onnxruntime as ort

    meta = json.load(open(os.path.join(models_dir, DEEP_NAME + ".json"), encoding="utf-8"))
    model = DeepNDEClassifier(n_classes=len(meta["class_names"]))
    model.load_state_dict(torch.load(os.path.join(models_dir, DEEP_NAME + ".pt"),
                                     map_location="cpu"))
    model.eval()
    export_model = ExportDeepNDE(model).eval()

    # 先确认"等价替换"本身没有数值偏差（原模型 vs 包装模型）
    with torch.no_grad():
        x_chk = torch.randn(1, 64, 2000)
        ref_orig = model(x_chk).numpy()
        ref_wrap = export_model(x_chk).numpy()
    wrap_diff = float(np.max(np.abs(ref_orig - ref_wrap)))
    print(f"[deep] wrapper-vs-original max diff = {wrap_diff:.3e}")

    torch.onnx.export(export_model, torch.randn(1, 64, 2000), out_path,
                      opset_version=opset, input_names=["ascan"],
                      output_names=["logits"], do_constant_folding=True)

    sess = ort.InferenceSession(out_path, providers=["CPUExecutionProvider"])
    x = np.random.randn(1, 64, 2000).astype(np.float32)
    with torch.no_grad():
        ref = model(torch.from_numpy(x)).numpy()
    got = sess.run(None, {"ascan": x})[0]
    ldiff = float(np.max(np.abs(ref - got)))
    pdiff = float(np.max(np.abs(softmax(ref) - softmax(got))))
    print(f"[deep] logits max diff = {ldiff:.3e}, softmax max diff = {pdiff:.3e}")
    return meta


def export_rf(models_dir, out_path, opset):
    import joblib
    import onnxruntime as ort
    from skl2onnx import convert_sklearn
    from skl2onnx.common.data_types import FloatTensorType

    meta = json.load(open(os.path.join(models_dir, RF_NAME + ".json"), encoding="utf-8"))
    model = joblib.load(os.path.join(models_dir, RF_NAME + ".pkl"))
    n_features = int(meta["n_features"])

    onx = convert_sklearn(model,
                          initial_types=[("features", FloatTensorType([None, n_features]))],
                          options={id(model): {"zipmap": False}},
                          target_opset=opset)
    with open(out_path, "wb") as f:
        f.write(onx.SerializeToString())

    sess = ort.InferenceSession(out_path, providers=["CPUExecutionProvider"])
    names = [o.name for o in sess.get_outputs()]
    X = np.random.randn(2, n_features).astype(np.float32)
    outs = sess.run(None, {"features": X})
    prob = outs[names.index("probabilities")]
    ref = model.predict_proba(X.astype(np.float64))
    diff = float(np.max(np.abs(ref - prob)))
    print(f"[rf] probabilities max diff = {diff:.3e}; outputs={names}; "
          f"model.classes_={list(model.classes_)}")
    return meta


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--models-dir", default=DEFAULT_MODELS_DIR)
    ap.add_argument("--out-dir", default=os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "ai_models"))
    ap.add_argument("--opset", type=int, default=17)
    args = ap.parse_args()
    os.makedirs(args.out_dir, exist_ok=True)

    dmeta = export_deep(args.models_dir, os.path.join(args.out_dir, "deep.onnx"), args.opset)
    rmeta = export_rf(args.models_dir, os.path.join(args.out_dir, "rf.onnx"), args.opset)

    cfg = {
        "class_names": dmeta["class_names"],
        "class_name_zh": CLASS_NAME_ZH,
        "deep": {"file": "deep.onnx", "input": "ascan", "output": "logits",
                 "frames": 64, "seq_len": 2000, "accuracy": dmeta.get("accuracy")},
        "rf": {"file": "rf.onnx", "input": "features", "output_label": "label",
               "output_prob": "probabilities", "n_features": rmeta["n_features"],
               "n_signal_features": 390, "use_metadata": rmeta.get("use_metadata", True),
               "meta_categories": rmeta.get("meta_categories", {}),
               "class_names": rmeta["class_names"], "accuracy": rmeta.get("accuracy")},
    }
    with open(os.path.join(args.out_dir, "models.json"), "w", encoding="utf-8") as f:
        json.dump(cfg, f, ensure_ascii=False, indent=2)
    print("[done]", args.out_dir, "->", sorted(os.listdir(args.out_dir)))


if __name__ == "__main__":
    main()
