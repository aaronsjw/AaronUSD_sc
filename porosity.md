# 孔隙率评估功能（超声衰减法）—— 实施方案

- 建档日期：2026-10-13
- 状态：**规划中**（未改任何代码）
- 性质：**新功能** —— 在 A 扫描界面上实时显示复合材料孔隙率 %
- 关联：`bug.md`（缺陷登记）、`todo.md`（其他待办）

---

## 0. 目标与需求（用户原话整理）

1. 波形显示时，勾选 **界波 / 层波 / 底波** 三个复选框；
2. 一个 A 扫描波形通常有**两个峰值**：前一个 = 复合材料**上表面回波**，后一个 = **下表面回波**；用**超声衰减法**给出孔隙率数值；
3. 原理：孔隙散射超声波 → 能量衰减 → 孔隙率越高衰减越大；
4. **界波闸门**套上表面回波、**底波闸门**套下表面回波、**层波闸门**套两者之间的波形；
5. 根据**闸门内波形的峰值**，在**原图例位置（右上角）**&#x5B9E;时显示孔隙率 %。

**已确认的前提（用户回答）**：

- **A**：复合材料有时衰减大/较厚，**没有二次底波** ⇒ 采用 **上表面回波 vs 底面回波**（不做 B1/B2）。
- **B**：闸门内取 **峰值**。
- **C**：已有**批准过的评估曲线**，见第 2 节。

### 0.1 已确认决策（2026-10-13，用户逐条答复）

| # | 问题       | **决定**                                                                                       |
| - | -------- | -------------------------------------------------------------------------------------------- |
| 1 | 基线模式     | **基准件法**。基准取自**同种材料的零孔隙率试块**；若没有，则取**被检零件的好区位置**。                                            |
| 2 | 声速       | **先标定声速**：用千分尺/卡尺量厚度 `d` 并输入，程序按 `c = 2000·d/Δt` 反算并保存；无量具时可直接按材料手输 `c`（误差较大）。               |
| 3 | 材料表      | **四套全录**（M21-复材 / M21-上飞 / BA3602 / QY9611），**QY9611 的 7mm 档跳过**。                            |
| 4 | 显示行数     | **3 行**：`孔隙率 %` / `Δ dB` / `h mm`。                                                           |
| 5 | 论文展开     | **不展开**，只保留第 1 节现状。                                                                          |
| 6 | **变厚度件** | **标定声速后即可测变厚度复合材料**。⇒ 基线升级为 **Δ₀(h) 对多厚度点插值**（≥2 点，PCHIP），见 §3.3 **（2026-10-14 修订：不再假设线性）**。 |

> ⚠️ **由决策 1 推出的硬约束**：批准书的"相对衰减值"定义是**同厚度 0% 试块**之差，  
> 因此 **基准点的厚度必须覆盖被检件的厚度范围**。
>
> - 厚度恒定 ⇒ 单点即可（`Δrel = Δ − Δ₀`）；
> - **变厚度**（决策 6）⇒ 必须在 **≥2 个不同厚度**处采基准，拟合出 `Δ₀(h) = baseA + baseB·h`；
> - 超出基准点 h 区间 ⇒ **外推，必须告警**。

---

## 1. 方法学基础（三份材料对齐后的结论）

### 1.1 核心结论：**用户的方案 = 论文的公式 = 批准书的量**

| 来源                 | 量                       | 形式                       |
| ------------------ | ----------------------- | ------------------------ |
| 用户描述               | 界波幅值 / 底波幅值             | `A_界 / A_底`              |
| 论文 Eq.(2)(3) + 图 9 | `Al = 20·lg(V_f / V_b)` | `V_f`=上表面回波电压，`V_b`=底波电压 |
| 批准书                | "**底波相对衰减值**"（dB）       | 相对**同厚度 0% 试块**的增益差      |

**论文《孔隙对碳纤维增强环氧树脂复合材料超声衰减系数及压缩性能的影响》（复合材料学报，EI）正文（`pdftotext` 提取）**：

```
Af = 20·lg(p0 / pf)         …… (2)   上表面回波衰减（仅一次反射）
Ab = 20·lg(p0 / pb)         …… (3)   底波衰减
Af = Ar(1)                  …… (4)
Ab = At(1) + Ar(2) + At(3) + Ah   …… (5)   透射入+底面反射+透射出+材料衰减
```

**论文图 9 实测（0% 孔隙，逐档增厚）** —— 这张表直接验证了用户的方案：

| h/mm  | V_f/V  | V_b/V  | **Al/dB** | 本人验算 `20·lg(V_f/V_b)` |
| ----- | ------ | ------ | --------- | --------------------- |
| 2.06  | 160.39 | 130.58 | **1.79**  | 1.781 ✓               |
| 3.90  | 158.75 | 70.60  | **7.04**  | 7.036 ✓               |
| 5.02  | 156.33 | 55.65  | **8.97**  | 8.972 ✓               |
| 7.02  | 159.42 | 34.22  | **13.36** | 13.358 ✓              |
| 9.02  | 155.55 | 25.75  | **15.62** | 15.618 ✓              |
| 12.68 | 159.88 | 17.72  | **19.11** | 19.108 ✓              |

**图 9 标注**：`Slope = 1.38 dB/mm`、`Al = 2.43 dB`（零孔基线随厚度增长）。

### 1.2 由上述数据得出的两条硬约束

1. ✅ **`V_f` 在 6 个厚度上几乎恒定（155.5~160.4）** ⇒ **上表面回波可作参考**，用户的思路在物理上成立。
2. ⚠️ **0% 孔隙的 `Al` 也随厚度上升（1.79 → 19.11 dB）** —— 那是树脂/纤维自身的**基线衰减**。  
   ⇒ **孔隙率 P 不能只由 Δ 决定，必须同时考虑厚度 h。**

### 1.3 论文图 10：孔隙率—衰减系数关系

```
α(P) = −0.14 + 0.04·P + 1.08·P²        [dB/mm]，P 单位 %
```

（另一文献，[WCNDT 2008 NDT.net 222](https://www.ndt.net/article/wcndt2008/papers/222.pdf)，CFRP 分段式：  
`α = 1.65 + 1.78·P`（0.03%~0.5%）、`α = 2.5 + 0.15·P²`（0.5%~4.96%）；无孔基准 ≈ 1.60 dB/mm；临界点 ≈ 1.5%；相对误差多 < 25%。）

### 1.4 批准书里定义的方法（**要照抄的口径**）

- 仪器 **700M** + 探头 **FJ-1（收发）**，5 MHz ±10%，晶片 ⌀9.0 mm，单周特性 ≯2
- 焦距 50 mm ±10%、焦点直径 2.1 mm、扫描间距 ≯2 mm、扫描速度 ≯100 mm/s
- 指标 = "**底波 80% 增益 dB**"：把底波调到 **80% 屏高**所需的增益
- **相对衰减值 = 该试块增益 − 同厚度 0% 试块增益**
- **材料声速 3000 m/s**（`M21孔隙率曲线（上飞+复材）.xlsx` 的"上飞" sheet 顶部注明）
- 材料：**GW800G/BA9918E（BA3602）**、**ZT7H/QY9611**
- 工艺规范：`Q/ZHFC 8109`、`Q/ZHFC JT ZN45`

### 1.5 MUT-1 V2021.10.01 逆向 —— **独立验证 + 对照**（2026-10-14）

> 来源：`MUT-1孔隙率功能逆向分析报告.md`（静态逆向）、`porosity.py`（参考实现）
> 目标程序：`E:\MyCode\超声孔隙率\MUT-1\MUT-1 V2021.10.01.exe`（PE32 / VC6 MFC Debug / MD5 `af7d57e8…`）
> 逆向 VA 基准：ImageBase `0x400000`

#### 1.5.1 ⭐ 核心公式**逐字一致** —— 本方案获独立验证

MUT-1 实测（报告 §5.1/§5.2，`porosity.py:47`）：

```
att = 20 · log10( K0 × IW / BW ) − K1
```

本方案 §3.1 第 1 步：`Δ = 20 · lg(A_界 / A_底)`

⇒ **同一个式子**（K0=1、K1=0 时逐字相同）。MUT-1 是**商业软件**，其逆向结果与本方案
**独立重合** ⇒ 界波/底波比值法**得到验证**。
且 MUT-1 **只用 2 个闸门**（IW 界波 / BW 底波），**不依赖二次底波** ⇒ 印证 §0 决策 A。

#### 1.5.2 全链路对照

| 环节 | MUT-1 | 本方案 | 评价 |
| --- | --- | --- | --- |
| 闸门取值 | `(min+max)/2` 峰谷中值 | `\|y\|max` 峰值 | ⚠️ 见 1.5.5 |
| 相对衰减 | `20·lg(K0·IW/BW) − K1` | `20·lg(A_界/A_底)` | **一致** |
| 基线 | **常数 `K1`** | `Δ₀(h)` 插值 | **本方案更强** |
| 厚度 | **不显式算**，用 `A0` | `h = c·Δt/2000` 每点实测 | **本方案更强** |
| 归一化 | `q = att/(2·A0)` ≈ α [dB/mm] | `Δrel = Δ − Δ₀(h)` | 路线不同 |
| P 映射 | **两段线性**(Stone&Clarke) + MF | 二维插值 `(h,Δrel)→P` | 本方案更细 |
| 修正项 | `MF = c0·A0² + c1·A0^1.5 + a2·A0 + a3·A0 + a4` | — | **可吸收 → P5** |
| 阈值/入库 | `voidcontent.txt` / `VoidAndThickness.txt` | §5 的 P4 | **可吸收列格式** |

**结论：MUT-1 ⊂ 本方案。** 它是「**固定厚度 + 单一标定关系**」的简化版；
本方案是「**变厚度 + 材料库**」的完整版。
MUT-1 的「两段线性」与本方案 `PoroCurve::pAt()` 的**档内线性插值**是同一模型形式。

#### 1.5.3 ⚠️ `A0` = 「反射体标准厚度(mm)」，**必须等于被检件厚度**

- 报告 §3 抓到界面字符串 **`反射体标准厚度(mm)输入不正确！！！`**（VA `0x44600C`）
- 量纲：`q = att/(2·A0)` ⇒ **只有 `A0 = 实际厚度 h` 时，`q` 才等于衰减系数 α**

⇒ **MUT-1 是单厚度仪器**：换厚度必须重标 `A0`。
本方案已用 §3.1 第 3 步 `h = c·Δt/2000` **自动测厚**，天然支持变厚度 ⇒ **实质优势，不可退回**。

#### 1.5.4 ❌ 硬编码常数**不可照抄**

`K0=2.4 / K1=2.66 / 0.57 / 0.15 / 1.5 / 0.5` 来自 MUT-1 的**那台设备 + 那个探头 + 那个材料**
（报告 §12 亦自注"需用已知孔隙率试样反算验证"）。

代入默认值验算（A0 = 10）：

```
att = Δ + 4.94
Vc  = 0.0285·Δ + 0.291        ⇒  Δ = 0 时 Vc = 0.29 %（应为 0）
```

⇒ 未标定的默认常数**算出的值就是错的**。
**本方案用自己的标定数据（§2 的 4 套批准书曲线），信息量严格大于 MUT-1 的一组通用常数。**

#### 1.5.5 闸门取值：`(min+max)/2` **不适用于本方案**

本方案 A-scan 是**有符号原始波形**（§4.2 `_gatePeak` 需 `std::fabs(y[i])`），
`(min+max)/2` 在对称双极性信号上 **≈ 0**，会把幅值算没。

MUT-1 的 `imgBuf` 应是**已检波/包络**图（min ≈ 0 ⇒ `(min+max)/2` 退化为 `峰/2`，等价于峰值）。

⇒ **本方案保持 `|y|max`（或 RMS）**，不采用 MUT-1 的峰谷中值。

#### 1.5.6 吸收清单（**不新增"MUT-1 模式"**，能力已被覆盖）

| 吸收项 | 落到 |
| --- | --- |
| ① 参数化 + 可标定面板 | **材料库**（W1）|
| ② 阈值过滤 + 结果落盘，**抄其列格式** `No./Vc/H/Iw/Lw/Bw` | §5 的 **P4** |
| ③ MF 多项式修正（可选后修正）| §5 的 **P5** |

> 对应关系：MUT-1 的 `K1` ≡ 本方案 `Δ₀` 的**常数特例**；MUT-1 的 `A0` ≡ 本方案 `h`（但本方案**逐点实测**）。

---

## 2. 标定数据（**已从批准书/曲线表提取，可直接录入程序**）

### 2.1 「M21」两套 —— 来源 `E:\Work\课题\2021年\相控阵与孔隙率\与上飞的孔隙率联合曲线\M21孔隙率曲线（上飞+复材）.xlsx` → sheet `复材`

单元格值 = **相对衰减值 Δ (dB)**

**M21 - 复材**

| h \ P   | 1.0% | 1.5% | 2.0% |
| ------- | ---- | ---- | ---- |
| 2 mm    | 5    | 7    | 12.3 |
| 5 mm    | 10.8 | 17   | 24.3 |
| 7 mm    | 18.2 | 29   | —    |
| 9 mm    | 23   | 37   | —    |
| 12.5 mm | 43   | —    | —    |

**M21 - 上飞**

| h \ P | 1.0% | 1.5% | 2.0% |
| ----- | ---- | ---- | ---- |
| 2 mm  | 6    | 10   | 15   |
| 4 mm  | 9    | 14   | 20   |
| 6 mm  | 12.2 | 19.6 | 26   |
| 8 mm  | 17.9 | 29   | —    |
| 12 mm | 34   | —    | —    |

> xlsx 另有 `2mm / 5mm / 7mm / 9mm / 12.5mm` 五个 sheet，含 20 次重复测量原始值、均值、"底波幅值→dB"换算列。需要逐点原始数据时可重新提取。

### 2.2 BA3602（GW800G/BA9918E）—— 来源 `30——孔隙率评估曲线批准书——BA3602.docx`

格式：`Δ(dB) → P(%)`（Δ=0 即该厚度的 0% 试块）

| h       | 标定点 |           |           |              |           |           |           |
| ------- | --- | --------- | --------- | ------------ | --------- | --------- | --------- |
| 1 mm    | 0→0 | 5.5→1.26  | 7.6→1.53  | 15.0→2.08    |           |           |           |
| 3 mm    | 0→0 | 6.8→0.82  | 8.3→1.01  | 9.5→1.08     | 12.3→1.32 | 17.9→1.69 | 24.3→2.89 |
| 5 mm    | 0→0 | 10.7→0.53 | 15.5→1.10 | 30.8→2.31    |           |           |           |
| 7 mm    | 0→0 | 26.5→1.06 | 34.5→1.61 | 41.4→2.30    |           |           |           |
| 9 mm    | 0→0 | 32.9→1.04 | 49.6→2.33 |              |           |           |           |
| 12.5 mm | 0→0 | 30.3→0.67 | 50.4→1.26 | （底波不可见→2.87） |           |           |           |

（原始"底波80%增益dB"均值：1mm 55.0/60.5/62.6/70.0；3mm 57.2/64.0/65.5/66.8/69.5/75.1/81.5；5mm 61.4/72.2/77.0/88.1；7mm 66.1/92.6/100.6/107.5；9mm 70.1/103.0/119.7；12.5mm 74.1/104.4/124.6。）

### 2.3 QY9611（ZT7H/QY9611）—— 来源 `31——孔隙率评估曲线批准书——QY9611.docx`

| h       | 标定点                                             |            |             |             |
| ------- | ----------------------------------------------- | ---------- | ----------- | ----------- |
| 1 mm    | 0→0                                             | 1.0→1.11   | 2.75→1.95   | 3.4→2.66    |
| 3 mm    | 0→0                                             | 4.95→1.22  | 11.1→2.85   |             |
| 5 mm    | 0→0                                             | 7.0→1.24   | 17.175→2.70 | 17.425→2.80 |
| 7 mm    | ⚠️ **数据残缺**（均值行 0/11.65/20.6 与增益对不上，"相对衰减值"行空白） |            |             |             |
| 9 mm    | 0→0                                             | 13.95→1.44 | 23.775→3.00 |             |
| 12.5 mm | 0→0                                             | 13.0→1.20  | 28.875→2.50 | 30.0→3.20   |

---

## 3. 算法设计

### 3.1 主流程（每帧）

```
输入：界波闸门内 峰值 A_界 及其时刻 t_界
      底波闸门内 峰值 A_底 及其时刻 t_底
      材料（决定声速 c 与标定表）

1.  Δ      = 20·lg(A_界 / A_底)                [dB]     ← 用户的公式 = 论文 Al
2.  Δt     = t_底 − t_界                        [µs]
3.  h      = c(已标定) · Δt / 2000             [mm]     ← ★ 自动测厚
4.  Δrel   = Δ − Δ0(同厚度基准，见 3.3)         [dB]     ← 扣基线
5.  P      = 二维插值(材料, h, Δrel)            [%]      ← 见 3.6
6.  EMA 平滑 → 显示
```

`c = 3000 m/s` 时：**`h[mm] = 1.5 · Δt[µs]`**。  
例：`Δt = 1.37 µs ⇒ h = 2.06 mm` ✓（与论文图 9 首行吻合）

### 3.2 **Δ 与硬件增益无关**（重要工程优势）

`Δ` 是两个幅值的**比值**，`A_界` 与 `A_底` 走同一条接收链 ⇒ **改 dB 增益，Δ 不变**。

⇒ 标定/基准可在**任意增益**下采集，**不必**像 700M 那样"调到 80% 屏高"再读数。

⚠️ **代价**：要求 `A_界`、`A_底` **都不在限幅区**（12 位，满量程 ±2048）。必须加限幅检测，见 3.5。

### 3.3 基线 —— **Δ₀(h) 由标定点插值**（决策 1 + 决策 6；**2026-10-14 修订**）

> ⚠️ **修订**：v1 曾假设 `Δ₀(h)` **线性**。**该假设已被证伪** ——  
> 论文图 9 的 0% 数据（h = 2.06→12.68 mm）做线性回归，残差达 **±1.9 dB**  
> （薄端 Δ=1.79 dB 处相对误差 >100%）。  
> 2012 阶梯试块数据在 dB 域**较接近**线性，但**不可推广**。  
> ⇒ **不再假设任何解析形式，改为对标定点插值。**

**为什么 Δ(h) 一般非线性**：`Δ = 20·lg(A_界/A_底)` 是**总衰减**(dB)，  
≈ `2·α·h + 常数`（`α` 为**衰减系数** dB/mm）。文献（碳布/环氧层合板）：

```
α(h) = c / (a·h + b) + d        ← 孔隙率固定时，α 随 h 增大而【减小】
```

物理原因：① 薄件前后表面多次反射相互干涉 ⇒ 表观 α 偏高；② 孔隙散射的统计平均在薄件里未充分体现；  
③ 层合板层间界面在薄件里相对贡献更大。  
⇒ **α 非线性 ⇒ Δ(h) = 2h·α(h) 一般非线性**（只有 α 恰为常数时 Δ 才线性 —— 2012 阶梯试块即此种）。

**做法（v2）**

| 环节                | 决定                                                         |
| ----------------- | ---------------------------------------------------------- |
| 存储                | 保留**离散标定点** `basePts = [(h₁,Δ₁) … (h_n,Δ_n)]`              |
| 取值                | `Δ₀(h)` = **对 basePts 插值**（默认 **PCHIP 单调三次**；单点/退化时等价分段线性） |
| 外推                | **禁止**：h ∉ [h_min, h_max] ⇒ 判超范围（§3.5）                     |
| 线性拟合              | **只作"参考趋势线"显示**（虚线 + slope dB/mm），**不参与计算**                |
| 有理式 `c/(a·h+b)+d` | **可选，P2**（4 参数非线性迭代，需 ≥5 点）                                |

**为什么用 PCHIP 而不是直线 / 多项式 / 三次样条**

- **过点**：标定厚度处**零插值误差**；
- **单调**：不振荡、不过冲 ⇒ 不会把 `Δ₀` 算成负数或非物理值（三次样条会过冲）；
- **兼容线性**：数据若真线性，PCHIP 自动退化成一条直线；
- **无参数**：标定点本身就是模型，不需要拟合。

> 原（已废弃）形式：`Δrel(h) = Δ − Δ₀(h)`，`Δ₀(h) = baseA + baseB·h`。  
> `Δrel` 的定义**不变**，**只改 Δ₀ 的取法**。

**Δ₀(h) 的采样点来源**（用户指定，按顺序尝试）：

| 来源             | 操作                                       | 适用        |
| -------------- | ---------------------------------------- | --------- |
| **① 同材料零孔试块**  | 探头放到 0% 试块上 → 按「采基准」，**在 2~3 个不同厚度各采一次** | 有标准件时（最准） |
| **② 被检件的好区位置** | 探头移到该件**已知无缺陷、且厚度不同**的几处 → 各按一次「采基准」     | 无标准件时的兜底  |

> ⚠️ **硬约束**：**采基准点的厚度必须覆盖被检件的厚度范围**。
>
> - 单点 ⇒ 只在**该厚度附近**有效（插值退化为常数），变厚度件会偏；
> - ≥2 点 ⇒ 插值出 `Δ₀(h)`，**在 [h_min, h_max] 内**任意厚度都可用；
> - 超出 [h_min, h_max] ⇒ **不外推，判超范围**。

**采基准的操作流程**（可重复）：

```
1. 探头放到 0% 试块（或好区）某厚度处
2. 确认界/底闸门已套住回波（否则当前帧无效，拒绝采样）
3. 按「采基准」→ 程序记录 (h_当前, Δ_当前) 到该材料的基准点表
4. 换一个厚度，重复 1~3（点越多、覆盖越宽越好；**变厚度件至少 2 点**）
5. 程序**按 h 升序重排 basePts 并建插值表**，写回材料库；
   同时画一条**线性参考趋势线**（虚线，仅显示"线性程度"，不参与计算）
```

**实现要点**：

- 「采基准」是**可随时重按、可多次**的动作（换件、重新耦合后重采），不是一次性设置；
- 每次采样都要过 3.5 的守卫（无效帧不许采）；
- 界面要**列出已采的基准点及拟合直线**，让操作者看出覆盖的 h 范围是否够；
- 界面提示：**"基准应取自无孔件/好区；变厚度件请在 ≥2 个厚度处各采一次"**。

> 💡 **变厚度的完整链条**：`标定声速`(3.4) 让每一点的 h 都算得对 → `Δ₀(h)` 拟合让每一点的基线都扣得对 → **变厚度件的孔隙率才能逐点评估**。两者缺一不可。

### 3.4 声速标定（决策 2）

声速 `c` 决定自动测厚，必须**先标定**：

```
界面输入：已知厚度 d [mm]（千分尺/卡尺实测）
            ↓
程序读取当前帧：Δt = t_底 − t_界   [µs]（两闸门内峰值时刻之差）
            ↓
反算声速：c = 2000 · d / Δt        [m/s]      ← 往返，故系数是 2000
            ↓
合理性校验：1000 ≤ c ≤ 10000 m/s，否则拒绝并提示"闸门可能未套住回波"
            ↓
存入该材料（settings.ini）
```

**无量具时的兜底**：直接按材料手输 `c`（CFRP ≈ 2900~3100，GFRP ≈ 2700，批准书用 **3000**）。

**此后**：`h[mm] = c · Δt[µs] / 2000`（`c=3000` 时即 `h = 1.5·Δt`）。

> ⚠️ 标定用的那一帧，**必须两个闸门都已正确套住上/下表面回波**；否则算出的 `c` 离谱。  
> 界面上把标定出的 `c` 显示出来，操作者可一眼看出对不对。

### 3.5 守卫条件（任一不满足 ⇒ 显示 `--`）

- `A_界 < 1` 或 `A_底 < 1`（闸门没框住 / 无回波）
- `A_界 ≥ 0.995·FS` 或 `A_底 ≥ 0.995·FS`（**限幅**，比值失真）
- `Δt ≤ 0`（时刻顺序异常）
- 未采基准（`hasBaseline == false`）⇒ 只显示 `Δ` 与 `h`，孔隙率显示 `--`
- `h` 或 `Δrel` **超出标定表范围**（**不外推**，见 3.6）

### 3.6 二维插值

材料定后，标定表是 `(h, Δrel) → P`：

1. h 方向：按档位**分段线性**（档位如 2/5/7/9/12.5 mm）；**h 超出 `[h_min, h_max]` 直接判超范围**
2. Δrel 方向：档内**线性插值**；`Δrel` 超出该档点集端点 ⇒ 该档无效
3. 若夹住 h 的两档只有一档有效 ⇒ 用它；两档都无效 ⇒ 返回 false

---

## 4. 代码规格（`文件:行`）

### 4.1 `mainwindow.h` 新增


```cpp
    /*** 孔隙率评估（超声衰减法） ***/
private:
    enum PoroState { PoroOk, PoroNoBaseline, PoroNoEcho, PoroClipped, PoroOutOfRange };

    struct PoroCurve {                       // 一个材料的一个厚度档
        double h = 0.0;                      // mm
        QVector<QPointF> pts;                // (Δrel dB, P %)，首点恒为 (0,0)
    };
    struct PoroMaterial {
        QString name;                        // "M21-复材" / "BA3602" ...
        double  soundSpeed = 3000.0;         // m/s（由「标定声速」或手输得到）
        QVector<PoroCurve> curves;           // 按 h 升序

        // 零孔基线 —— 离散标定点 + 插值（§3.3 v2：不再假设线性）
        QVector<QPointF>  basePts;           // (h mm, Δ dB)，按 h 升序
        bool    hasBaseline = false;         // basePts.size() >= 1
        double  baseA = 0.0, baseB = 0.0;    // ⚠️ 仅"参考趋势线"显示用，不参与计算

        // Δ₀(h)：对 basePts 做 PCHIP/分段线性插值；h 越界 ⇒ 返回 false（不外推）
        bool    delta0At(double h, double& d0) const;
    };

    bool   m_poroEnabled = false;
    int    m_poroMaterialIdx = 0;
    QVector<PoroMaterial> m_poroMaterials;
    double m_poroSmooth = 0.0;               // EMA 平滑值
    double m_poroDelta = 0.0;                // 最近一帧 Δ (dB)
    double m_poroH = 0.0;                    // 最近一帧 h (mm)
    double m_poroDt_us = 0.0;                // 最近一帧 Δt (µs) —— 供声速标定取用
    bool   m_poroValid = false;
    PoroState m_poroState = PoroNoEcho;      // 最近一帧状态，供显示原因
    QCPItemText *m_porosityText = nullptr;   // 右上角实时数值

private:
    double _gatePeak(const QVector<double>& x, const QVector<double>& y,
                     WaveGate* gate, double* tOut = nullptr) const;
    PoroState _evaluatePorosity(const QVector<double>& x, const QVector<double>& y,
                                double& delta, double& h, double& P);   // 非 const：写 m_poroDt_us
    bool   _interpCurve(const PoroMaterial& mat, double h, double drel, double& P) const;
    void   _sortAndFitBase(PoroMaterial& mat); // ★ 排序 basePts + 建插值表（趋势线拟合仅供显示）
    void   _updatePorosityDisplay();
    void   _loadPorosityCurves();            // 读 settings.ini
    void   _savePorosityCurves() const;      // 写 settings.ini（声速/基准变化时）

private slots:
    void on_pushButton_poroCaptureBase_clicked();   // 「采基准」→ 追加 (h,Δ) 点并拟合 Δ₀(h)
    void on_pushButton_poroClearBase_clicked();     // 「清基准」
    void on_pushButton_poroCalibSpeed_clicked();    // 「标定声速」→ 由 d 反算 c
```

### 4.2 `_gatePeak` —— **自己扫，不要用 `valueRange`**

```cpp
double MainWindow::_gatePeak(const QVector<double>& x, const QVector<double>& y,
                             WaveGate* gate, double* tOut) const
{
    if(!gate) return 0.0;
    double lo = gate->start->key(), hi = gate->end->key();
    if(lo > hi) std::swap(lo, hi);                  // 闸门顺序未定义，必须 swap
    double peak = 0.0, tPeak = 0.0;
    for(int i = 0; i < x.size(); ++i)
    {
        if(x[i] < lo || x[i] > hi) continue;
        const double a = std::fabs(y[i]);           // 12 位补码有正负 ⇒ 取 |y|
        if(a > peak) { peak = a; tPeak = x[i]; }
    }
    if(tOut) *tOut = tPeak;
    return peak;
}
```

> ⚠️ **不要复用 `_refreshWaveGate`（`mainwindow.cpp:830-877`）里的 `valueRange(..., keyRange, ...)`**：  
> `qcustomplot.h:3197/3203` 显示 `keyRange.upper = std::distance(itBegin, it)` —— 它是  
> **相对闸门起点的偏移**，且 `inRange.lower` 与采样点不对齐 ⇒ **±1 采样点误差**。  
> 取峰值必须自己扫 `data`。

### 4.3 `_evaluatePorosity`（返回状态，便于界面给出"为什么是 --"）

```cpp
MainWindow::PoroState MainWindow::_evaluatePorosity(const QVector<double>& x,
                                                    const QVector<double>& y,
                                                    double& delta, double& h, double& P)
{
    const PoroMaterial& mat = m_poroMaterials[m_poroMaterialIdx];
    const double FS = 2048.0;                             // 12 位满量程
    double tF = 0.0, tB = 0.0;
    const double AF = _gatePeak(x, y, m_Fwave, &tF);      // 界波峰值 + 时刻
    const double AB = _gatePeak(x, y, m_Bwave, &tB);      // 底波峰值 + 时刻

    if(AF < 1.0 || AB < 1.0)              return PoroNoEcho;     // 闸门没框住/无回波
    if(AF >= FS*0.995 || AB >= FS*0.995)  return PoroClipped;    // 限幅 ⇒ 比值失效

    delta = 20.0 * std::log10(AF / AB);                  // 用户的公式 = 论文 Al

    const double dt = tB - tF;                           // Δt
    m_poroDt_us = dt;                                    // 供「标定声速」取用
    h = mat.soundSpeed * dt / 2000.0;                    // 自动测厚
    if(h <= 0.0)                          return PoroNoEcho;

    if(!mat.hasBaseline)                  return PoroNoBaseline; // 未采基准 ⇒ 只显示 Δ/h
    double d0 = 0.0;
    if(!mat.delta0At(h, d0))              return PoroOutOfRange; // ★ 基线插值越界，不外推（§3.3 v2）
    const double drel = delta - d0;                              // ★ 按本点厚度扣基线
    if(!_interpCurve(mat, h, drel, P))    return PoroOutOfRange;
    return PoroOk;
}
```

### 4.4 挂在 `_displayData()`（`mainwindow.cpp:724 setData` 之后、`:726 replot()` 之前）

```cpp
    if(m_poroEnabled && ui->checkBox_Fwave->isChecked() && ui->checkBox_Bwave->isChecked())
    {
        double d = 0.0, h = 0.0, p = 0.0;
        const PoroState st = _evaluatePorosity(x, data, d, h, p);
        m_poroValid = (st == PoroOk);
        m_poroState = st;                                 // 供 _updatePorosityDisplay 显示原因
        if(st != PoroNoEcho && st != PoroClipped)
        {
            m_poroDelta = d;
            m_poroH = h;
        }
        if(st == PoroOk)
            m_poroSmooth = m_poroSmooth*0.85 + p*0.15;    // EMA 平滑，防数字乱跳
        _updatePorosityDisplay();
    }
```

### 4.5 显示（图例原位 → 右上角；**3 行**，决策 4）

`setupPlot()` 中图例段（`mainwindow.cpp:403-411`）之后新增。

> 注：`mainwindow.cpp:406` 图例已改为 `setVisible(false)`，右上角是空的。

```cpp
    m_porosityText = new QCPItemText(ui->plot);
    m_porosityText->setLayer("overlay");
    m_porosityText->position->setType(QCPItemPosition::ptAxisRectRatio);
    m_porosityText->setPositionAlignment(Qt::AlignTop | Qt::AlignRight);
    m_porosityText->position->setCoords(1.0, 0.0);        // 轴矩形右上角，缩放/平移跟随
    m_porosityText->setTextAlignment(Qt::AlignRight);
    m_porosityText->setPadding(QMargins(6,4,4,4));
    m_porosityText->setBrush(QBrush(QColor(0,0,0,160)));  // 半透明底，压在波形上也看得清
    m_porosityText->setColor(gui_colors[2]);
    m_porosityText->setVisible(false);
```

`_updatePorosityDisplay()` 的文本规则（**第 1 行随状态变化**）：

| `m_poroState`    | 第 1 行                           | 第 2/3 行                   |
| ---------------- | ------------------------------- | ------------------------- |
| `PoroOk`         | `孔隙率  1.23 %`（用 `m_poroSmooth`） | `Δ 8.45 dB` / `h 5.02 mm` |
| `PoroNoBaseline` | `孔隙率  --(未采基准)`                 | 照显                        |
| `PoroNoEcho`     | `孔隙率  --(无回波)`                  | `--` / `--`               |
| `PoroClipped`    | `孔隙率  --(信号限幅)`                 | `--` / `--`               |
| `PoroOutOfRange` | `孔隙率  --(超出标定范围)`               | 照显                        |
| `!m_poroEnabled` | 整体 `setVisible(false)`          | —                         |

```cpp
void MainWindow::_updatePorosityDisplay()
{
    if(!m_porosityText) return;
    if(!m_poroEnabled) { m_porosityText->setVisible(false); return; }
    m_porosityText->setVisible(true);

    QString p1;
    switch(m_poroState)
    {
    case PoroOk:         p1 = QStringLiteral("孔隙率  %1 %").arg(m_poroSmooth, 0, 'f', 2); break;
    case PoroNoBaseline: p1 = QStringLiteral("孔隙率  --(未采基准)"); break;
    case PoroNoEcho:     p1 = QStringLiteral("孔隙率  --(无回波)");   break;
    case PoroClipped:    p1 = QStringLiteral("孔隙率  --(信号限幅)"); break;
    case PoroOutOfRange: p1 = QStringLiteral("孔隙率  --(超出标定范围)"); break;
    }
    if(m_poroState == PoroNoEcho || m_poroState == PoroClipped)
    {
        m_porosityText->setText(p1 + QStringLiteral("\nΔ --\nh --"));
    }
    else
    {
        m_porosityText->setText(
            p1
            + QStringLiteral("\nΔ %1 dB").arg(m_poroDelta, 0, 'f', 2)
            + QStringLiteral("\nh %1 mm").arg(m_poroH,    0, 'f', 2));
    }
}
```

### 4.6 `_interpCurve` —— `(h, Δrel) → P` 二维插值

```cpp
bool MainWindow::_interpCurve(const PoroMaterial& mat, double h, double drel, double& P) const
{
    const int n = mat.curves.size();
    if(n == 0) return false;
    if(h < mat.curves.first().h || h > mat.curves.last().h) return false;   // 不外推

    // 档内：Δrel → P 线性插值；Δrel 超该档点集端点则判该档无效
    auto inCurve = [](const PoroCurve& c, double x, bool& ok) -> double {
        ok = false;
        if(c.pts.size() < 2) return 0.0;
        if(x < c.pts.first().x() || x > c.pts.last().x()) return 0.0;
        for(int i = 0; i + 1 < c.pts.size(); ++i) {
            if(x <= c.pts[i+1].x()) {
                const double x0 = c.pts[i].x(),   y0 = c.pts[i].y();
                const double x1 = c.pts[i+1].x(), y1 = c.pts[i+1].y();
                ok = true;
                return (x1 > x0) ? (y0 + (y1 - y0) * (x - x0) / (x1 - x0)) : y0;
            }
        }
        return 0.0;
    };

    // 找夹住 h 的两档（curves 按 h 升序）
    int j = 0;
    while(j + 1 < n && mat.curves[j+1].h < h) ++j;

    if(n == 1 || mat.curves[j].h == h) {                 // 正好命中某档
        bool ok = false; P = inCurve(mat.curves[j], drel, ok); return ok;
    }

    bool ok0 = false, ok1 = false;
    const double p0 = inCurve(mat.curves[j],   drel, ok0);
    const double p1 = inCurve(mat.curves[j+1], drel, ok1);
    if(!ok0 && !ok1) return false;                        // 两档都超范围
    if(!ok0) { P = p1; return true; }
    if(!ok1) { P = p0; return true; }

    const double h0 = mat.curves[j].h, h1 = mat.curves[j+1].h;
    P = (h1 > h0) ? (p0 + (p1 - p0) * (h - h0) / (h1 - h0)) : p0;
    return true;
}
```

### 4.7 三个动作槽

```cpp
// ① 「采基准」：把当前帧的 (h, Δ) 追加为该材料的基准点，并重拟合 Δ₀(h)
//     可重复按（在不同厚度各采一次）—— 变厚度件必须 ≥2 点
void MainWindow::on_pushButton_poroCaptureBase_clicked()
{
    if(m_poroState == PoroNoEcho || m_poroState == PoroClipped)
    {
        QMessageBox::warning(this, QStringLiteral("采基准失败"),
            QStringLiteral("当前波形无效（无回波或信号限幅），请先确认界波/底波闸门已套住回波。"));
        return;
    }
    PoroMaterial& mat = m_poroMaterials[m_poroMaterialIdx];

    mat.basePts.append(QPointF(m_poroH, m_poroDelta));   // ★ 记录 (h, Δ)
    _fitBaseline(mat);
    _savePorosityCurves();

    QString msg = QStringLiteral("已采基准点：h = %1 mm, Δ = %2 dB")
                      .arg(m_poroH, 0, 'f', 2).arg(m_poroDelta, 0, 'f', 2);
    if(mat.basePts.size() < 2)
        msg += QStringLiteral("\n⚠️ 只有 1 个点 ⇒ 仅在该厚度附近有效。\n"
                              "变厚度件请换一个厚度再采一次。");
    else
        msg += QStringLiteral("\n拟合 Δ₀(h) = %1 + %2·h（已用 %3 点，覆盖 h ∈ [%4, %5] mm）")
                   .arg(mat.baseA, 0, 'f', 2).arg(mat.baseB, 0, 'f', 3)
                   .arg(mat.basePts.size())
                   .arg(mat.basePts.first().x(), 0, 'f', 2)
                   .arg(mat.basePts.last().x(),  0, 'f', 2);
    QMessageBox::information(this, QStringLiteral("采基准完成"), msg);
}

// ② 「清基准」：清空该材料的基准点（换材料/换件时用）
void MainWindow::on_pushButton_poroClearBase_clicked()
{
    PoroMaterial& mat = m_poroMaterials[m_poroMaterialIdx];
    mat.basePts.clear(); mat.baseA = mat.baseB = 0.0; mat.hasBaseline = false;
    _savePorosityCurves();
}

// ③ 「标定声速」：由 已知厚度 d 与当前 Δt 反算 c
void MainWindow::on_pushButton_poroCalibSpeed_clicked()
{
    const double d = ui->dSpinBox_poroThickness->value();      // mm，操作者用卡尺实测
    if(d <= 0.0 || m_poroDt_us <= 0.0)
    {
        QMessageBox::warning(this, QStringLiteral("标定失败"),
            QStringLiteral("请先输入实测厚度，并确认界波/底波闸门已套住回波。"));
        return;
    }
    const double c = 2000.0 * d / m_poroDt_us;                  // m/s
    if(c < 1000.0 || c > 10000.0)                               // ★ 合理性校验
    {
        QMessageBox::warning(this, QStringLiteral("标定失败"),
            QStringLiteral("算出的声速 %1 m/s 不合理（应在 1000~10000）。\n"
                           "多半是闸门没套住上/下表面回波，请检查后重试。").arg(c, 0, 'f', 0));
        return;
    }
    PoroMaterial& mat = m_poroMaterials[m_poroMaterialIdx];
    mat.soundSpeed = c;
    _savePorosityCurves();
    QMessageBox::information(this, QStringLiteral("标定完成"),
        QStringLiteral("%1：声速 = %2 m/s（厚度 %3 mm / Δt %4 µs）")
            .arg(mat.name).arg(c, 0, 'f', 0).arg(d, 0, 'f', 3).arg(m_poroDt_us, 0, 'f', 3));
}
```


**`_sortAndFitBase` —— 排序 basePts 建插值表；线性拟合仅供显示（§3.3 v2）**

```cpp
void MainWindow::_sortAndFitBase(PoroMaterial& mat)
{
    const int n = mat.basePts.size();
    if(n == 0) { mat.hasBaseline = false; mat.baseA = mat.baseB = 0.0; return; }

    std::sort(mat.basePts.begin(), mat.basePts.end(),
              [](const QPointF& a, const QPointF& b){ return a.x() < b.x(); });

    // 参考趋势线（最小二乘）—— 仅用于显示"线性程度"，【不参与 Δrel 计算】
    if(n == 1) { mat.baseA = mat.basePts[0].y(); mat.baseB = 0.0; }
    else
    {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for(const QPointF& p : mat.basePts){ sx += p.x(); sy += p.y(); sxx += p.x()*p.x(); sxy += p.x()*p.y(); }
        const double den = n*sxx - sx*sx;
        if(std::fabs(den) < 1e-9) { mat.baseA = sy/n; mat.baseB = 0.0; }
        else { mat.baseB = (n*sxy - sx*sy)/den; mat.baseA = (sy - mat.baseB*sx)/n; }
    }
    mat.hasBaseline = true;      // 真实取值走 delta0At() 的 PCHIP 插值
}
```

> `PoroMaterial::delta0At(h, d0)`：对 `basePts` 做 **PCHIP 单调三次插值**（n=1 ⇒ 常数；n=2 ⇒ 直线；  
> 数据线性时自动退化为直线）。**h 越界返回 false**。PCHIP 约 30 行，实现要点：  
> 单调区间上斜率用加权调和平均 `d_i = (w1+w2) / (w1/δ_{i-1} + w2/δ_i)`，端点用单侧差分。

### 4.8 界面控件（需新增，放 `tab_sample` 内或新建 tab，你定）

| 控件                           | 类型             | 作用                                      |
| ---------------------------- | -------------- | --------------------------------------- |
| `checkBox_poroEnable`        | QCheckBox      | 启用孔隙率评估                                 |
| `comboBox_poroMaterial`      | QComboBox      | 材料选择（M21-复材 / M21-上飞 / BA3602 / QY9611） |
| `dSpinBox_poroThickness`     | QDoubleSpinBox | 实测厚度 d (mm)，供标定声速                       |
| `pushButton_poroCalibSpeed`  | QPushButton    | 标定声速                                    |
| `label_poroSoundSpeed`       | QLabel         | 显示当前声速 (m/s)，可点击改写                      |
| `pushButton_poroCaptureBase` | QPushButton    | 采基准（可多次，不同厚度各一次）                        |
| `pushButton_poroClearBase`   | QPushButton    | 清空该材料的基准点                               |
| `label_poroBaseline`         | QLabel         | 显示 `Δ₀(h) = a + b·h`、已采点数、覆盖的 h 范围      |

### 4.9 标定数据落 `settings.ini`（**四套已填入，可直接粘贴**）

```ini
[Porosity]
materialCount=4

; ---- M21 - 复材 ----
mat0.Name=M21-复材
mat0.SoundSpeed=3000
mat0.CurveCount=5
mat0.Curve0.h=2.0
mat0.Curve0.Data=0,0;5,1.0;7,1.5;12.3,2.0
mat0.Curve1.h=5.0
mat0.Curve1.Data=0,0;10.8,1.0;17,1.5;24.3,2.0
mat0.Curve2.h=7.0
mat0.Curve2.Data=0,0;18.2,1.0;29,1.5
mat0.Curve3.h=9.0
mat0.Curve3.Data=0,0;23,1.0;37,1.5
mat0.Curve4.h=12.5
mat0.Curve4.Data=0,0;43,1.0

; ---- M21 - 上飞 ----
mat1.Name=M21-上飞
mat1.SoundSpeed=3000
mat1.CurveCount=5
mat1.Curve0.h=2.0
mat1.Curve0.Data=0,0;6,1.0;10,1.5;15,2.0
mat1.Curve1.h=4.0
mat1.Curve1.Data=0,0;9,1.0;14,1.5;20,2.0
mat1.Curve2.h=6.0
mat1.Curve2.Data=0,0;12.2,1.0;19.6,1.5;26,2.0
mat1.Curve3.h=8.0
mat1.Curve3.Data=0,0;17.9,1.0;29,1.5
mat1.Curve4.h=12.0
mat1.Curve4.Data=0,0;34,1.0

; ---- BA3602 (GW800G/BA9918E) ----
mat2.Name=BA3602
mat2.SoundSpeed=3000
mat2.CurveCount=6
mat2.Curve0.h=1.0
mat2.Curve0.Data=0,0;5.5,1.26;7.6,1.53;15.0,2.08
mat2.Curve1.h=3.0
mat2.Curve1.Data=0,0;6.8,0.82;8.3,1.01;9.5,1.08;12.3,1.32;17.9,1.69;24.3,2.89
mat2.Curve2.h=5.0
mat2.Curve2.Data=0,0;10.7,0.53;15.5,1.10;30.8,2.31
mat2.Curve3.h=7.0
mat2.Curve3.Data=0,0;26.5,1.06;34.5,1.61;41.4,2.30
mat2.Curve4.h=9.0
mat2.Curve4.Data=0,0;32.9,1.04;49.6,2.33
mat2.Curve5.h=12.5
mat2.Curve5.Data=0,0;30.3,0.67;50.4,1.26
; 注：BA3602 12.5mm 的 2.87% 点原表标"底波不可见"、Δ 为空 ⇒ 已剔除

; ---- QY9611 (ZT7H/QY9611) ----
mat3.Name=QY9611
mat3.SoundSpeed=3000
mat3.CurveCount=5
mat3.Curve0.h=1.0
mat3.Curve0.Data=0,0;1.0,1.11;2.75,1.95;3.4,2.66
mat3.Curve1.h=3.0
mat3.Curve1.Data=0,0;4.95,1.22;11.1,2.85
mat3.Curve2.h=5.0
mat3.Curve2.Data=0,0;7.0,1.24;17.175,2.70;17.425,2.80
; 注：7mm 档原批准书数据残缺（相对衰减值行空白）⇒ 跳过，该厚度判"超范围"
mat3.Curve3.h=9.0
mat3.Curve3.Data=0,0;13.95,1.44;23.775,3.00
mat3.Curve4.h=12.5
mat3.Curve4.Data=0,0;13.0,1.20;28.875,2.50;30.0,3.20
```

（点对格式 `Δrel,P`；`;` 分点、`,` 分列，便于手改。）

**各材料的「声速 + 基准点」由程序写回**（不放进上面的模板，`_savePorosityCurves()` 负责）：

```ini
; 由「标定声速」写入
mat0.SoundSpeed=3012
; 由「采基准」追加写入（`拟合Δ₀(h)` 用）；BasePts 为 (h mm, Δ dB) 点对
mat0.BasePts=2.04,1.78;4.98,8.90;7.01,13.30
; 程序重算后落盘（仅缓存，可丢）
mat0.BaseA=2.42
mat0.BaseB=1.38
```

- 单点 ⇒ `BaseB = 0`，`Δ₀` 退化为常数（只在该厚度附近有效）；
- ≥2 点 ⇒ 最小二乘出 `BaseA/BaseB`，**在 BasePts 覆盖的 h 区间内**任意厚度可用；
- 空 ⇒ `hasBaseline = false`，界面显示"未采基准"。

---

## 5. 分阶段实施

| 阶段          | 内容                                                                                                                | 产出                  |
| ----------- | ----------------------------------------------------------------------------------------------------------------- | ------------------- |
| **P1 测量骨架** | `_gatePeak` + `_evaluatePorosity`(只算 Δ/Δt/h) + `QCPItemText` + 启用勾选框 + **「标定声速」**；**先只显示 `Δ(dB)` 与 `h(mm)`，不出 %** | 能实时看到界/底波衰减量与厚度     |
| **P2 标定表**  | 曲线装载（ini，4 套已备好）+ `_interpCurve` 二维插值 + 材料下拉                                                                      | **能出 P%**           |
| **P3 基准**   | 「采基准 / 清基准」+ `_fitBaseline` 的 **Δ₀(h) 拟合**（决策 1 + 决策 6）                                                           | 扣除基线，P 才准；**支持变厚度** |
| **P4 落盘**   | CScan.dat 加一列 P；NDE/CSV 导出加列                                                                                      | 随扫查出孔隙率图            |
| **P5 可选**   | 限幅告警细化、超范围提示、多点平均                                                                                                 | 稳健性                 |

**建议先做 P1**：`Δ` 与 `h` 是后面一切的前提，且**能当场验证闸门套得对不对**——  
拿一块已知厚度的试块，看 `h` 是否与卡尺量的一致、`Δ` 是否落在批准书表的量级上。  
**P1 一旦对得上，P2/P3 基本只是查表 + 存储。**

> 注：决策 2 的"声速标定"必须放在 **P1**（P1 就要出 `h`，没声速算不出 h）。  
> 若暂不标定，可先手工填 3000 m/s 跑起来。
>
> 💡 **变厚度件（决策 6）的完整链路**：P1 的声速标定让每点 h 正确 → P3 的 Δ₀(h) 拟合让每点基线正确 → P2 的二维插值让每点 P 正确。

---

## 6. 风险清单

1. **限幅（最要命）**：`A_界` 常比 `A_底` 大几十 dB，很可能已削顶 ⇒ 比值失真。**必须加 `|y| ≥ 0.995·FS` 检测。**
2. **⭐ 基准点的厚度必须覆盖被检件**：批准书的 Δ 是"**同厚度** 0% 试块"之差。
   - **厚度恒定** ⇒ 单点基准够用；
   - **变厚度件**（决策 6）⇒ **必须 ≥2 个不同厚度点**，`Δ₀(h)` 走**插值**（§3.3 v2），否则整件系统性偏错；
   - 超出基准点 h 区间 ⇒ **不外推，判超范围**。  
     2b. **⚠️ Δ₀(h) 不是直线**（2026-10-14 修订）：论文图 9 线性回归残差 **±1.9 dB** ⇒  
     **禁止用 `baseA + baseB·h` 代替插值**；`baseA/baseB` 只是显示用的**参考趋势线**。
3. **耦合漂移**：`A_界` 受耦合/表面状态影响。缓解：**换件/重新耦合后立刻重采基准**；或多点平均。
4. **声速标定依赖闸门正确**：`c = 2000·d/Δt`，闸门没套住回波 ⇒ `c` 离谱 ⇒ 后面 h 全错。已加 `1000~10000 m/s` 校验兜底。
5. **厚度依赖**：0% 孔隙也有基线衰减（论文实测 1.79→19.11 dB）⇒ **绝不能只用 Δ 查表**，必须带 h。
6. **超出标定范围**：h 不在各材料档位区间内（如 QY9611 的 7mm），或 Δrel 超出表端点 ⇒ **显示"超范围"，不外推**。
7. **底波不可见**：高孔隙率/厚件（BA3602 12.5mm @ 2.87% 即"底波不可见"）⇒ `A_底` 落入噪声 ⇒ 显示 `--`。
8. **闸门顺序未定义**（`start` 可能 > `end`）⇒ 必须 `swap`。
9. **不要复用 `valueRange` 的 `keyRange`** 取峰值（±1 点误差）。
10. **`graph(1)`(ChB) 恒空**（全项目只有 `:321/:322/:1104` 三处引用，从未 `setData`）⇒ 别搞混通道。
11. **QY9611 的 7mm 数据在批准书里残缺** ⇒ 已跳过，该厚度显示"超范围"。
12. **声速默认值 3000 m/s 只是起步**：必须用「标定声速」换成实测值，否则 h 有系统偏差。

---

## 7. 决策记录（2026-10-13，5 问 + 1 项补充已答）

| # | 问题   | 决定                                               | 落在哪                               |
| - | ---- | ------------------------------------------------ | --------------------------------- |
| 1 | 基线模式 | **基准件法**：同材料 0% 试块；无则用**被检件好区**。                 | §3.3 / §4.1 `basePts` / §4.7 采基准  |
| 2 | 声速   | **先标定** `c = 2000·d/Δt`（卡尺实测 d）；无量具则手输（误差大）      | §3.4 / §4.7 标定声速                  |
| 3 | 材料表  | 四套全录，**QY9611 7mm 跳过**                           | §4.9（已填入 4 套）                     |
| 4 | 显示行数 | **3 行**                                          | §4.5                              |
| 5 | 论文展开 | **不展开**                                          | §1 保持现状                           |
| 6 | 变厚度件 | **标定声速后即可测变厚度复合材料** ⇒ 基线升级为 **Δ₀(h) 拟合**（≥2 厚度点） | §0.1 / §3.3 / §4.7 `_fitBaseline` |

**无遗留待确认项**，可开工。

> **决策 6 是本方案里唯一"超出批准书原口径"的扩展**：  
> 批准书只覆盖固定厚度试块；变厚度件靠"声速标定 + Δ₀(h) 拟合"外推而来，  
> **建议先在已知孔隙率的变厚度试块上验证一遍**，再用于实际零件。

---

## 8. 数据来源（可追溯）

| 材料         | 文件                                                                                                  |
| ---------- | --------------------------------------------------------------------------------------------------- |
| M21 曲线     | `E:\Work\课题\2021年\相控阵与孔隙率\与上飞的孔隙率联合曲线\M21孔隙率曲线（上飞+复材）.xlsx`                                         |
| BA3602 批准书 | `E:\Work\课题\2026年\★★★课题\5_国产孔隙率（已结题）\5_归档\5_归档\30——孔隙率评估曲线批准书——BA3602.docx`                         |
| QY9611 批准书 | `E:\Work\课题\2026年\★★★课题\5_国产孔隙率（已结题）\5_归档\5_归档\31——孔隙率评估曲线批准书——QY9611.docx`                         |
| 论文         | `E:\Work\论文\1. EI\复合材料学报——孔隙率对CFRP复合材料超声衰减系数及压缩性能的影响（over）\网上下载\孔隙对碳纤维增强环氧树脂复合材料超声衰减系数及压缩性能的影响.pdf` |

外部文献：

- [Experimental investigation on porosity of CFRP using ultrasonic attenuation coefficient (WCNDT 2008)](https://www.ndt.net/article/wcndt2008/papers/222.pdf)
- [航空复合材料孔隙率的超声波衰减法检测（《无损检测》2017）](https://wsjc.mat-test.com/article/doi/10.11973/wsjc201710013)
- [Automatic estimation of ultrasonic attenuation for porosity evaluation in composite materials (NDT.net)](https://www.ndt.net/search/docs.php?id=730)
- [Determining Porosity of Monolithic Zones in Aircraft Parts Made of PCMs Using Ultrasound Pulse Echo Method](https://www.infona.pl/resource/bwmeta1.element.springer-doi-10_1134-S1061830919010029)

---

## 9. P1 最小实现清单（**占位公式，可直接粘贴**）

> **本节 ≠ §4**。§4 是**终态**设计（含材料表/ini/基线拟合/二维插值）。  
> 本节是从 §4 裁剪出的**第一步最小可运行子集**：只跑通  
> **闸门 → 峰值 → Δ/h → 右上角显示** 这条链路，**数值不追求真值**。  
> P2（标定表）/ P3（基线）之后再往 §4 靠。

### 9.1 范围

| 做                           | 不做（留给 P2/P3）                   |
| --------------------------- | ------------------------------ |
| `QCPItemText` 右上角 3 行显示     | `PoroMaterial`/`PoroCurve` 结构体 |
| `_gatePeak()` 取闸门内峰值        | `settings.ini` 装载/保存           |
| `_updatePorosityDisplay()`  | 材料下拉、二维插值 `_interpCurve`       |
| `Δ = 20·lg(A_界/A_底)`        | 基线 `_fitBaseline`、采基准按钮        |
| `h = c·Δt/2000`（c 先写死 3000） | 声速标定按钮                         |
| **占位**孔隙率公式                 | 层波辅助指标、落盘                      |

### 9.2 复用现有控件（**不新增复选框**）

需求 1 说的"选中界波、层波、底波复选框"⇒ **直接用现有的 `checkBox_Fwave` + `checkBox_Bwave`**：

```
启用条件 = checkBox_Fwave->isChecked() && checkBox_Bwave->isChecked()
```

- 两个复选框**原本只控制闸门可见性**，加计算**不改动原有行为**；
- **层波 `checkBox_Iwave` 在 P1 不参与**（它是 P5 的辅助散射指标）；
- ⚠️ **不要删/改** `on_checkBox_Fwave_stateChanged` 等已有槽（`connectSlotsByName` 自动连接）。

### 9.3 `mainwindow.h`（`private:` 区新增）

```cpp
    /*** 孔隙率评估（P1 占位版）***/
    QCPItemText *m_porosityText = nullptr;   // 右上角实时数值
    double m_poroDelta  = 0.0;               // Δ = 20·lg(A_界/A_底) [dB]
    double m_poroH      = 0.0;               // 厚度 [mm]
    double m_poroValue  = 0.0;               // 孔隙率 [%]（占位）
    double m_poroSmooth = 0.0;               // EMA 平滑值
    bool   m_poroValid  = false;             // 本帧是否算成功

    double _gatePeak(const QVector<double>& x, const QVector<double>& y,
                     WaveGate* gate, double* tOut = nullptr) const;
    void   _updatePorosityDisplay();
```


### 9.4 `setupPlot()` 新增（图例段 `mainwindow.cpp:403-411` **之后**）

```cpp
    // 孔隙率显示（钉在轴矩形右上角，缩放/平移跟随）
    m_porosityText = new QCPItemText(ui->plot);
    m_porosityText->setLayer("overlay");
    m_porosityText->position->setType(QCPItemPosition::ptAxisRectRatio);
    m_porosityText->setPositionAlignment(Qt::AlignTop | Qt::AlignRight);
    m_porosityText->position->setCoords(1.0, 0.0);
    m_porosityText->setTextAlignment(Qt::AlignRight);
    m_porosityText->setPadding(QMargins(6, 4, 4, 4));
    m_porosityText->setBrush(QBrush(QColor(0, 0, 0, 160)));   // 半透明底
    m_porosityText->setColor(gui_colors[2]);
    m_porosityText->setVisible(false);
```

> `setupPlot()` 开头有 `ui->plot->clearItems()`（`mainwindow.cpp:295`），但它只在构造时调一次，无影响。

### 9.5 两个新函数（放在 `_refreshWaveGate` 附近，`mainwindow.cpp:877` 之后）

```cpp
double MainWindow::_gatePeak(const QVector<double>& x, const QVector<double>& y,
                             WaveGate* gate, double* tOut) const
{
    if(!gate) return 0.0;
    double lo = gate->start->key(), hi = gate->end->key();
    if(lo > hi) std::swap(lo, hi);              // ★ 闸门顺序未定义，必须 swap
    double peak = 0.0, tPeak = 0.0;
    for(int i = 0; i < x.size(); ++i)
    {
        if(x[i] < lo || x[i] > hi) continue;
        const double a = std::fabs(y[i]);       // ★ 12 位补码有正负 ⇒ 取 |y|
        if(a > peak) { peak = a; tPeak = x[i]; }
    }
    if(tOut) *tOut = tPeak;
    return peak;
}

void MainWindow::_updatePorosityDisplay()
{
    if(!m_porosityText) return;

    // 启用条件：界波 + 底波 同时勾选（需求 1）
    if(!(ui->checkBox_Fwave->isChecked() && ui->checkBox_Bwave->isChecked()))
    {
        m_porosityText->setVisible(false);
        return;
    }
    m_porosityText->setVisible(true);

    if(!m_poroValid)
    {
        m_porosityText->setText(QStringLiteral("孔隙率  --\nΔ --\nh --"));
        return;
    }
    m_porosityText->setText(
        QStringLiteral("孔隙率  %1 %\nΔ %2 dB\nh %3 mm")
            .arg(m_poroSmooth, 0, 'f', 2)
            .arg(m_poroDelta,  0, 'f', 2)
            .arg(m_poroH,      0, 'f', 2));
}
```

### 9.6 挂在 `_displayData()`（`mainwindow.cpp:724` `setData` 之后、`:726` `replot()` 之前）

```cpp
    // ===== 孔隙率评估（P1 占位版）=====
    m_poroValid = false;
    if(ui->checkBox_Fwave->isChecked() && ui->checkBox_Bwave->isChecked())
    {
        double tF = 0.0, tB = 0.0;
        const double AF = _gatePeak(x, data, m_Fwave, &tF);   // 界波峰值 + 时刻
        const double AB = _gatePeak(x, data, m_Bwave, &tB);   // 底波峰值 + 时刻
        const double FS = 2048.0;                             // 12 位满量程

        // 守卫：无回波 / 限幅 ⇒ 本帧无效
        if(AF >= 1.0 && AB >= 1.0 && AF < FS*0.995 && AB < FS*0.995)
        {
            m_poroDelta = 20.0 * std::log10(AF / AB);         // Δ [dB]
            const double c = 3000.0;                          // ⚠️ 占位声速，待标定替换
            m_poroH = c * (tB - tF) / 2000.0;                 // h = c·Δt/2000 [mm]

            if(m_poroH > 0.0)
            {
                // ⚠️⚠️ 占位公式（未扣基线、系数未标定，数值不可信）：
                //     P = Δ / (2·h·k)，k = 1.5 dB/(mm·%)
                const double k = 1.5;
                m_poroValue = std::max(0.0, m_poroDelta / (2.0 * m_poroH * k));
                m_poroSmooth = m_poroSmooth*0.85 + m_poroValue*0.15;   // EMA 平滑
                m_poroValid = true;
            }
        }
    }
    _updatePorosityDisplay();
```

> 占位系数 `k = 1.5` 不是随便取的：从批准书反算 `k = Δ/(2·h·P)`，BA3602 落在 1.3~1.8，  
> 所以 1.5 能让**量级**大致对得上真值，便于早期判断"通没通"。它**仍不是标定值**。

### 9.7 需要 include

`<cmath>`（`std::fabs` / `std::log10`）—— 多半已由 Qt 头间接引入，编译报错再补。  
`QCPItemText` / `QMargins` 由 `qcustomplot.h` + QtCore 提供，已在。

### 9.8 验收（P1 的"通过"标准）

1. 编译通过；
2. **勾上界波 + 底波** ⇒ 波形右上角出现 3 行；再勾掉 ⇒ 消失（原有闸门显示不受影响）；
3. **拖动界波/底波闸门** ⇒ `Δ` 数字跟着变；拖到波形外 ⇒ 变 `--`；
4. `h` 一栏与卡尺实测厚度的**量级**对得上（c 写死 3000，差个百分之几正常）；
5. 勾上层波**不影响**显示（P1 不用它）；
6. 未打开设备 / 无波形时，显示 `--`，不崩。

### 9.9 后续接续点（P2/P3 从哪接）

| 下一步        | 接在                                                          |
| ---------- | ----------------------------------------------------------- |
| 材料表 + 二维插值 | 把 9.6 里的**占位公式整块**换成 §4.6 `_interpCurve` + §4.9 的 ini       |
| 声速标定       | `c` 从写死的 3000 改成 `m_poroMaterials[idx].soundSpeed`，加 §4.7 槽 |
| 基线         | `Δrel = Δ − Δ₀(h)`，加 §4.7 采基准 + `_fitBaseline`              |
| 状态细化       | `m_poroValid`(bool) → §4.1 的 `PoroState` 枚举                 |

> **P1 的代码结构刻意与 §4 同形**（`_gatePeak` 签名一模一样、`_updatePorosityDisplay` 同名），  
> 所以 P2/P3 是**替换**而不是**重写**。

---

## 10. 向导式实现方案（v2，2026-10-14 用户新需求）

### 10.0 v1 → v2 的变化

| 维度   | v1（§4 / §9）              | v2（本次需求）                              |
| ---- | ------------------------ | ------------------------------------- |
| 参数入口 | Sample 页**内联控件**         | **独立 QWizard 向导窗口**（Sample 页 1 个按钮打开） |
| 材料来源 | 硬编码 4 套 + `settings.ini` | **材料库**（可增删、可导出）                      |
| 声速标定 | 单点反算                     | **多点最小二乘**（支持变厚度）                     |
| 基线   | 内联「采基准」                  | **Step 4 向导页 + 拟合曲线**                 |
| 建曲线  | 手工填 ini                  | **Step 5 向导页 + 实时曲线**                 |
| 实时显示 | §9 `QCPItemText`         | **不变** —— 向导只负责"产出配置"，实时显示照旧          |

> **职责切分**：**向导 = 配置期**（偶尔开、模态、建库/标定）；  
> **`_displayData` + `QCPItemText` = 运行期**（连续、每帧算 P）。  
> 两者共享同一个 `PoroMaterial` 数据结构（§4.1）。

### 10.1 入口与新增文件

**入口按钮**：`mainwindow.ui` 的 `verticalLayout_12`（`:823-930`，Sample 页右侧闸门列）**末尾追加一个 item**，  
插在 `:929 </item>` 与 `:930 </layout>` 之间：

```xml
<item>
 <widget class="QPushButton" name="pushButton_poroWizard">
  <property name="minimumSize"><size><width>0</width><height>28</height></size></property>
  <property name="text"><string>孔隙率评估向导…</string></property>
 </widget>
</item>
```

（`connectSlotsByName` 会自动接上 `on_pushButton_poroWizard_clicked()`，声明在 `mainwindow.h:114` 的 slots 区。）

**新增文件**（`.pro` 的 `SOURCES`/`HEADERS` 各 +2 行，跟在 `specimenDialog.*` 后）：

| 文件                   | 内容                                                                         |
| -------------------- | -------------------------------------------------------------------------- |
| `porositymaterial.h` | `PoroCurve`/`PoroMaterial` 结构 + JSON 读写 + **内置 4 套**（由 §4.9 转 JSON）+ 材料名映射 |
| `porositywizard.h`   | `PorosityWizard : QWizard` + 5 个 `QWizardPage` 子类声明                        |
| `porositywizard.cpp` | 5 页实现 + 跳步 + 采数/拟合/建库                                                      |

> 5 个 Page 都写成 `porositywizard.cpp` 内的**小类**（每个 ~~60~~120 行），不分文件，避免工程文件爆炸。

### 10.2 五页结构与跳步

```cpp
enum PoroPage { PageMaterial = 0, PageStructure, PageSpeed, PageBaseline, PageCurve };
```

| Page | 类               | 标题    | `nextId()`                              |
| ---- | --------------- | ----- | --------------------------------------- |
| 0    | `PageMaterial`  | 材料体系  | → 恒返 `PageStructure`                    |
| 1    | `PageStructure` | 结构    | **已入库 ⇒ `-1`（Finish）**；否则 → `PageSpeed` |
| 2    | `PageSpeed`     | 声速标定  | → `PageBaseline`                        |
| 3    | `PageBaseline`  | 零孔隙标定 | → `PageCurve`                           |
| 4    | `PageCurve`     | 孔隙率曲线 | → `-1`                                  |

- `setStartId(PageMaterial)`；按钮文案中文化：`setButtonText(NextButton,"下一步") / (BackButton,"上一步") / (FinishButton,"完成") / (CancelButton,"取消")`；  
  `setOption(QWizard::NoBackButtonOnStartPage)`；`setWizardStyle(QWizard::ModernStyle)`。
- 跳步靠**重写 `nextId()`**（读 Page0 的单选状态），**不要用 `setPage` 硬改页序**。
- **模态：`exec()`**。采数靠后台 worker 线程，`exec()` 的嵌套事件循环里 `_displayData` 照常触发  
  ⇒ **向导开着时主窗波形仍在刷新**，操作者能边看边调闸门。
- `QWizard` 头文件已确认存在于 `Qt5.14.2/…/include/QtWidgets/qwizard.h`，**无需改 .pro 的 QT 模块**（`widgets` 已含）。

> **Q2 已定**：选「已入库材料」⇒ `Page0 → Page1 → 完成`，  
> **跳过 声速标定 / 零孔隙标定 / 建曲线**（用户编号的第 3/4/5 步）。代价见 §10.8。

### 10.3 主窗口 ↔ 向导 的接口

向导需要**实时帧**（界/底波峰值与时刻）。**不要让它去碰 `ui->plot`**；改由 MainWindow 每帧算好后发信号：

`mainwindow.h` 新增：

```cpp
signals:
    void poroFrameReady(double AF, double tF, double AB, double tB, bool valid);  // 加在 :111 区
public:
    int  poroMaterialCount() const;
    PoroMaterial poroMaterialAt(int i) const;
    void upsertPoroMaterial(const PoroMaterial& m);   // 向导「完成」时写回
private:
    QVector<PoroMaterial> m_poroMaterials;
    PorosityWizard       *m_poroWizard = nullptr;
    void _setupPorosity();                            // 构造时装载材料库（照 _setupSpeciments 的模式，:3313）
```

`mainwindow.cpp` 的 `_displayData()`（`:724` `setData` 之后）新增（复用 §9.5 的 `_gatePeak`）：

```cpp
    double tF = 0.0, tB = 0.0;
    const double AF = _gatePeak(x, data, m_Fwave, &tF);
    const double AB = _gatePeak(x, data, m_Bwave, &tB);
    const bool ok = (AF >= 1.0 && AB >= 1.0 && AF < FS*0.995 && AB < FS*0.995);
    emit poroFrameReady(AF, tF, AB, tB, ok);
```

向导侧：`connect(mw, &MainWindow::poroFrameReady, this, &PorosityWizard::onFrame)`；  
`onFrame` 存下最新帧供各页「采样」按钮取用，并刷新实时读数 label。

### 10.4 逐页详规

#### Page 0 —— 材料体系

| 控件                                     | 类型              | 说明                                                      |
| -------------------------------------- | --------------- | ------------------------------------------------------- |
| `radioLib` / `radioNew` / `radioMulti` | QRadioButton ×3 | 已入库 / 未入库 / 多层，`QButtonGroup` 互斥                        |
| `listLib`                              | QListWidget     | 已入库材料名（来自材料库），仅 `radioLib` 时 `setEnabled(true)`         |
| `editNewName`                          | QLineEdit       | 新材料名，仅 `radioNew`/`radioMulti` 时启用                      |
| `labelSpecimen`                        | QLabel          | 显示当前工件（`m_currentSpecimenFields` 的 `matrixGrade`），可一键匹配 |

**Q1 已定**：材料库 = **新建 `data/porosity_materials.json`，面向【材料】**（与工件库 `specimens.json` **无关**，后者不动）。  
`listLib` 即读该库的 `materials[].name`。

#### Page 1 —— 结构

| 控件               | 说明                                                                                               |
| ---------------- | ------------------------------------------------------------------------------------------------ |
| `comboStructure` | `Plate / Taper / RZone / BondPP / BondSC / Hybrid` —— **与 `specimenDialog.cpp:90` 的枚举完全一致，直接复用** |
| `labelDiagram`   | 示意图（QLabel + QPixmap，资源 `res/porosity/*.png`）                                                    |
| `labelHint`      | 文字说明（如"变厚度：声速标定后逐点自动测厚"）                                                                         |

切结构 → 换示意图 + 换提示。**P1 先只做 `labelHint` 文字，图后补**（待确认 Q5）。

#### Page 2 —— 声速标定（多点，支持变厚度）

| 控件                             | 说明                                              |
| ------------------------------ | ----------------------------------------------- |
| `dSpinThk`                     | QDoubleSpinBox，本次实测厚度 d (mm)                    |
| `btnCapture`                   | 「采一次」→ 取当前帧 Δt ⇒ 追加行 `(d, Δt, c_i = 2000·d/Δt)` |
| `tableSpeed`                   | QTableWidget：序号 / d / Δt / c_i                  |
| `btnDel` / `btnClear`          | 删当前行 / 清空                                       |
| `dSpinManual` + `btnUseManual` | 无量具时手输声速（兜底，§3.4）                               |
| `labelFit`                     | 拟合结果 + 残差                                       |

**拟合（关键）**：不取单个 c 的平均，而做**过原点最小二乘**：

```
d = (c/2000)·Δt     ⇒     c = 2000 · Σ(d·Δt) / Σ(Δt²)
```

多厚度点拟合出的斜率即 `c/2000` —— **"变厚度标定声速"就是这么实现的**。  
校验 `1000 ≤ c ≤ 10000 m/s`，否则拒绝（§3.4）。结果写 `mat.soundSpeed`。

**"还需要标定其他参数吗？"** —— 结论：

| 参数             | 要不要标           | 理由                                          |
| -------------- | -------------- | ------------------------------------------- |
| **声速 c**       | **必须**         | 决定 h                                        |
| **零孔基线 Δ₀(h)** | **必须**（Page 3） | 决定 Δrel                                     |
| 系统零延迟 t₀       | **不必**         | h 用 **Δt = t_底 − t_界**，t₀ 在差分里**自动抵消**      |
| 硬件增益           | **不必**         | §3.2 已证 Δ 是比值，与增益无关                         |
| 探头频率/带宽        | 可选（增强）         | 2012 doc 已给"底波中心频率/带宽随厚度"数据，可做频域指标，**本次不做** |
| 耦合状态           | 不必标，但**要监控**   | 换件/重耦合后 Δ₀ 会漂 ⇒ 提示"重耦合后重采基线"                |

#### Page 3 —— 零孔隙标定（基线 Δ₀(h)）

| 控件           | 说明                                              |
| ------------ | ----------------------------------------------- |
| `dSpinThk`   | 该点实测厚度 h (mm)                                   |
| `btnCapture` | 「标定」→ 记 `(h, Δ)`，`Δ = 20·lg(A_界/A_底)`           |
| `tableBase`  | 点表：h / Δ / A_界 / A_底                            |
| `plotBase`   | QCustomPlot：**X = h (mm)，Y = Δ (dB)**，散点 + 拟合线  |
| `labelFit`   | 点数、覆盖区间 `[h_min, h_max]`、参考趋势线 slope            |
| `comboTrend` | 参考趋势线：线性(dB) / 有理式 `c/(a·h+b)+d`（**仅显示，不参与计算**） |

**参考曲线解读**（`…20121120 大厚度复合材料阶梯试块…doc` = 2012 年大厚度阶梯试块，2.24~25.24 mm 共 11 档）：

| 厚度 mm  | 2.24  | 4.23  | 6.22  | 8.27  | 10.28 | 12.27 | 14.26 | 16.26 | 18.27  | 20.26  | 25.24  |
| ------ | ----- | ----- | ----- | ----- | ----- | ----- | ----- | ----- | ------ | ------ | ------ |
| 底波幅度   | 2.793 | 2.424 | 1.912 | 1.208 | 0.869 | 0.642 | 0.439 | 0.349 | 0.215  | 0.156  | 0.093  |
| 增益(归一) | 1     | 1.152 | 1.461 | 2.311 | 3.214 | 4.350 | 6.355 | 8.001 | 13.003 | 17.869 | 30.097 |


- 原 doc 用 `y = C·exp(A·x)` 拟**幅度域**；其"增益"列 = `底波幅度(2.24mm) / 底波幅度(h)`。
- 把增益换成 dB（`20·lg`）后，h→Δ 在 2.24~~12.27 段斜率 ≈ **1.27**、12.27~~25.24 段 ≈ **1.30** dB/mm ⇒ **这套数据接近线性**。
- ⚠️ **但这只是特例**：论文图 9（CFRP，2.06→12.68 mm）分段斜率 **2.85 → 1.72 → 2.20 → 1.13 → 0.95 dB/mm**，  
  线性回归残差 **±1.9 dB** ⇒ **一般非线性**（`α(h) = c/(a·h+b) + d`，见 §3.3 v2）。
- ⇒ **决定：`Δ₀(h)` 用 `basePts` 的 PCHIP 插值**；线性**仅作参考趋势线**（Q3 已定）。

结果写 `mat.basePts`，调用 `_sortAndFitBase`（§4.7）：**排序 + 建插值表 + 算参考趋势线**。

#### Page 4 —— 孔隙率曲线建立（基于对比试块）

| 控件            | 说明                                                           |
| ------------- | ------------------------------------------------------------ |
| `dSpinThk`    | 本试块厚度 h (mm)（铺层）                                             |
| `dSpinP`      | 本试块金相孔隙率 P (%)                                               |
| `spinN`       | 采集点数 N（默认 20）                                                |
| `btnAcquire`  | 「采集」→ 连采 N 帧，各自算 Δ，**剔除无效帧**后取均值 ⇒ `Δ̄`                      |
| `chkSubBase`  | 扣基线：`Δrel = Δ̄ − Δ₀(h)`（默认勾选，用 Page 3 的拟合）                   |
| `tableBlocks` | 试块表：h / P / `Δ̄` / Δrel / N                                  |
| `plotCurve`   | QCustomPlot：**X = P (%)，Y = Δrel (dB)**；**按厚度分色**，每厚度一条 + 叠加 |
| `btnBuild`    | 由当前点集构建 `PoroCurve` 写入材料（首点补 `(0,0)`）                        |
| `labelInfo`   | 当前材料已建曲线档位数                                                  |

**组织方式（Q4 已定）**：**每厚度一条曲线**（照批准书 §2.2/§2.3），本页按 h 分组；  
同时画一个"**全点叠加**"视图看 Δrel 归一化效果。  
**注意**：若某厚度试块集里含 0% 试块，则该组基线可由本页自身锚定 `(0,0)`，与 Page 3 有冗余 —— 属正常。

### 10.5 材料库持久化（**待确认 Q2：json vs §4.9 的 ini**）

推荐 **`<appDir>/data/porosity_materials.json`**（与 `specimens.json` 同目录同风格）：

```json
{
  "version": 1,
  "lastUsed": "BA3602",
  "materials": [
    { "name": "BA3602", "fullName": "GW800G/BA9918E", "builtin": true,
      "soundSpeed": 3000.0,
      "speedPts": [[3.02, 2.014], [5.01, 3.337]],
      "basePts":  [[1.98, 0.05], [3.01, 0.02]],
      "baseA": 0.0, "baseB": 0.0,
      "curves": [
        { "h": 1.0, "pts": [[0,0],[5.5,1.26],[7.6,1.53],[15.0,2.08]] },
        { "h": 3.0, "pts": [[0,0],[6.8,0.82],[8.3,1.01],[9.5,1.08],[12.3,1.32],[17.9,1.69],[24.3,2.89]] }
      ] }
  ]
}
```

- `pts` = `(Δrel dB, P %)`，首点恒 `(0,0)`；**与 §4.9 的 `Data=Δ,P` 语义完全一致**（那份表可直接转 JSON）。
- `basePts` = **插值节点**（`Δ₀(h)` 的 PCHIP 取值表，§3.3 v2）；`baseA/baseB` 仅缓存**参考趋势线**，可丢、可重算。
- `builtin: true` 的 4 套（M21-复材 / M21-上飞 / BA3602 / QY9611）**首次运行自动生成**；允许改 `soundSpeed`/`basePts`，不允许删。
- §4.9 的 `settings.ini [Porosity]` 段**由本 JSON 取代**（若选 json 方案）。

### 10.6 改动清单

| 文件                             | 改动                                                                                                                |
| ------------------------------ | ----------------------------------------------------------------------------------------------------------------- |
| `porositymaterial.h`           | **新增**                                                                                                            |
| `porositywizard.h` / `.cpp`    | **新增**                                                                                                            |
| `AaronUSD_ai.pro`              | `SOURCES`/`HEADERS` 各 +2（`:24` / `:63` 段内）                                                                        |
| `mainwindow.h`                 | `#include` + `class PorosityWizard;` + members/signal/`_setupPorosity`/槽（`:114` slots 区）                          |
| `mainwindow.cpp`               | `_setupPorosity()`；`_displayData()` 里 `_gatePeak`+`emit`；`on_pushButton_poroWizard_clicked()`；`_gatePeak()`（§9.5） |
| `mainwindow.ui`                | `verticalLayout_12` 末尾 +1 个 QPushButton（`:929`/`:930` 之间）                                                         |
| `data/porosity_materials.json` | 运行期生成                                                                                                             |
| `settingswindow.ui/.cpp`       | **不动**                                                                                                            |

### 10.7 分阶段（**先业务逻辑，后真数据**）

| 阶段         | 内容                                                       | 验收                                     |
| ---------- | -------------------------------------------------------- | -------------------------------------- |
| **W0 骨架**  | `PorosityWizard` + 5 空页 + 跳步 + 入口按钮 + `poroFrameReady`   | 能打开；翻页正常；选"已入库"⇒ 第 2 页后直接「完成」          |
| **W1 材料库** | `porositymaterial.h` + json 读写 + 内置 4 套（§4.9 转）          | 材料列表出现 4 项；选中后能取到声速与曲线                 |
| **W2 声速**  | Page2 采点表 + 过原点最小二乘 + 写回                                 | 输入已知厚度 ⇒ 出 c；多点 ⇒ 斜率拟合；c 越界要拒          |
| **W3 基线**  | Page3 采点表 + **PCHIP 插值表**（`_sortAndFitBase`）+ `plotBase` | 画散点+PCHIP 线+参考趋势线；`Δ₀(h)` 可取值；≥2 点才有斜率 |
| **W4 曲线**  | Page4 试块表 + 采 N 点 + 按厚度建 `PoroCurve`                     | 两个试块 ⇒ 曲线能连起来；写入材料                     |
| **W5 接通**  | §9 的 `QCPItemText` + `_displayData` 用**真材料**算 P          | 勾界/底波 ⇒ 右上角出 P%；换材料 ⇒ 数变               |
| **W6 打磨**  | 结构示意图、导出/导入材料库、超范围/限幅提示细化                                | —                                      |

> **W5 之前 P 都是占位/查表**；W5 一接上，`_displayData` 里 §9.6 的整块占位公式**换成 §4.6 `_interpCurve`** 即可（结构同形，见 §9.9）。

### 10.8 决策回填（2026-10-14 用户答复）

| #  | 问题         | **决定**                                                                                |
| -- | ---------- | ------------------------------------------------------------------------------------- |
| Q1 | "现有材料库"指哪个 | **新建 `data/porosity_materials.json`，面向【材料】**。工件库 `specimens.json` **不动**              |
| Q2 | "已入库材料"跳步  | **可跳过步骤 3** ⇒ 走 `0→1→完成`，即**跳过 声速标定 / 零孔隙标定 / 建曲线**                                   |
| Q3 | `Δ₀(h)` 模型 | **不假设解析形式**（用户指出 `α(h)` 非线性，`c/(a·h+b)+d`）。改为**标定点 PCHIP 插值**；线性仅作参考趋势线 → **§3.3 v2** |
| Q4 | 第 5 步曲线组织  | **每厚度一条 + 叠加视图**                                                                      |

> ⚠️ **Q2 的物理代价（必须知晓）**：跳过第 3 步 ⇒ 直接以批准书曲线的 `(0,0)` 锚点当基线 ⇒  
> **等价于假定现场探头 / 耦合 / 界面状态与批准书当时一致**。  
> 换探头或重耦合会使 `Δ₀` 平移 ⇒ 整件系统性偏错。  
> **建议**：界面明确提示"已入库材料使用批准书基线"；  
> **P2 保留一个「可选重采基线」入口**，需要时仍可走 §3.3 的插值流程兜底。
>
> 📌 **Q2 的编号歧义已消解**：本文件 §10 用 **Page 0~4**（0 基）编号，用户原话用 **第 1~5 步**（1 基）。  
> 映射：第1步=Page0 材料体系 / 第2步=Page1 结构 / **第3步=Page2 声速** / **第4步=Page3 零孔** / 第5步=Page4 曲线。  
> 「跳过步骤 3」按**用户编号**理解为跳过**声速标定**，与原始需求"不需要做 345 步"一致。
