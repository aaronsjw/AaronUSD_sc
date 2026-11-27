# TODO 1：闸门内记录 + 闸门内三维重建

- 项目：AaronUSD_ai（超声 3D 检测与智能评估系统）
- 记录日期：2026-10-10
- 状态：**待办**（尚未开工）
- 前置：bug.md 中 #1~#8 已修复（本文件中行号基于「#1~#8 已修完」的当前工作区）
- 性质：**功能改动**，不是 bug

---

## 1. 需求

1. 目前记录 CScan.dat 时是**整条波形 2000 个采样点**全存。
2. 希望：套上闸门（`m_Twave`）后，**只记录闸门内的采样点**。
3. 并且：三维重建时**也只重建闸门内那一段深度**（而不是现在的整条 2000 点）。

---

## 2. 现状（带行号）

### 2.1 写入侧 `mainwindow.cpp`

| 位置          | 行为                                                                            |
| ----------- | ----------------------------------------------------------------------------- |
| `1703`      | 扫查开始，新建 `CScan_<时间>.dat`                                                      |
| `1712-1726` | 写 **60 字节**文件头（`1709` 注释自己写了 "60Bytes"；`qvtkwidget.cpp:177` 写的 "64Bytes" 是错的） |
| `1724`      | 头里 `samplePts` 写的是**硬件设置值**（如 2000），**与套不套闸门无关**                              |
| `740-779`   | **闸门分支**：只写闸门内 → `quint32 sizeIndex` + `sizeIndex` 个 double                   |
| `784-806`   | **无闸门分支**：写整条 `QVector<double>`（≈ samplePts 个）                                |
| `750-762`   | 闸门 key(us) → 采样点下标的**交换 + 双端钳位**（bug #6 修的）                                   |
| `2874-2901` | `_getCurrentWaveformValues()`：CSV 导出时已按闸门过滤                                   |

**结论：记录侧其实已经在只存闸门内数据了**（`740-779`）。真正缺的是下面 2.2 的两点。

### 2.2 读取侧 `qvtkwidget.cpp` `openFile()`

| 位置        | 行为                                                                |
| --------- | ----------------------------------------------------------------- |
| `180-194` | 按**固定字段顺序**读头，**无版本号**                                            |
| `278-279` | 长度校验（bug #8 加的下界）                                                 |
| `344`     | `zSpacing` 计算（深度方向体素间距）                                           |
| `358`     | `SetOrigin(0,0,0)`                                                |
| `359`     | `SetDimensions(XDIM, YDIM, m_scanInfo.samplePts)` ← Z 维**写死**为设置值 |
| `367`     | 重建循环 `z < m_scanInfo.samplePts`                                   |
| `373`     | `data[z]`（bug #8 修的越界点）                                           |
| `418`     | `totalThickness = samplePts * zSpacing`（目前在 `#if 0` 里）            |

**结论：缺的两件事**

1. 文件头里**没有记录闸门在深度上的位置和宽度** → 读取侧不知道 Z 该是多少、从哪个深度开始；
2. 读取侧把 Z 维**写死**成 `samplePts` → 于是要么越界（bug #8），要么重建出一个错位/补零的体。

---

## 3. ⚠️ 关键决策点（先定，再动手）

### 3.1 闸门在扫查过程中会不会移动？

`_refreshWaveGate()`（`mainwindow.cpp:846-851`，勾选 `checkBox_gateTracking` 时）会在**每个采样点到来时移动闸门**。若闸门会动，则每点 `size` 都可能不同，**无法统一成一个等深体**。

- **推荐**：记录开始时**冻结闸门**（关闭跟踪，或置 `m_Twave->m_isFixed = true`，见 `wavegate.h:34`），整段扫查用同一个闸门范围。
- 否则 Z 维只能取"名义值"，工程上很别扭。

### 3.2 改不改文件格式？（二选一）

|    | **方案 A：不改文件头**（最省事）                                             | **方案 B：扩展文件头**（推荐，正确）                |
| -- | --------------------------------------------------------------- | ------------------------------------ |
| 做法 | 读取侧 Z 维直接取**第 0 点的实际 `size`**（`m_dataCScan[0].size`），并校验所有点长度一致 | 头里记 `gateStartIdx`/`gateLen`（见第 4 节） |
| 优点 | 不动格式，**旧文件照样能开**                                                | 知道闸门**绝对深度**，Z 轴可标真实 mm，厚度估算正确       |
| 缺点 | **丢失深度位置**，体数据永远从 z=0 开始；混长度文件无法处理                              | 头从 60→68 字节，**旧文件会读错位**              |

**方案 B 的兼容性处理（必须做其一）**：

- **(a) 加版本号**（推荐）：头最前面加 `quint32 version`，读取时按版本走不同分支，旧文件仍按 60 字节读；
- **(b) 不管旧文件**：只保证新录的文件能读，简单但已录数据全打不开。

> 待定：☐ 闸门冻结？ ☐ 方案 A / B ？ ☐ 版本号？

---

## 4. 改动清单（按方案 B 展开；方案 A 只需做 ④ 的 Z 维部分）

### ① 写入侧：把头文件补上「闸门深度范围」

`mainwindow.cpp:1712-1726` 之间（写完 `getSamplePts()` 后）追加写入：

```cpp
        // 闸门范围（相对整条波形的采样点下标）；未套闸门写 0,0
        unsigned int gateStartIdx = 0, gateLen = 0;
        if (ui->checkBox_Twave->isChecked() && m_Twave)
        {
            const double samplePeriod_us =
                1.0 / m_controller->m_worker->m_ultrasonic->getSampleFreq();
            // 用与 _displayData 完全相同的钳位逻辑（见②的建议）
            ...
            gateStartIdx = ...;  // = startIndex
            gateLen      = ...;  // = endIndex - startIndex
        }
        m_binOut << gateStartIdx;
        m_binOut << gateLen;
```

### ② 写入侧：抽出统一的闸门范围计算函数（**重要**）

把 `mainwindow.cpp:750-762` 那段「闸门 key→下标 + 交换 + 双端钳位」抽成私有函数，例如：

```cpp
bool _getGateRange(const QVector<double>& x,
                   unsigned int length,
                   double samplePeriod_us,
                   unsigned int& start,
                   unsigned int& len) const;
```

**写头**和**写每点数据**都调它。否则两处各算一遍，一旦不一致就又是 bug。

### ③ 读取侧：`ScanInfoHead` 加字段

`qvtkwidget.h:50-68`：

```cpp
    unsigned int    samplePts =2000;
    unsigned int    sampleFreq = 80;
    float           dB      =0.0f;
    unsigned int    gateStartIdx = 0;    // 新增
    unsigned int    gateLen      = 0;    // 新增；0 = 全波
```

`qvtkwidget.cpp:194` 之后同步读入（**顺序必须与写入完全一致**）：

```cpp
        in >> m_scanInfo.gateStartIdx;
        in >> m_scanInfo.gateLen;
```

### ④ 读取侧：Z 维和 Z 原点改用闸门范围

在 `qvtkwidget.cpp:360` 之前加：

```cpp
    const unsigned int ZDIM = (m_scanInfo.gateLen > 0) ? m_scanInfo.gateLen
                                                       : m_scanInfo.samplePts;
    const double zOrigin = m_scanInfo.gateStartIdx * zSpacing;   // 深度偏移
```

把所有把 `m_scanInfo.samplePts` 当 Z 用的地方换成 `ZDIM`：

| 行     | 现状                                      | 改为                                |
| ----- | --------------------------------------- | --------------------------------- |
| `355` | `progress2.setRange(0, samplePts)`      | `setRange(0, ZDIM)`               |
| `360` | `SetDimensions(XDIM, YDIM, samplePts)`  | `SetDimensions(XDIM, YDIM, ZDIM)` |
| `367` | `for z < samplePts`                     | `for z < ZDIM`                    |
| `382` | `z == samplePts - 1`                    | `z == ZDIM - 1`                   |
| `418` | `totalThickness = samplePts * zSpacing` | `ZDIM * zSpacing`                 |

`358` 的 Origin 加上深度偏移：

```cpp
    m_imageData->SetOrigin(0, 0, zOrigin);     // 原来是 (0,0,0)
```

这样体数据 Z 才"落在正确深度上"，配合 `SetSpacing` 的 `zSpacing`（`344`），真实深度标尺才对。

### ⑤ 校验同步

`qvtkwidget.cpp:278-279` 改为按 `ZDIM` 校验：

```cpp
        if (m_dataCScan[i].size != ZDIM)     // 或 < ZDIM || > ZDIM*2
```

> ⚠️ `ZDIM` 依赖读头拿到的 `gateLen`，所以 `ZDIM` 的定义必须放在第 `194` 行**之后**，校验也必须在读头之后。

---

## 5. 受牵连、需同步确认的地方

1. **`on_btnSaveOne_clicked` → `_getCurrentWaveformValues()`**（`mainwindow.cpp:2874-2901`）：已按闸门过滤 CSV，保持一致即可，本身不用改。
2. **NDE / CSV 导出**（`_saveManyToNDE` / `_saveManyToCSV`）：其长度假设（`mainwindow.cpp:2913` `waves.first().size()`，对应 bug #15）要一起看。
3. **`ScanShowWidget`**：另一套维度假设（`scanShowWidget.cpp:135` 的 off-by-one，对应 bug #9），改 Z 维后确认不受影响。
4. **`m_samplePtsForThickness`**（`qvtkwidget.cpp:346`）与厚度估算：若采用方案 B，应跟随 `ZDIM`。

---

## 6. 建议实施顺序

1. 定第 3 节的三个待定项（闸门冻结？方案 A/B？版本号？）
2. 抽出 `_getGateRange()`，把 `_displayData` 改为调用它
3. 写入侧补写头字段
4. 读取侧：加字段 + 引入 `ZDIM`/`zOrigin` + 替换所有 Z 维用法 + 调整校验
5. 用一份**套闸门录的数据**跑 3D 重建，验证深度对齐与厚度
6. 回归：无闸门记录的旧文件仍能正常打开、正常重建

---

# TODO 2：树莓派（Linux）下禁止休眠 / 息屏

- 记录日期：2026-10-11
- 状态：**待办**（尚未开工，仅记录方案）
- 性质：**平台移植补齐**，不是 bug
- 相关：`bug.md` #11 —— `main.cpp:19-22` 已经用 `#ifdef WIN32` 把  
  `SetThreadExecutionState` 隔开，所以 Linux 分支**能编过**了，但也**什么都没做**。  
  这一项就是把 Linux 侧对应功能补上。

## 1. 背景

Windows 下靠一个 API 同时解决两件事（`main.cpp`）：

```cpp
::SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
```

Linux 下**没有等价 API**，必须分两件事分别处理，且都跟桌面环境有关：

| 事项   | Windows 对应位           | Linux 对应机制                                   |
| ---- | --------------------- | -------------------------------------------- |
| 屏幕息屏 | `ES_DISPLAY_REQUIRED` | X11 屏保/DPMS、Wayland 的 idle、内核 `consoleblank` |
| 系统挂起 | `ES_SYSTEM_REQUIRED`  | systemd `sleep.target`、logind inhibitor      |

> ⚠️ 树莓派 OS Bookworm 默认跑 **Wayland**，`xset` 系列命令**不生效**，不能照搬 X11 做法。  
> 用 `echo $XDG_SESSION_TYPE` 确认当前是 `x11` 还是 `wayland`。

## 2. 方案（三层，按推荐度排序）

### ① OS 层（**推荐**：工控机部署首选，零代码、最可靠）

```bash
# 桌面息屏：raspi-config 自带开关
sudo raspi-config
#   → 2 Display Options → Screen Blanking → <No>

# 内核控制台息屏（无桌面/开机日志阶段也生效）
#   Bookworm: /boot/firmware/cmdline.txt ；Bullseye: /boot/cmdline.txt
#   在首行末尾追加（必须同一行，不要换行）：
consoleblank=0

# 禁止系统挂起/休眠
sudo systemctl mask sleep.target suspend.target hibernate.target hybrid-sleep.target
```

### ② 桌面环境层（不想用 raspi-config 时）

```bash
# X11 桌面（Bullseye 及以前的 LXDE-pi）
# 写入 ~/.config/lxsession/LXDE-pi/autostart（不存在则新建），每行一条：
@xset s off        # 关屏保
@xset s noblank    # 禁止「无信号变黑」
@xset -dpms        # 关 DPMS 电源管理
```

```ini
# Wayland 桌面（Bookworm 默认 wayfire）—— xset 在 Wayland 下无效
# ~/.config/wayfire.ini
[idle]
dpms_timeout = 0
```

### ③ 应用内（与 Windows 那段代码对等，备选）

Linux 的等价物是 **logind 的 inhibitor 锁**：拿一个 fd，不关就一直生效，进程退出自动释放。

```cpp
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>

// fd 必须活到程序退出，close() 就等于解锁。
// 要挡系统挂起就把 "idle" 改成 "idle:sleep"。
static QDBusUnixFileDescriptor g_inhibitFd;

static void inhibitSleepAndIdle()
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"),
        QStringLiteral("Inhibit"));
    msg << QStringLiteral("idle")      // 挡息屏
        << QStringLiteral("AaronUSD_ai")
        << QStringLiteral("超声扫查中，禁止息屏与休眠")
        << QStringLiteral("block");    // block=硬挡；delay=只延迟
    QDBusMessage reply = QDBusConnection::systemBus().call(msg);   // 注意 systemBus
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
    {
        g_inhibitFd = reply.arguments().at(0).value<QDBusUnixFileDescriptor>();
    }
}
#endif
```

`main.cpp` 里与 Windows 那段并列：

```cpp
#ifdef WIN32
    ::SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
#elif defined(Q_OS_LINUX)
    inhibitSleepAndIdle();
#endif
```

零代码替代：

```bash
# 启动时包一层，进程在跑就不休眠
systemd-inhibit --what=idle:sleep --mode=block ./AaronUSD_ai
```

## 3. 结论 / 待定

- **倾向**：走 ①（部署脚本里写死），桌面起没起、X11 还是 Wayland、有没有 systemd  
  都是部署时确定的事，写死在系统里比在程序里猜稳当。
- ③ 只作为「换机器不想改系统配置」的备选。
- 待定：☐ 采用哪一层？ ☐ 是否需要在 `README` 里补部署步骤？

---

# TODO 3：用 VTK 取代 Scan3DWidget（去掉 Qt Data Visualization 依赖）

- 记录日期：2026-10-11
- 状态：**方向已定，待开工**（用户 2026-10-12 决定：**后续不再依赖 Qt Data Visualization，凡涉及此的后续一律改用 VTK**）
- 性质：**依赖收敛 / 平台移植**，不是 bug
- 相关：`bug.md` #4（`m_graph` 双重析构）、#10 / #30（除零防护），都发生在这一套里

## 1. 结论

`m_scan3dWidget`（`Scan3DWidget` + `SurfaceGraph`）与 `m_scanShowWidget`（`ScanShowWidget`）  
功能类似（扫查网格 + 扫查点 + C 扫描图），前者基于 **Qt Data Visualization**（`Q3DSurface`），  
后者基于 **VTK**。**已定方向：砍掉前者，统一到 VTK**（原为"倾向"，2026-10-12 用户拍板）。


## 2. 理由

1. **Qt Data Visualization 在 Qt 6 已被移除**（`Q3DSurface` 由 **Qt Graphs** 取代）——  
   Qt 5 的 `datavisualization` 是一条走到头的路，越晚迁越贵。
2. **授权**：据查 Qt Data Visualization / Qt Charts 是 **GPLv3 或商业授权**，  
   而 Qt 主体是 LGPLv3 —— 对商业产品是实质差别。（**条款需自行确认**，本文不做结论。）
3. **依赖收敛**：VTK 已是本工程既有依赖（`QVtkwidget`、`ScanShowWidget` 都在用），  
   砍掉 `datavisualization` 可让树莓派侧少一个 OpenGL 兼容性变量。  
   `.pro:4` 的 `QT += datavisualization` 一行可随之删除。
4. **功能上可行**：`ScanShowWidget` 已在做同类的事（`scanShowWidget.cpp:163-240` 的  
   `_add_cscanGridActor` / `_add_cscanPointActor` / `_add_cscanImageActor`）。

## 3. 工作量（要补的东西）

- `Scan3DWidget` 涉及的调用点：
  - `mainwindow.cpp:275` —— `signal_hidden` → `checkBox_scanShow` 复位（**这个模式是对的，照搬**）
  - `mainwindow.cpp:2040-2092` —— `on_checkBox_scanShow_stateChanged`：  
    填充 9 个参数标签（x/y/z 的 speed/step/起止）+ `makeScanGrid` + `show()`
  - `mainwindow.cpp:734-742` 的 FIXME —— 动态扫查点更新（`refreshSelectPt`）本应放在  
    `_displayData` 里，而不是靠 `on_pushButton_clicked` 手动点
- 要在 VTK 侧补齐：**选中点高亮 / 最大值点标记**（现由 `Q3DSurface` 的 `setSelectedPoint` 完成）
- `SurfaceGraph::fillScanProxy` 的网格生成逻辑可平移到 VTK 的 `vtkPolyData`（注意 **bug #30** 的步进为 0 守卫）
- 迁移后 `surfacegraph.{h,cpp}`、`scan3dwidget.{h,cpp}` 可整体删除，并清理 `.pro` 的 `QT += datavisualization`

## 4. Qt Data Visualization 依赖面清单（全仓核实，2026-10-12）

**决定**：后续不再依赖 Qt Data Visualization；凡涉及此的后续一律改用 **VTK**。  
下面是把 `QT += datavisualization` 拆干净所需的**全部**触及点。

### 4.1 构建层（1 处）

| 位置                  | 内容                                   | 处理                     |
| ------------------- | ------------------------------------ | ---------------------- |
| `AaronUSD_ai.pro:4` | `QT += datavisualization     ##扫描显示` | 迁移完成后**删除**（一删即"不再依赖"） |

### 4.2 头文件（3 个）

| 位置                        | 内容                                                                                              |
| ------------------------- | ----------------------------------------------------------------------------------------------- |
| `mainwindow.h:6`          | ~~`#include <QtDataVisualization>`~~ → **已注释掉（2026-10-12）**                                     |
| `mainwindow.h:15`         | ~~`class Q3DScatter;`（前向声明）~~ → **已注释掉（2026-10-12）**                                            |
| `scan3dwidget.h:7-8`      | `#include <QtDataVisualization>`；`using namespace QtDataVisualization;   // FIXME: 不想用这个`       |
| `scan3dwidget.h:39`       | `Q3DSurface  *m_graph = nullptr;`                                                               |
| `surfacegraph.h:5-8`      | `Q3DSurface / QSurfaceDataProxy / QHeightMapSurfaceDataProxy / QSurface3DSeries` 四个 include     |
| `surfacegraph.h:10`       | `using namespace QtDataVisualization;   // TODO: 不在依赖此`                                         |
| `surfacegraph.h:16/29-34` | ctor 形参 `Q3DSurface*` 与成员 `m_graph/m_scanProxy/m_scanSeries/m_heightMapProxy/m_heightMapSeries` |

> **已处理（2026-10-12）**：`mainwindow.h:6/:15` 的两处**已注释掉**。核实过程：
>
> - `mainwindow.h` / `mainwindow.cpp` / `main.cpp` 全无 Q3D 类型引用（grep `Q3D` = 0）；
> - **传递依赖未断**：`mainwindow.cpp:12` 自带 `#include "scan3dwidget.h"`，而后者 `:7` 仍有  
>   `<QtDataVisualization>`；`new Scan3DWidget`(`mainwindow.cpp:58`) 与  
>   `&Scan3DWidget::signal_hidden`(`:275`) 的完整定义照旧可得；
> - `scan3dwidget.cpp`（也 include 了 mainwindow.h）用到的 Q3D 符号来自它自己的 `scan3dwidget.h:7`。
>
> ⚠️ **待编译确认**：`<QtDataVisualization>` 是模块总头，顺带引入 QtWidgets/QtGui/QtCore 的头；  
> `mainwindow.h` 同时 include 了 `<QMainWindow>` 与 `qcustomplot.h`，理论上覆盖，但需重新构建验证。
>
> ⚠️ **核验提示**：本次是**注释**而非删除，`grep QtDataVisualization` 仍会命中 `mainwindow.h`；  
> 全迁收尾做"是否已彻底摘除"核验时，记得连注释一起删。

### 4.3 实现层（2 个 .cpp）

**`scan3dwidget.cpp`**

- `:16` `m_graph(new Q3DSurface)`
- `:22` `QWidget::createWindowContainer(m_graph)`
- `:24` `m_graph->hasContext()`

**`surfacegraph.cpp`（整个文件就是移植对象）**

| 行                       | 内容                                                                           |
| ----------------------- | ---------------------------------------------------------------------------- |
| `:6`                    | ctor 形参 `Q3DSurface *surface`                                                |
| `:17` / `:123` / `:131` | `Q3DCamera::setCameraPreset(...)` —— 三处相机预设（IsometricRight / DirectlyAbove）  |
| `:22-23`                | `QHeightMapSurfaceDataProxy` + `QSurface3DSeries` —— "高度图"那套（`m_heightMap*`） |
| `:30-31`                | `QSurfaceDataProxy` + `QSurface3DSeries` —— "扫查网格"那套（`m_scan*`）              |
| `:79` / `:83` / `:91`   | `QSurfaceDataArray` / `QSurfaceDataRow` / `setPosition(QVector3D)` —— 网格数据构建 |
| `:99`                   | `setDrawMode(QSurface3DSeries::DrawWireframe)`                               |
| `:115-116`              | `setAutoAdjustRange(...)` —— 见 `bug.md` #28                                  |
| `:119` / `:127`         | 两个 slot 只做相机 preset（数据不动）                                                    |

### 4.4 不在依赖面内（澄清，勿误伤）

- `scanShowWidget.*`、`qvtkwidget.*` —— 本来就是 **VTK**，与 Qt Data Visualization 无关。
- `UltraWorker.h` / `UltraController.h` 里的 `QWaitCondition` 等属 **QtCore**，与本依赖无关。
- 用宽泛关键词（`Q3D`/`QW`…）grep 时这几个文件会**误命中**，以本节清单为准。

### 4.5 迁移完成后的清理

`surfacegraph.{h,cpp}`、`scan3dwidget.{h,cpp}` 可**整体删除**；  
`mainwindow.h` 的 include/前向声明、`.pro:4` 一并清理 ⇒ 全仓不再出现 Qt Data Visualization。

## 5. 待定

- ☐ 是否保留「3D 俯视曲面图」这种表现形式（还是只用 VTK 的网格 + 球点即可）？
- ☐ 迁移时机：树莓派版本开工前，还是先维持双轨？（**方向已定，缺的是时机与分步**）
- ☐ 分几步走：先补齐 VTK 侧（选中点高亮 / 最大值标记），再摘 `datavisualization`？

---

# TODO 4：闸门（Gate）相关改动汇总 —— **搁置**

- 记录日期：2026-10-11
- 状态：**搁置**（改动面大，涉及 记录 / 导出 / 三维重建 三个消费方，先集中记档）
- 性质：**功能缺陷 + 语义重构**，不是单点 bug
- 关联：`todo.md` TODO 1（闸门内记录 + 闸门内三维重建）是同一件事的另一半；`bug.md` #15 是它的下游症状；  
  `bug.md` **#34** 已把 x 轴基准统一到 **0 基**（本条闸门坐标所依赖的前提）

## 1. 现状：`checkBox_Twave` 一个复选框扛了三个语义

|                 | 事实                                                               | 位置                                  |
| --------------- | ---------------------------------------------------------------- | ----------------------------------- |
| 显示文字            | **「全波」**，且 UI 里**没有 `checked` 属性 → 默认未勾选**                       | `mainwindow.ui:801-811`             |
| 初始化             | 建 UI 时 `setChecked(false)`；开设备时又重置为 false                        | `mainwindow.cpp:237`、`:975`         |
| 语义 ① 门**显示**    | 勾上 → `m_Twave->setVisible(true)` + 放开门跟踪                         | `mainwindow.cpp:1385-1399`          |
| 语义 ② 门跟踪**前提**  | `checkBox_gateTracking->setEnabled(checkBox_Twave->isChecked())` | `mainwindow.cpp:588`、`:975`         |
| 语义 ③ **落盘裁剪开关** | CScan.dat 分支、`_refreshWaveGate` 总入口、CSV/NDE 的 `useGate`          | `mainwindow.cpp:742`、`:831`、`:2880` |

**共同根因**：把 ①②（显示语义）和 ③（数据落盘语义）绑在同一个控件上 —— 用户勾它只是为了「看门」，  
却顺带改变了**落盘数据的形状**。而三个消费方对它的响应还互不一致：

| 消费方            | 是否受 `checkBox_Twave` 影响                                               |
| -------------- | --------------------------------------------------------------------- |
| CScan.dat 记录   | 有分支：勾 = 门内存储，不勾 = 全波存储（`mainwindow.cpp:742-799`）                      |
| CSV / NDE 多帧导出 | 有过滤：勾 = 门内，不勾 = 全波（`mainwindow.cpp:2880`，`_getCurrentWaveformValues`） |
| **三维重建**       | **完全无关**，`qvtkwidget.cpp:360` 写死 `samplePts`（全波）—— TODO 1 要补的就是这里     |

⇒ 默认（不勾「全波」）时**闸门的作用等于没有**：`_getCurrentWaveformValues()` 返回整条波形（2000 点），  
CScan.dat 存整条，三维重建本来也不看闸门。**闸门功能实际上只被"显示开关"顺带接通了一部分。**

## 2. 上游缺陷（本 TODO 的核心，`_refreshWaveGate`）

`mainwindow.cpp:829-876`。**关键前提**：`m_isFixed` **只管鼠标拖动，不管跟踪** ——  
`wavegate.cpp:31`、`:63`、`:91` 的 `mousePressEvent`/`mouseMoveEvent`/`mouseReleaseEvent` 都有 `if(m_isFixed) return;`，  
但 `_refreshWaveGate` **完全不看 `m_isFixed`**。所以勾上门跟踪后，门照样被程序每帧平移。

### A-1 锚点从未播种 → 第一步不是"平移量"而是"绝对位置"

`m_Twave->anchor()` 默认 `0.0`，`setAnchor()` 的**全部调用点只有** `mainwindow.cpp:854`、`:871`  
（全仓 grep 确认），而 `on_checkBox_gateTracking_stateChanged`（`mainwindow.cpp:2497-2502`）  
**没有**在开启跟踪时播种锚点：

```cpp
void MainWindow::on_checkBox_gateTracking_stateChanged(int isChecked)
{
    m_TwaveTracer->setVisible(isChecked);
    m_Twave->m_isFixed = isChecked;      // ← 只锁鼠标，锚点没碰
}
```

于是 `mainwindow.cpp:851` 的 `delta = newAnchor - m_Twave->anchor()` 第一次算出来是  
`delta = p₁ − 0 = p₁`（`p₁` = 门内峰值的**绝对 key**）→ **门被整体平移 `p₁`**。  
例：门在 `[10, 12] µs`、门内峰值 `11.5 µs` → 第一帧后门跑到 `[21.5, 23.5]`。

### A-2 平移结果无钳位 → 门尾可长期停在波形之外

`mainwindow.cpp:852-853` 直接 `setCoords(coords + delta)`，**没有任何边界处理**。  
门宽不变时，第 k 帧门为 `[s₀, e₀] + (p_k − p₁)`，于是

```
门尾越界量 = e₀ + (p_k − p₁) − x[last]
p_k ≤ x[last]  ⇒  只要峰值跑到波形右端，越界量 ≥ e₀ − p₁ > 0   （p₁ < e₀ 恒成立）
```

而守卫 `if(m_Twave->start->key() <= x[length-1] && m_Twave->end->key() >= 0)`（`mainwindow.cpp:835`）  
**拦不住**：因 `s₀ − p₁ < 0`，`start` 永远满足左半条件；`end ≥ 0` 恒真 → 门尾长期停在界外。

- 越界的是**尾部**（`end`）；`start` 因 `p₁ ≥ s₀` 不会小于 `x[0]`；
- `_refreshWaveGate` 里 `inRange`（`mainwindow.cpp:837-839`）**是做了钳位的** ——  
  作者钳了"搜索窗口"却忘了钳"平移结果"，属遗漏而非设计。

### B 记录期间闸门根本锁不住

`_startManyRecording`（`mainwindow.cpp:2700-2707`）只做三件事：清缓存、置标志、`m_manyRecordTimer->start(qMax(1, qRound(1000.0 / m_manyFrameFreq)))`。  
（**bug #16 已修**：间隔已跟随记录帧频，不再是写死的 `start(100)`；仍属"只置标志、不冻结 UI"。）  
**没有禁用任何 UI、也没有冻结任何状态。** 而每帧的过滤口径来自 `_getCurrentWaveformValues`  
（`mainwindow.cpp:2870-2904`），读的是**当帧**的闸门与绘图数据。记录期间能改闸门的入口：

1. **门跟踪继续跑** —— `_refreshWaveGate` 不看 `m_isFixed`，**锁不住**；
2. **拖动闸门** —— 被 `m_isFixed` 挡住，但**只有勾了门跟踪时才为 true**（`m_isFixed = isChecked`）；  
   没勾门跟踪 = `m_isFixed == false` = 门可以随便拖；
3. **勾/取消「全波」** —— 每帧重新判定 `useGate`（`mainwindow.cpp:2880`），过滤口径整个切换；
4. **勾/取消「门跟踪」** —— 直接开关第 1 条；
5. 任何改变波形长度 / 采样点的设置。

## 3. 建议修复顺序（将来开工时）

1. **A-2 加钳位**（`_refreshWaveGate`，`mainwindow.cpp:851-853` 之后）：把整个门钳进  
   `[x[0], x[length-1]]`；注意门宽 ≥ 波形跨度时要单独处理（`qBound` 的 lo > hi 是未定义行为）。  
   这是"门不能出波形"这条物理常识的落点；
2. **A-1 播种锚点**：`on_checkBox_gateTracking_stateChanged` 里开启时把锚点初始化到"当前门内峰值 key"，  
   或给 `WaveGate` 加 `m_anchorValid`（首次只记录基准、不平移）；保留现有"门跟着峰值位移同步走"的语义；
3. **B 记录期冻结**：`m_isFixed = true` 挡拖动 + `_refreshWaveGate` 开头加 `if(m_Twave->m_isFixed) return;`  
   挡跟踪 + 禁用「全波」/「门跟踪」两个复选框。更稳的做法：`_startManyRecording` 里**快照  
   `gateLow/gateHigh`** 供 `_getCurrentWaveformValues` 使用 —— 无论 UI 怎么变，口径都固定；
   > **验收项**：做完这一步，多帧 CSV/NDE 保存时**各帧长度必然一致**。  
   > 这正是 `bug.md` **#15** 那条 invariant 的强制点 —— #15 目前由使用纪律保证、**不改代码**，  
   > 这一项做完后就由代码强制了。
4. **语义拆解**：把 `checkBox_Twave` 的「显示」语义与「落盘裁剪」语义**拆成两个开关**，  
   这是根治（否则勾一下「全波」就悄悄改变落盘数据形状，永远是个坑）；
5. **三个消费方对齐**：CScan.dat（每帧已自带 `sizeIndex`，天然免疫不等长）、CSV/NDE（矩形格式，  
   必须等长）、三维重建（TODO 1 的 `gateStartIdx`/`gateLen`）。

## 4. 待定

- ☐ 拆成两个开关，还是改成「落盘一律按闸门，闸门状态记进文件头」？
- ☐ 三维重建侧的闸门深度对齐，与 TODO 1 一起做还是分开？
- ☐ 开工时机（当前搁置）

---

# TODO 5：记录帧频 / 刷新率 的语义与控件联动

- 记录日期：2026-10-11
- 状态：**待办**（`bug.md` #16 的代码部分已修，本项是它剩下的语义/交互部分）
- 性质：**UI 语义整理 + 元数据一致性**，不是 bug
- 关联：`bug.md` #16（记录间隔那部分**已修**）；`bug.md` **#32**（`REFRESHRATE` 缺键会变 0 → 已加兜底默认值）

## 1. 现状（已核实的语义）

| 量         | 控件                  | 单位     | 范围         | 谁在用                                                                                                         |
| --------- | ------------------- | ------ | ---------- | ----------------------------------------------------------------------------------------------------------- |
| **记录帧频**  | `spinBox_frameFreq` | **Hz** | 1 – **50** | 算总帧数（`mainwindow.cpp:2630`）、写 NDE `global["frameFreq"]`（`:3152`/`:3202`）                                    |
| **波形刷新率** | `sliderRefresh`     | **ms** | 1 – 60     | `on_sliderRefresh_valueChanged`（`:1178-1180`）→ `setRefreshRate()` → `UltraWorker.cpp:154` 的 `sleep_for(ms)` |

- **两者完全无联动**（全仓 `grep` 确认：`spinBox_frameFreq` 只出现在 `2630`/`3152`/`3202`，均不碰 refresh）；
- 硬件刷新率**当前最大 70 Hz**，而 `spinBox_frameFreq` 的 `maximum = 50`（`mainwindow.ui:1149-1150`）→ **装不下**；
- 记录率 10 Hz 是**有意的取舍**（按刷新率全记 NDE 文件过大）；
- 总帧数取 **2 的幂**是有意为之（本项目之外的深度学习网络）；
- NDE 里 `global["frameFreq"]`（记录帧频）与 `unit0["acquisitionRate"]`（**硬编码 10**，`mainwindow.cpp:3064`）  
  是**两个语义不同的字段**，不构成矛盾（初版报告曾误判为矛盾，已收回）。


## 2. 待办事项

1. ☐ **`spinBox_frameFreq` 的 `maximum`** 从 50 提到 **≥70**（跟硬件走）；
2. ☐ **加约束「记录帧频 ≤ 刷新率」**：超过时会在同一个显示帧上重复记录 → 数据是假的。  
   做法可选：按 `sliderRefresh` 动态钳住 `spinBox_frameFreq` 的上限，或超限时告警；
3. ☐ **两个控件的换算/联动**：`sliderRefresh` 是 ms、`spinBox_frameFreq` 是 Hz，同一物理量的两个单位，  
   建议打通（改一个自动换算显示另一个），或合并为一个"刷新率"设置 +  
   一个独立的"记录帧频"设置（后者上限跟随前者）；
4. ☐ **记录率 10 Hz 要不要可配**？若可配，NDE 的 `acquisitionRate`（`:3064`）应写**实际值**  
   而不是硬编码 10；
5. ☐ **核对 NDE 规范**：`acquisitionRate` 的官方定义是**设备采集率**还是**数据落盘率**？  
   以及 `global["frameFreq"]` 该写刷新率还是记录帧频。（`mainwindow.cpp:3064` 还留着  
   `/*ui->spinBox_Hz->value()*/10` 的注释残骸，说明作者曾想从控件读 → 佐证"两字段语义不同"。）

## 3. 可选（体验，与上列独立）

- 2 的幂**向上**取整 ⇒ `实际记录时长 = 2ⁿ / 帧频`，最长可达设定时长的 **2 倍**（如 5 s → 6.4 s）。  
  若要更贴近设定时长，可改为取**最接近的** 2 的幂（代价：可能少记、覆盖不满设定时长）；  
  或简单些 —— 把**实际记录时长**（`总帧数 / 帧频`）回显给用户，避免误解。
- 同理，倒计时 3 秒（`m_countdownDisplayTimer`）是**额外**叠加在记录前后的，用户感知的总时长还要加 3 s。

---

# TODO 6：断开串口等从机 ACK 后再关（协议里的 ACK 机制整体未实现）

- 记录日期：2026-10-12
- 状态：**待办**（上游固件未实现；主机侧也未解析 ACK）
- 性质：**协议补全 / 可靠性**，不是 bug
- 关联：`bug.md` **#21**（"断开时 sleep 2s" 已用 `waitForBytesWritten` 修掉"发不出去"那部分；  
  本条是它剩下的"**确认送达**"部分）

## 1. 设计意图（用户原设计）

点"断开"时：发 `DO_DISCONNECT` → **等从机回一帧 ACK** → 再 `close()` 串口。  
理由：**一关端口就再也没法重发/追问**，所以要在关掉之前确认从机确实收到了"主机要断开"。

## 2. 现状（已核实，全仓）

| 项              | 状态                                                                                                                                                                                            |
| -------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `SLAVE_ACK` 枚举 | `defines.h:142` **只声明，无任何代码引用**                                                                                                                                                               |
| `ACK_PAYLOAD`  | `defines.h:241-245` 已定义 `{uint16_t command; int16_t result;}`；`SerialWorker.h:19` 有 `ACK_DATA` 成员，注释 `// TODO`                                                                                |
| 主机解析           | `SerialWorker::_data_extraction()`（`SerialWorker.cpp:286-327`）**没有 `SLAVE_ACK` 分支** —— 只有 `GET_VERSION` / `GET_LOCATION` / `GET_ONE_CONFIG`；从机若回 ACK，只会走 `default` 打 `"Error: Unkown cmd_id"` |
| 等待动作           | 全仓**没有任何** `waitForReadyRead` / 等 ACK 的代码                                                                                                                                                     |
| 其它命令           | 打开串口时 `sendCMD(DO_CONNECT/GET_VERSION/GET_LOCATION)`（`SerialWorker.cpp:76-79`）同样**发完就算**                                                                                                      |

⇒ 本工程目前**所有命令都是 fire-and-forget**，从来不确认。

## 3. 与 `bug.md` #21 的界限

- #21 只解决"**发出去**"：`_send()` 的 `flush()` 在 Windows 上只是 `_q_startAsyncWrite()`  
  （启动异步写），**不等于已发出** ⇒ 改为 `waitForBytesWritten()`（详见 `bug.md` #21）。
- 本条要解决的是"**对方收到**" —— 需要 ACK。二者不是一回事。

## 4. 要做的事（3 步，缺一不可）

1. ☐ **固件**：确认从机对 `DO_DISCONNECT` 会回 `SLAVE_ACK`（用户印象：**尚未实现** —— 待核实）；
2. ☐ **主机解析**：`_data_extraction()` 加 `SLAVE_ACK` case + 一条 `signal_sendAck(...)`  
   （跨线程发主窗口，注意 `bug.md` #12 的元类型规程）；
3. ☐ **等待逻辑**：`slot_closeSerialPort()` 改成"发 `DO_DISCONNECT` → 等 ACK 或**超时** → 才 `close()`"。  
   ⚠️ **超时兜底必须有** —— 否则从机不回 ACK 会把 worker 线程挂死（比现在的 2 s 更糟）。

## 5. 待确认（开工前先定）

- ☐ **`DO_DISCONNECT` 在从机侧有没有副作用**（中止扫查 / 停电机 / 复位状态）？
  - 只是"通知一声"（从机本就独立运行）⇒ ACK 是仪式，**可不做**，`waitForBytesWritten` 已足够；
  - 会真的做事 ⇒ 才有"确认送达"的价值。
- ☐ 若要做：ACK 帧的 `command` 字段是否就等于被应答的 `cmd_id`？  
  （`ACK_PAYLOAD.command` 注释写"从机待响应的命令ID"）

## 6. 备注

- 不做本条时，`bug.md` #21 的 `waitForBytesWritten(500)` 已能覆盖"关端口把 DO_DISCONNECT 丢掉"这个**实际**风险；
- 若第 5 节确认从机侧无副作用，本 TODO 可直接关闭并注明"不做"。

---

# TODO 7：A-Scan 拖动调延迟 —— 闸门与波形严格同帧同步（UltraWorker 回传帧延迟）

- 记录日期：2026-10-18
- 状态：**方案已定，待实施**
- 性质：**时序同步修复**，不是新功能
- 关联：提交 `64daed9`（A-Scan 鼠标水平拖动调延迟）；当前实现仍有「**闸门领先波形约一帧**」的问题
- 行号基准：提交 `64daed9` 之后的工作区

## 1. 现象

勾选界波 / 层波 / 底波后拖动波形：

- 闸门与波形都在动，但**闸门先动、波形后动**；
- 刷新率越低，领先越明显（一帧 ≈ `sliderRefresh` 的毫秒数）。

## 2. 根因：GUI 无法知道「这一帧到底用了哪一次延迟命令」

当前链路：

```
GUI 鼠标移动
  └─ _applyDelayDrag() → 写 spinbox → setDelayUs() 直接写 USB
                                   └─ 同时排队 m_pendingGateShiftUs

worker 线程（独立节奏）
  └─ 写触发 → read() → emit newSamplePoints

GUI _displayData()
  └─ 把 pending 位移应用到闸门
```

问题在于**「写延迟命令」和「下一帧采集」不是同一条时间线**：

- 命令可能在 worker 正在采集（或正在 `read()`）时到达；
- 该命令只对**之后的触发**生效；
- 于是「下一帧到达时」应用的闸门位移，对应的波形数据可能还是**旧延迟**的 → 闸门领先一帧。

之前试过的两种做法都只能“猜”：

| 做法 | 结果 |
| --- | --- |
| 发命令时立即移动闸门 | 领先一帧（甚至更多） |
| 挂起到下一帧再移动闸门 | 仍然领先一帧（下一帧可能还是旧延迟） |

## 3. 方案：worker 在触发前应用延迟，并把「本帧实际延迟」随数据回传

### 3.1 目标数据流

```
GUI: setPendingDelayUs(d)                ← 只写原子变量，不碰 USB

worker 每次循环:
  ├─ 取出 pending delay
  ├─ setDelayUs(d)                        ← 在触发采集之前写设备
  ├─ write(触发采集)
  ├─ read()
  └─ emit newSamplePoints(数据, frameDelayUs)

GUI _displayData(frameDelayUs):
  ├─ dDelay = frameDelayUs - m_lastFrameDelayUs
  ├─ 闸门平移 -dDelay
  ├─ setData(本帧波形)
  └─ replot()
```

这样闸门只在**使用该延迟的那一帧**移动，与波形同帧、同一次重绘，物理上不可能再领先。

### 3.2 改动清单

#### ① `UltraWorker.h`

| 位置 | 改动 |
| --- | --- |
| `:40` | 信号加参数：`void newSamplePoints(const int16_t* pts, unsigned int length, double delayUs);` |
| `:43~48` 之后 | 增加普通公有函数（**不要做成槽**，见 §6）：`void setPendingDelayUs(double us);` |
| `:57~66` | 增加 `std::atomic_bool m_hasPendingDelay{false};`、`std::atomic<double> m_pendingDelayUs{0.0};` |

#### ② `UltraWorker.cpp`

- `resume()`（`:109`）之后实现：

```cpp
void UltraWorker::setPendingDelayUs(double us)
{
    m_pendingDelayUs.store(us);
    m_hasPendingDelay.store(true);
}
```

- `sampling()` 主动分支（`:118~127`）改为：

```cpp
        int res = -1;
        bool usbOk = true;
        double frameDelayUs = m_ultrasonic->getDelayUs();   // 本帧实际延迟

        m_rwLock.lockForWrite();
        try
        {
            // 在触发采集之前应用新延迟，保证本帧数据用的就是它
            if(m_hasPendingDelay.exchange(false))
                m_ultrasonic->setDelayUs(m_pendingDelayUs.load());

            frameDelayUs = m_ultrasonic->getDelayUs();

            m_ultrasonic->write({ 0xff, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 });
            res = m_ultrasonic->read();
        }
```

- `:154` 的 emit 改为带 `frameDelayUs`：

```cpp
            emit newSamplePoints(m_ultrasonic->getRawSampleData(),
                                 (unsigned int)m_ultrasonic->m_actualPointLength,
                                 frameDelayUs);
```

> `:203` 的 `#else` 分支是 `#if 1` 的死代码，可顺手补第三参数。

#### ③ `mainwindow.h`

| 位置 | 改动 |
| --- | --- |
| `:96` | `_displayData(..., double frameDelayUs);` |
| `:127` | `newSamplePointsSlot(..., double frameDelayUs);` |
| `:292` | 删除 `m_pendingGateShiftUs`，改为 `double m_lastFrameDelayUs = -1.0;` |

#### ④ `mainwindow.cpp`

- `_displayData()`（`:800`）开头加同帧同步：

```cpp
void MainWindow::_displayData(const int16_t *pts, unsigned int length, double frameDelayUs)
{
    if(m_lastFrameDelayUs >= 0.0)
    {
        const double dDelay = frameDelayUs - m_lastFrameDelayUs;
        if(qAbs(dDelay) > 1e-6)
            _shiftVisibleGates(-dDelay);
    }
    m_lastFrameDelayUs = frameDelayUs;
    ...
```

- 删除 `:818~824` 的旧 `m_pendingGateShiftUs` 挂起逻辑；
- `_applyDelayDrag()`（`:1035~1051`）简化为只写控件：

```cpp
void MainWindow::_applyDelayDrag()
{
    ui->doubleSpinBoxDelay->setValue(qBound(0.0, m_dragDelayUs, 800.0));
}
```

- `onDeviceOpenSuccess()`（`:1103` 的 `isOpened = true;` 后）加：

```cpp
    m_lastFrameDelayUs = -1.0;      // 新会话：第一帧不与旧延迟比较
```

- `newSamplePointsSlot()`（`:1174~1185`）改为接收并传递 `frameDelayUs`；
- `on_doubleSpinBoxDelay_valueChanged()`（`:1407~1411`）改为：

```cpp
void MainWindow::on_doubleSpinBoxDelay_valueChanged(double arg1)
{
    if(!m_controller || !m_controller->m_worker) return;
    m_controller->m_worker->setPendingDelayUs(arg1);   // 由 worker 在下次触发前写设备
}
```

> 这是关键：GUI **不再直接 `setDelayUs()`**，避免“命令时刻”和“帧使用时刻”脱节。

## 4. 对刷新率的影响

- `setPendingDelayUs()`：两次原子写，开销≈0；
- 真正写 USB 的次数**没有增加**，只是从 GUI 线程挪到 worker 线程；
- 每帧只在延迟值确实变化时多一次 8 字节写（通常 < 1 ms），相对于 `sleep(refreshRate)` 可忽略；
- GUI 不再因 USB 写阻塞，拖动反而更流畅；
- 若设备处理延迟命令特别慢，可把拖动限流从 50 ms 放宽到 100 ms。

## 5. 验证

1. 勾选界波 / 层波 / 底波，拖动波形：
   - 波形与闸门**严格同帧移动**，低刷新率下也不领先；
2. 拖到一半松手：最后一帧到达时两者一起到位；
3. 手动改「延迟」数值：闸门同样随帧移动（与拖拽行为一致）；
4. 暂停后改延迟再恢复：恢复后第一帧一起更新；
5. 孔隙率：闸门始终套住原回波，读数稳定；
6. 空闲时状态栏 FPS 与改动前一致；
7. 回归：设备打开 / 关闭 / 重新打开后第一帧不应因旧 `m_lastFrameDelayUs` 而误移闸门。

## 6. 注意事项

- `setPendingDelayUs()` **不能做成槽**：`sampling()` 独占 worker 线程，队列槽不会被执行；只能用原子变量 + 普通函数。
- 改了 `UltraWorker` 信号、`MainWindow` 槽与 `_displayData` 签名：**Clean → qmake → Rebuild All**。
- 信号新增的 `double` 是 Qt 内建元类型，跨线程排队连接无需额外 `qRegisterMetaType`。
- 延迟写入改到 worker 线程后，初始化阶段（`UltraSonic` 构造、settings 应用）仍走原来的 `setDelayUs()`，不受影响。

---

# 孔隙率模块当前进度（2026-10-21）

> 当前分支：`master`；最近提交：`55126fc 优化闸门包络峰选择`
> 当前未提交：`porositywizard.cpp`（W2 表格选中高亮）

## 1. 已完成

| 阶段 | 内容 | 状态 |
| --- | --- | --- |
| **W0 向导骨架** | 5 步 `QWizard`、黄金比例布局、`ClassicStyle`、非模态、固定窗口尺寸 | ✅ |
| **W1 材料库** | `porositymaterial.h`（header-only）、JSON 读写、内置 5 套（含 `MUT-1`）、新建/删除材料、`PoroLib::load/save` | ✅ |
| **MUT-1 默认曲线** | `<exe>/data/porosity_curve_params.json` 参数文件、`PoroCurveParams`、按 MUT-1 实际计算式绘制默认曲线 | ✅ |
| **W2 声速标定** | 方法1：厚度采点 + 过原点最小二乘 `c = 2000·Σ(h·Δt)/Σ(Δt²)`；方法2：手输声速；实时 Δt 与声速 c；表格/散点/拟合线；结果写入 `speedPts/soundSpeed` | ✅ |
| **W3 零孔隙标定** | 方法1：基于声速自动算厚度；方法2：手输厚度；实时 Δ/F/B 三行显示；5 列采点表；Δ–h 散点 + 参考趋势线；基线点按 h 排序写入 `basePts`；`baseA/baseB` 参考趋势线 | ✅（W3 高亮未做）|
| **实时孔隙率** | 用 MUT-1 公式、EMA 平滑、包络峰计算；超量程红色提示改用原始峰值 | ✅ |
| **包络峰检测** | `gateEnvelopePeak()`：整流+平滑、`k ≤ 闸门长度/4`、取第一个显著包络瓣、抛物线插值；`_gatePeak / poroTimeDiff / poroAttenuation` 统一使用 | ✅ |
| **设备生命周期** | 丢弃旧 controller 残留帧、禁止重复 controller、闸门未勾选不取值、关闭设备复位孔隙率显示与复选框 | ✅ |
| **A-Scan 拖动调延迟** | 鼠标水平拖动改延迟、闸门同步移动、点闸门不触发延迟拖动 | ✅（提交 `64daed9`）|
| **界面整理** | 表格 Times New Roman 8pt、行高 20、No. 列居中/固定宽、方法单选框、实时数据置顶、分割线、左右黄金比例 | ✅ |

## 2. 未完成 / 待办

### W3 表格选中高亮（当前就差这个）

- W2 已实现：表格选中行 → 曲线上黄色大圆点；
- **W3 `PageBaseline::_updateHighlight()` 尚未应用**：
  - `porositywizard.h` 加 `class QCPGraph;`、`_updateHighlight()`、`m_highlightGraph`；
  - 构造函数连接 `m_table->itemSelectionChanged`；
  - `_refreshPlot()` 在 `clearGraphs()` 后把 `m_highlightGraph = nullptr;`，末尾调用 `_updateHighlight()`；
  - 实现 `_updateHighlight()`（详见 2026-10-21 检查记录）。

### W4 孔隙率曲线（下一步主线）

- `PageCurve` 仍是占位页；
- 需要：按厚度采集对比试块 → 构建 `PoroCurve` 的 `(Δrel, P)` 点 → 校验（空曲线/交叉拒绝）→ 写入 `PoroMaterial::curves`；
- **W2/W3 的结果目前不会落盘**：`PoroMaterial::validate()` 要求非公式材料必须有曲线，W4 完成后才会随材料一起保存。

### 测量稳定性（软件层）

- W2：最近 N 帧 Δt 取平均 / 中位数；
- W3：最近 N 帧 Δ/F/B 取平均 + 标准差检查（不稳定时拒绝采样）；
- 实时显示：EMA 或中位数，减少视觉跳动；
- 已确认 80MHz 下 `Δt` 有 **1 个采样点（0.0125µs）** 的量化跳动；可用抛物线插值/多帧平均改善，硬件量化本身无法消除。

### 已知硬件/操作问题

- 之前一次日志中波形削顶（`max=2047/min≈-2048`）导致两态跳变，降增益后消失；
- 增益建议控制在满量程 70%~85%，避免 `max` 顶到 2047；
- F/B 闸门必须分开套住界面波与底波，默认闸门重合会导致 `rawF=rawB`、`Δt=0`。

### 其他

- `TODO 7`（UltraWorker 帧延迟回传）仍待实施；
- `mainwindow.h` 尚未按 `.cpp` 的 11 个模块做 region 整理（可选）；
- `bug.md` #36/#37 尚未记录（可选）。

## 3. 当前运行数据文件

```
<exe>/data/porosity_materials.json      材料库
<exe>/data/porosity_curve_params.json   MUT-1 默认曲线参数
<exe>/data/porosity_curve_params.md     参数说明
```

## 4. 下一步建议

1. 先补完 **W3 表格选中高亮**（W2 已做，代码保持对称）；
2. 提交当前 `porositywizard.cpp`；
3. 开始 **W4：孔隙率曲线建立与入库**；
4. W4 完成后回归验证：W2 声速 + W3 基线 + W4 曲线能否一起写入材料库。
