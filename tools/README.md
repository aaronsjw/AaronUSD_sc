# tools — 开发期工具（只在电脑上运行，树莓派不需要 Python）

| 脚本 | 作用 |
|---|---|
| `export_onnx.py` | 从 v5 的 `.pt` / `.pkl` 导出 `ai_models/deep.onnx`、`rf.onnx`、`models.json`，并做数值自检（torch/sklearn ↔ ONNX） |
| `check_onnx_parity.py` | 用 v5 样例 `.nde` 对比 `ai_models/*.onnx` 与 v5 `predict_single_file`（top-1 与概率差） |

## 环境

需要 Python + torch + scikit-learn（本项目使用 v5 的 conda 环境 `cscan_env`，Python 3.10 + torch 2.0.1）：

```powershell
F:\Users\aaron\anaconda3\envs\cscan_env\python.exe -m pip install onnx onnxruntime skl2onnx "numpy<2"
```

## 使用

在项目根目录执行：

```powershell
F:\Users\aaron\anaconda3\envs\cscan_env\python.exe tools\export_onnx.py
F:\Users\aaron\anaconda3\envs\cscan_env\python.exe tools\check_onnx_parity.py
```

## 说明

- 导出时用**等价的 reshape/matmul 实现**替换 Transformer 层前向（torch 2.0.1 的 ONNX 导出器不支持 `aten::unflatten`），权重共享、原模型 vs 替换版输出差为 0。
- 源码默认路径指向 `F:\Learn\learn_torch\test\Mini_myHDF5_v5`，可用 `--models-dir`、`--out-dir`、`--opset` 覆盖。
- 这两个脚本不参与 Qt 程序运行；产物见 `ai_models/`，运行时库见 `onnxruntime/`。
