# ai_models — AI 推理模型产物

C++ 端（ONNX Runtime）直接加载的模型文件，**运行时不依赖 Python**。

## 文件

| 文件 | 大小 | 说明 |
|---|---|---|
| `deep.onnx` | ~3.0 MB | v5 深度模型（CNN + BiLSTM + Transformer，accuracy 0.906）。输入 `ascan` float32 `[1,64,2000]` → 输出 `logits` `[1,5]` |
| `rf.onnx` | ~1.9 MB | v5 随机森林（accuracy 0.879）。输入 `features` float32 `[1,409]` → 输出 `label`、`probabilities` `[1,5]` |
| `models.json` | — | 类别顺序、中文名、RF 的工况 one-hot 类别、输入维度等 |
| `.env` | — | `DEEPSEEK_API_KEY=...`（**不入库**；模板见 `.env.example`） |

类别顺序固定为 `Cp, Db, Dl, OK, Po`；中文映射：OK=好区、Dl=分层、Db=脱粘、Po=孔隙、Cp=耦合不良。

## 输入约定（与 v5 推理代码保持一致）

**深模型：**
1. 取最近 64 条 A 扫拼成 `[64,2000]`（不足补 0，超过截断；列同样补/截到 2000）
2. 整窗 z-score：(x − mean) / (std + 1e-8)
3. softmax 后取 argmax/置信度

**随机森林（409 维）：**
- 390 维信号统计：64 行 × (mean/std/max/min/range/RMS) + 全局 6 维
- 19 维工况 one-hot：`fiber`(4)、`fiberGrade`(6)、`matrixGrade`(5)、`structure`(4)，缺失或训练集外归 `unknown`
- 类别列表见 `models.json > rf.meta_categories`

## 重新生成与验证

在装有 torch/sklearn 的电脑上（v5 的 conda 环境 `cscan_env`）：

```powershell
F:\Users\aaron\anaconda3\envs\cscan_env\python.exe tools\export_onnx.py
F:\Users\aaron\anaconda3\envs\cscan_env\python.exe tools\check_onnx_parity.py
```

已验证：ONNX vs v5——深模型 softmax 差 ~8e-8；真实 `.nde` 上双模型 top-1 完全一致，概率差 <1e-4。
