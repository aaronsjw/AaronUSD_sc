# 全项目 Bug 排查报告

- 项目：AaronUSD_ai（超声 3D 检测与智能评估系统）
- 日期：2026-10-09
- 方式：静态代码审查（未运行、未修改任何源码）
- 说明：`文件:行` 均基于当前 master（HEAD = acdc10f）

---

## 🔴 严重（崩溃 / 挂死 / 内存越界）

### 1. 采集线程读异常时漏解锁 → 永久死锁

`UltraWorker.cpp:121-128`

```cpp
m_rwLock.lockForWrite();
try { res = m_ultrasonic->read(); }
catch (UltraSonicError) { qDebug() << "Reading error"; continue; }  // ← 跳过 unlock
m_rwLock.unlock();
```

`QReadWriteLock` 默认**非递归**（`UltraWorker.h:65`）。read 抛异常后锁不释放，下一轮 `lockForWrite()` 自锁死；连带 `~UltraController` 的 `m_thread->wait()` 永远返回不了 → 关设备/退出时挂死。对应 README 记录的「切换采样点时 LIBUSB_TRANSFER_TIMED_OUT」。

**修法**：catch 内先 `m_rwLock.unlock()` 再 continue（或用 RAII/QMutexLocker，或把 unlock 放进 finally）。

### 2. 只捕获 UltraSonicError，漏了 USBError

`UltraWorker.cpp:126`

`UltraSonic::read()` 在 bulk 传输超时/STALL 时抛的是 `aaron::usb::USBError`（`USBBulkTransfer.cpp:79`、`:119`），这里没接住 → 异常逸出线程函数 → `std::terminate` 崩溃。

> 注：本条只覆盖了 `read()`。同一行上的 `write()` 当时没人管 —— 见 **#35**（由 `todo.md` TODO 7 转入）。

### 3. 采集未停时关设备 → 线程退不出

`UltraController.cpp:19-20`、`mainwindow.cpp:1025`

`~UltraController` 用 `m_thread->quit(); m_thread->wait();`，但 `UltraWorker::sampling()` 是阻塞循环，`quit()` 打不断它；而 `on_actionClose_triggered()` 没有先 `stop()` 就 `delete m_controller`。对应已知 bug「退出时如果没关设备，程序异常退出」。

**修法**：关闭前显式 `stop()`（置 `m_stopFlag` 并 `wakeAll`）再 delete。

### 4. `m_graph` 被双重析构

`scan3dwidget.cpp:132`、`surfacegraph.cpp:36`

两处析构都对同一 `Q3DSurface* m_graph` 执行 `delete`；且 `SurfaceGraph` 以 `m_graph` 为 QObject 父对象（`scan3dwidget.cpp:33` `new SurfaceGraph(m_graph)`），`m_graph` 析构时会连带删 `m_modifier`，`m_modifier` 析构又去删 `m_graph` → **在自身析构中删除自身**，未定义行为（退出崩溃）。

**修法**：只保留一处的 delete（例如交给 QObject 父子关系），另一处去除。

### 5. 串口接收缓冲区溢出

`SerialWorker.h:21`、`SerialWorker.cpp:221`、`:234`

`payload` 联合体只有 `3000` 字节，但长度校验是 `_parse.length < 10000`，随后按 length 逐字节写入 → length ∈ (3000, 10000) 时越界写。

**修法**：长度上限改为与缓冲区一致（3000），或断言。

### 6. 闸门分支越界读 + 下溢写坏 CScan.dat

`mainwindow.cpp:745-755`

`startIndex/endIndex` 由闸门 key ÷ 采样周期得到，全程未对 key 做钳位：

- 闸门拖到波形之外 → `data[i]` 越界读；
- `endIndex - startIndex` 无符号下溢（start>end）→ 巨大 `sizeIndex` 写入文件，CScan.dat 损坏。

**修法**：计算前后把 startIndex/endIndex 钳到 `[0, length]`，并保证 start ≤ end。

### 7. `saveImg()` 越界读

`qvtkwidget.cpp:469-490`

图像按 **1 个分量**分配（`openFile:360` `AllocateScalars(VTK_UNSIGNED_CHAR, 1)`），但此处按 `QColor(ptr[0],ptr[1],ptr[2])` 读 **3 个分量**，步进用 `GetNumberOfScalarComponents()` → 越界读；且宽/高取了 `Dim[1]/Dim[2]`（拿 Y 当宽、Z 当高），尺寸也不对。疑似从句法相近的 `ScanShowWidget::vtkImageDataToQImage`（4 分量）复制而来。

### 8. 打开文件时波形长度不足越界

`qvtkwidget.cpp:373`

`m_dataCScan[...].data[z]`，z 到 `samplePts-1`；前面只检查了 `size > samplePts*2`（`:278`），**没有检查 `size < samplePts`** → 波形比 samplePts 短时越界读。

### 9. 扫查点下标 off-by-one → 越界写 —— **已修**

`scanShowWidget.cpp:136`（改前 `:135`）

```cpp
if(index >= m_xTotal * m_yTotal) return;   // 原来是 >（应为 >=）
```

`index == m_xTotal*m_yTotal` 时 `y == m_yTotal`，`GetScalarPointer(x,y,0)` 越界写 → 堆破坏。
**已改**：比较符 `>` → `>=`。

> 同片的 `updateScanPoint` 原本**一个守卫都没有**（`m_xTotal` 默认 0 ⇒ `index % m_xTotal` 整数除零），
> 本次已在 #29 一并修（`scanShowWidget.cpp:128-131`）。

### 10. `refreshSelectPt` 除零 / 越界 —— **已修**

`scan3dwidget.cpp:135-155`（改前记 `:145`/`:148`）

原来缺守卫的两处：

- `std::abs(_xEnd-_xStart)/_xStep`：`_xStep == 0` 时除零（float→inf→转 int 未定义）。
- `seriesList().at(0)`：尚未 `makeScanGrid`（系列列表为空）时越界。

**已改**：函数开头加了四重守卫 —— `_index < 0`、`m_graph == nullptr || seriesList().isEmpty()`、
`_xStep == 0.0f`、以及 `!(xSampleD >= 1.0) || xSampleD > 1e6`（一条同时挡 NaN / inf / 负 / 超大）。

> **同类问题见 #30**：`SurfaceGraph::fillScanProxy()` 里同样的除法（`surfacegraph.cpp:47-52`）已加守卫。

---

## 🟠 中等（逻辑错误 / 跨平台 / 资源）

### 11. `SetThreadExecutionState` 未放入 `#ifdef WIN32`

`main.cpp:10-12`、`:20`

只有 `#include <windows.h>` 被包进宏，**第 20 行的调用在宏外**。树莓派/Linux 编译时符号未定义 → 编译失败。

### 12. 元类型注册名与类型不匹配 → 跨线程投递按错误尺寸拷贝

`main.cpp:28-33`（修正后为 `main.cpp:35-38`）

```cpp
qRegisterMetaType<uint32_t>("uint32_t");
qRegisterMetaType<uint32_t>("uint16_t");    // ← 名字要 2 字节，实际登记成 4 字节
qRegisterMetaType<uint32_t>("int32_t");     // ← 字节数对，符号错
qRegisterMetaType<uint32_t>("int16_t");     // ← 名字要 2 字节，实际登记成 4 字节
```

受影响的信号：`mainwindow.h:110`

```cpp
void signal_sendCMD(uint16_t,float,float,uint32_t,uint32_t,int32_t,int32_t);
```

`mainwindow.cpp:1651` 把它连到串口线程的 `sendCMD(...)`，两边签名都含 `uint16_t`/`int16_t`/`int32_t`。

**（初版报告此处结论有误，已更正如下）**

初版写「Qt 内建支持 ushort/short……**当前无功能影响**」「修法：注册成对应类型**或删除**」。  
前半句的现象描述对（现在确实不炸），但推理错，导致「或删除」这条会造成连接失效。核实（Qt 5.14.2 本机源码）：

- **内建别名表里没有 `uint16_t` 这类名字**。`qtbase/src/corelib/kernel/qmetatype.h:188-205` 的 `QT_FOR_EACH_STATIC_ALIAS_TYPE` 收录的是  
  `unsigned short` / `ushort` / `quint16` / `qint16` / `short` / `quint32` / `qint32` 等，  
  **`uint16_t` / `int16_t` / `uint32_t` / `int32_t` 全都不在其中**。  
  （`QMetaType::UShort = 36` 这个内建类型确实存在，但它登记的名字是 `ushort`，不是 `uint16_t`。）
- **moc 同样解析不了**：`qtbase/src/tools/moc/generator.cpp:51-57` 的 `nameToBuiltinType()` 就是调 `QMetaType::type(name)`，moc 阶段查不到 `uint16_t` → 该参数以字符串形式进元数据，类型 id 为 `UnknownType`。
- **运行时按名字再查一次**，能否查到**完全取决于这 4 行 `qRegisterMetaType`**：  
  `qRegisterMetaType<T>(name)` 对内建类型 T 走 `QMetaType::registerNormalizedTypedef(name, 内建id)`  
  （`qmetatype.h:1813-1825`），语义是「给某个内建类型加一个别名名字」。
- 连接**确实是跨线程队列连接**：`SerialWorker::setWorkerInThread()` 里 `worker->moveToThread(thread)`  
  （`SerialWorker.cpp:23-27`），`mainwindow.cpp:1651` 的 `connect` 为 `AutoConnection` → 自动变 `QueuedConnection`。

⇒ **这 4 行是承重的，不能删。** 删掉后跨线程投递会报  
`QObject::connect: Cannot queue arguments of type 'uint16_t'`，串口指令全部丢失。

**真正的缺陷**在于别名登记到了错的类型上：

| 名字         | 实际别名到    | 字节数   | 对不对         |
| ---------- | -------- | ----- | ----------- |
| `uint32_t` | UInt     | 4     | ✅           |
| `uint16_t` | **UInt** | **4** | ❌ 应为 2 字节   |
| `int32_t`  | **UInt** | 4     | ⚠️ 字节数对、符号错 |
| `int16_t`  | **UInt** | **4** | ❌ 应为 2 字节   |

队列投递按注册的**类型大小**从实参地址做字节拷贝：登记成 4 字节、实参只有 2 字节 →  
**每个 `uint16_t` 参数多读 2 字节**（读到相邻参数的存储上）。目前不炸是三个条件同时凑巧：  
小端平台低 2 字节即真值、槽函数形参为 `uint16_t` 又把高 2 字节截掉、现有调用点该参数全传字面量 `0`。  
换大端平台、或该参数真的传非零值、或编译器换寄存器分配，就会取到错值。

**修法**：保留 4 行，把类型改成与名字一致的（**不要删**）：

```cpp
    qRegisterMetaType<uint32_t>("uint32_t");
    qRegisterMetaType<uint16_t>("uint16_t");
    qRegisterMetaType<int32_t> ("int32_t");
    qRegisterMetaType<int16_t> ("int16_t");
```

`uint16_t` 会别名到内建 `QMetaType::UShort`（id 36，2 字节），名字照样可解析（连接不断），  
尺寸与符号同时修正。**已按此修改（`main.cpp:35-38`）。**

> 可选替代（改动面大，未采用）：把信号签名里的 `uint16_t/int16_t/...` 换成 Qt 自己的  
> `quint16/qint16/quint32/qint32`——这些名字内建表里有，连注册都不需要；但要同步改  
> `mainwindow.h:110`、`mainwindow.cpp:1651` 的 `connect` 字符串、以及 `SerialWorker::sendCMD`  
> 的声明与实现。

### 13. 门跟踪锚点量纲 —— **误报，不是 bug（原报告结论已撤销）**

`mainwindow.cpp:846`、`:848`、`:869`（初版报告写作 `:828`、`:851`，行号已变）

```cpp
m_TwaveTracer->setGraphKey(inRange.lower + samplePeriod_us*keyRange.upper);   // 846
double newAnchor = inRange.lower + samplePeriod_us*keyRange.upper;            // 848  max对应的key
m_Twave->setAnchor(inRange.lower + samplePeriod_us*keyRange.upper);           // 869
```

**初版报告**称：「`valueRange()` 返回的 `keyRange` 已是 **key（时间）** 单位，此处再乘一次  
`samplePeriod_us` 量纲不对 → 锚点/光标位置偏移」。

**该结论不成立。** 它的前提是按**上游 QCustomPlot** 的语义想的，而本工程用的是**本地改过的 fork**。逐条查证：

**① 这个重载在上游根本不存在，是本地改造的** —— `qcustomplot.h:3163-3168` 的签名带  
`QCPRange &_keyRange` 出参，源码上方就留着改造者的注释：

```cpp
/*
 * 我修改了源代码
 * keyRange是对应的key范围
 */
QCPRange QCPDataContainer<DataType>::valueRange(bool &foundRange, QCPRange &_keyRange,
                                               QCP::SignDomain signDomain, const QCPRange &inKeyRange)
```

**② 但实现里填进去的是「下标」，不是 key** —— `qcustomplot.h:3197`、`:3202`（`sdNegative`/`sdPositive` 分支相同）：

```cpp
        _keyRange.lower = std::distance(itBegin, it);   // ← 迭代器距离 = 整数下标，单位是「点」
        _keyRange.upper = std::distance(itBegin, it);   // ← 同上
```

**③ 下标 0 对应闸门起点** —— `qcustomplot.h:3179-3184`：

```cpp
  if (DataType::sortKeyIsMainKey() && restrictKeyRange)
  {
    itBegin = findBegin(inKeyRange.lower);
    itEnd   = findEnd(inKeyRange.upper);
  }
```

`QCPGraphData::sortKeyIsMainKey()` 恒为 `true`，调用方传的 `inKeyRange` 就是 `inRange`（钳位后的闸门范围）  
→ **下标 0 = 闸门内第一个点**。

**④ 于是量纲是对的**：

```
inRange.lower + samplePeriod_us * keyRange.upper
   ↑ µs              ↑ µs/点          ↑ 点（下标）
= µs + µs = µs        ← 峰值点的绝对 key
```

对照 `mainwindow.cpp:715` 的 `x[i] = i*samplePeriod_us`，二者自洽；`setGraphKey()`（846）、  
`setAnchor()`（848/869）要的正是 key(µs)。**量纲一致，无偏移。**

残留误差：`findBegin` 默认 `expandedRange=true`，会先 `--it`，故下标 0 落在「key 刚好小于 `inRange.lower`」  
的点上，误差 < 1 个采样周期（80 MHz 下 0.0125 µs），相对 2000 点 / 25 µs 的波形可忽略。

**真正值得记的（维护风险，非 bug）**：本处正确性**同时**依赖两个没写明的隐式约定 ——  
(1) 本地 fork 把 `keyRange` 填成下标；(2) 调用点按 `起点key + 下标×周期` 还原。  
而参数名 `_keyRange` 与注释「keyRange 是对应的 key 范围」**都在往反方向误导**：后人若照字面  
「修正」成 `keyRange.upper`，反倒是把对的改错。

**处理**：`mainwindow.cpp:846/848/869` **保持原样，不改**。仅建议（可选、不改行为）加一行注释防误改，  
例如在 `mainwindow.cpp:846` 附近注明「本地 fork 的 valueRange 出参 keyRange 存的是下标  
（见 `qcustomplot.h:3197`），故需 ×samplePeriod_us 还原成 key」。另：上游无此重载，将来若更新  
qcustomplot，此处会**直接编译不过**（不会静默出错）。

### 14. `ScanShowWidget` 内存泄漏 —— **已修**

`mainwindow.cpp:59-60`、`:118`（原记 `:59`/`:117`）

原来 `new ScanShowWidget(parent)` 传入的是 MainWindow 的 parent（顶层为 nullptr），
widget 成了**顶层窗口**、不受 MainWindow 父子所有权管理；而 `:117` 的 `delete` 被注释 ⇒ 泄漏。

**已改**：`mainwindow.cpp:60` 改成 **`new ScanShowWidget(this)`** —— widget 成为 MainWindow 的子对象，
由 Qt 父子关系在 MainWindow 析构时回收（`:59` 的旧行、`:118` 的 `// delete` 都保持注释，**无需**显式 delete）。

### 15. CSV/NDE 多帧保存依赖「各帧等长」—— **已声明的前提（invariant），不改代码**

`mainwindow.cpp:2936`（`_saveManyToCSV`）、`:2959`、`:2973`（`_saveManyToNDE`）、`:3106-3110`  
（初版报告写作 `:2913`，行号已漂移）

```cpp
2936    const int rows = waves.first().size();          // ← 以第 0 帧长度为准
2959            out << waves[j][i];                     // ← 帧更短时会越界读
2973    const int numPoints = waves.first().size();     // ← 同上
3110                    buffer[i * numPoints + j] = static_cast<float>(frame[j]);
```

**§1 定性：这不是 bug，是一条前提**

初版报告把它列为 bug（「后续帧若长度不同 → 越界」）。**复核后改判**：

- `checkBox_Twave` 的**显示文字是「全波」，UI 里没有 `checked` 属性 → 默认未勾选**  
  （`mainwindow.ui:801-815`；建 UI 时 `mainwindow.cpp:237` 又 `setChecked(false)`）；
- 不勾时 `_getCurrentWaveformValues`（`mainwindow.cpp:2884`）的 `useGate == false` → **返回整条波形**；
- ⇒ **每帧都是整条波形（2000 点），各帧必然等长，`waves.first().size()` 恰好正确。**

⇒ 「各帧等长」是一条 **invariant（不变式）**，由两个来源保证：

1. **当前使用纪律**（用户确认保证：多帧记录时各帧长度一致）；
2. **将来由代码强制** —— 见 `todo.md` **TODO 4** 的「记录期冻结闸门」，那一项的**验收项**就是本不变式。

因此本条 **不改代码**。

**§2 debug 构建下，这个前提已经有守门员（Qt 自带）**

`QVector<T>::operator[]` 的两个重载都带边界断言（本机 Qt 5.14.2 源码）：

```cpp
// qtbase/src/corelib/tools/qvector.h:459 / :463
inline T &QVector<T>::operator[](int i)
{ Q_ASSERT_X(i >= 0 && i < d->size, "QVector<T>::operator[]", "index out of range"); ... }
```

| 构建             | 前提一旦被破坏                                                        |
| -------------- | -------------------------------------------------------------- |
| **Debug**（开发用） | 立刻 `Q_ASSERT_X` 中止，报 `"index out of range"` → **开发期就会暴露**，不会静默 |
| **Release**    | 断言被编译掉 → 静默越界读                                                 |

⇒ 假设前提哪天被破坏，你在自己的调试构建里会**当场看到**，而不是拿到一份错数据。


**§3 接受的残余风险（如实记录）**

**Release 构建下若前提被破坏**，两处仍是静默错误：

| 格式           | 短帧                               | 长帧                                 |
| ------------ | -------------------------------- | ---------------------------------- |
| CSV（`:2959`） | `waves[j][i]` **越界读** → 静默写出垃圾数值 | 正常                                 |
| NDE（`:3110`） | `frame[j]` **越界读**               | 被 `j < numPoints` 循环**静默截断** → 丢数据 |

且 NDE 的数据集是**矩形**的，不等长在格式上无法表达：  
`ultra["quantity"] = numPoints`（`:3033`）+ `ascanLength = numPoints/digitFreq`（`:3049`）

- 一维连续 `buffer`（`:3106`）；CSV 同理（一列一帧的矩阵，列长必须一致）。

**该残余风险已知并接受**，理由：前提已由使用纪律保证、且即将由 TODO 4 在代码层强制；  
Debug 下有断言兜底。唯一边际价值是把检查**提前到打开文件之前**（避免留下写了一半的 CSV/NDE），  
收益低，不值得为此动代码。

**§4 前一轮提出的修法：已否决（留档，勿照改）**

上一轮曾建议加「取最短帧 `min` + `qWarning` 告警」的防护，**现予否决**，原因：

1. 它与 Qt 自带的 `Q_ASSERT_X` 管的是同一件事，只是把 debug 的「中止」换成 release 的「降级容忍」；
2. 需求是「保留现有功能 + 前提成立保持原样」，那就该原样不动、让断言去管事，  
   而不是把一个不该发生的情况做成"能继续跑"的分支；
3. 它会**掩盖**前提被破坏这件事（降级成告警），与「不让错误数据看起来正常」的原则相悖。

**§5 背景：前提若真被破坏，风险从哪里来（供 TODO 4 开工时参考）**

勾上「全波」后帧长会从"整条波形"变成"门内点数"，此时若再满足任一条即产生不等长帧：

- **门跟踪开着**时门会被程序逐帧平移，而 `_refreshWaveGate` 的**锚点未播种**（首帧整体平移 `p₁`）、  
  **平移结果无钳位**（门尾可长期停在波形之外）→ 门内点数变化；
- 记录期间拖闸门 / 切「全波」勾选框 / 改采样设置。

> 对照：CScan.dat 记录路径（`mainwindow.cpp:742-825`）**每帧写自己的 `sizeIndex`**，天然免疫不等长；  
> 「多帧 CSV/NDE 这种矩形格式」才是特例。

上述根因整条链（`checkBox_Twave` 一框三义、三个消费方响应不一致、A-1/A-2/B 三个上游缺陷）  
已统一记档在 **`todo.md` TODO 4（闸门相关改动汇总）**。

### 16. 连续记录的「帧频」不生效 —— 记录间隔被写死 10 Hz（**已修**）

`mainwindow.cpp:2630-2631`、`:2705`（初版报告写作 `:2650`；行号随改动漂移，已按当前工作树逐条复核）

```cpp
2630    int freqHz = ui->spinBox_frameFreq->value();    // 10Hz
2631    int rawFrames = qCeil(durationSec * freqHz);     // 总帧数按"帧频"算
...
2705//  m_manyRecordTimer->start(100); // 每100ms采集一条波形  ← 但采集间隔曾写死 100ms = 10 Hz
```

`on_btnSaveMany_toggled` 用 `spinBox_frameFreq` 计算**总帧数**，但实际采样由 **100 ms 定时器固定 10 Hz** 决定，  
**与用户设定的帧频无关** —— 二者只在 `帧频 == 10` 时自洽。

**后果（公式）**

```
总帧数       = roundUpPow2(记录时长 × 帧频)      // 向上取整到 2 的幂，给下游深度学习用
实际记录时长 = 总帧数 / 10                        // 因为间隔恒为 100 ms
```

| 记录时长 | 帧频            | 总帧数（2 的幂）     | 实际记录时长     | 应当是                  |
| ---- | ------------- | ------------- | ---------- | -------------------- |
| 5 s  | **10 Hz**（默认） | 50 → **64**   | **6.4 s**  | 6.4 s（仅此一种自洽）        |
| 5 s  | **20 Hz**     | 100 → **128** | **12.8 s** | 128 / 20 = **6.4 s** |

⇒ 帧频一离开 10，"每秒记录 N 帧"就失效，实际时长被拉长到 `总帧数 / 10`。

**§ 语义澄清（本轮特别澄清，避免再绕）**

- `spinBox_frameFreq`（`mainwindow.ui:1130-1155`，后缀 `Hz`，min 1 / max 50 / 默认 10）是**记录帧频**；
- **波形刷新率是另一个量、另一个控件**：`sliderRefresh`（`QSlider`，**单位 ms**，1–60 / 默认 60，`mainwindow.ui:528-562`）  
  → `on_sliderRefresh_valueChanged`（`mainwindow.cpp:1178-1180`）→ `setRefreshRate(value)`  
  → `UltraWorker.cpp:154` 的 `sleep_for(milliseconds(m_refreshRate))`。硬件当前最大 70 Hz。
- **每秒只记录 10 帧是有意的取舍**（若按刷新率全记，NDE 文件过大），**不是漏接线路**；
- **总帧数取 2 的幂是有意为之**（适配本项目之外的深度学习网络）→ 其代价是  
  `实际记录时长 = 2ⁿ / 帧频`，最长可达设定时长的 **2 倍**（如 5 s → 6.4 s）。**这属于设计，不是缺陷。**

**修法（已采用）**：让记录间隔跟帧频走 + 帧频快照（防"倒计时 3 秒窗口"内改帧频导致帧数与间隔不同源）。

① `mainwindow.h:323` 新增成员：

```cpp
    int           m_manyFrameFreq = 10;     // 本次记录用的帧频(Hz), bug #16
```

② `mainwindow.cpp:2630-2631` 算总帧数处加快照：

```cpp
        int freqHz = ui->spinBox_frameFreq->value();    // 10Hz
        m_manyFrameFreq = qMax(1, freqHz);              // bug #16: 快照，供 _startManyRecording 定间隔
        int rawFrames = qCeil(durationSec * freqHz);
```

③ `mainwindow.cpp:2706` 间隔改为按快照帧频：

```cpp
//    m_manyRecordTimer->start(100); // 每100ms采集一条波形
    m_manyRecordTimer->start(qMax(1, qRound(1000.0 / m_manyFrameFreq)));    // bug #16
```

> 为什么要快照：`m_manyTotalRecords` 在 `on_btnSaveMany_toggled` 里算，而 `_startManyRecording`  
> 要等倒计时（3→2→1）约 3 秒后才跑；期间若改帧频，会出现「帧数按旧值、间隔按新值」的不一致。  
> 快照后，倒计时期间改帧频**不影响本次记录**，下次才生效。  
> **验收点**：默认帧频 10 时 `qRound(1000.0/10) = 100 ms`，与改前**逐值相同** → 默认路径行为零变化。  
> **已按此修改**（`mainwindow.h:323`、`mainwindow.cpp:2631/2706`）。

**§ 未决（本条剩下的部分，见 `todo.md` TODO 5）**

1. `spinBox_frameFreq` 的 `maximum = 50`（`mainwindow.ui:1149-1150`）**装不下硬件现有的 70 Hz**；
2. 记录帧频应当 **≤ 刷新率**（否则同一显示帧被重复记录 → 数据是假的），而  
   `spinBox_frameFreq` 与 `sliderRefresh`（ms）目前**完全无联动**（全仓 `grep` 确认：本控件只出现在  
   `2630`、`3152`、`3202` 三处，均不碰 refresh）；
3. 记录率 10 Hz 要不要**可配**？若可配，NDE 的 `acquisitionRate`（`mainwindow.cpp:3064`，现**硬编码 10**）  
   应改写**实际值**。（注：`global["frameFreq"]`（`:3152`/`:3202`）写的是**记录帧频**，  
   与 `acquisitionRate` 语义不同 —— 初版报告曾判二者"矛盾"，**已收回**；仅保留"待核对 NDE 规范里  
   `acquisitionRate` 的官方定义是设备采集率还是落盘率"这一条。）

### 17. `m_countdownTimer` 是死代码（**已修 —— 已删除**）

`mainwindow.cpp:2645`（删除前的行号）

创建并 connect 到 `_startManyRecording`，但**从未 `start()`**；真正倒计时由 `m_countdownDisplayTimer` 完成。

**处理**：已删除该成员及其创建/connect 代码。全仓 `grep -rn "m_countdownTimer"` 现为 **0 命中**  
（`mainwindow.h` 声明、`_setRecordingTimer()` 内的 `new`/`connect` 均已移除）。  
倒计时功能不受影响，仍由 `m_countdownDisplayTimer`（`mainwindow.cpp:2674-2693`，`_setRecordingTimer()` 内）完成。

> 注：不要用"注释掉"代替"删除" —— 日后若有人取消注释，会与 `_startManyRecording()` 形成**双调用**（多一次 `m_waveBuffer.clear()`）。已按删除处理。

### 18. `UltraSonic` 单参构造不初始化配置成员 —— **已修（方案 A，取值以 settings.ini 为准；单参路径本不可达）**

`UltraSonic.h:172-187`（旧的无初值块）、`:189-204`（新的带初值块）、`UltraSonic.cpp:17-81`、`UltraWorker.cpp:29`

**§ 改判（初版报告的前提有误）**

初版写作「`UltraSonic` **无参**构造函数成员未初始化」。**不存在无参 ctor** ——  
`UltraSonic.h:144-145` 两个重载都要 `DevicePtr`；`UltraSonic.cpp:17` 是**单参**版的实现，不是无参。

| 构造函数                                   | 位置                      | 是否给配置成员赋值                                               |
| -------------------------------------- | ----------------------- | ------------------------------------------------------- |
| `UltraSonic(DevicePtr)`                | `UltraSonic.cpp:17-81`  | ❌ **一个都没赋**（只做：取 USB 端点 + 一串硬编码 `write()`）              |
| `UltraSonic(DevicePtr, UltraSettings)` | `UltraSonic.cpp:83-244` | ✅ 逐个赋值（`m_samplePts` 有 switch，`default` → `Sample2000`） |

而成员默认值在 `UltraSonic.h:172-186` **全被注释掉** ⇒ 无初始化器 ⇒ 单参路径下这些成员是**不确定值**。  
（修复后：旧的这段被 `#if 0` 包在 `:172-187`，新的带初值块在 `:189-204`。）

**§ 可达性（全仓复核）—— 当前不可达**

```
mainwindow.cpp:1041   m_controller->launchDevice(m_currentUltraSettings);   // ✅ 在用 → 两参 ctor
mainwindow.cpp:1042 // m_controller->launchDevice(vid, pid);                // ← 唯一入口，已注释
        └─ UltraController.cpp:30 → UltraWorker.cpp:29  std::make_shared<...UltraSonic>(deviceptr)   // ⛔ 单参 ctor
```

`grep -rn "launchDevice" / "->launch("` 确认：单参 ctor 全仓**没有第二个构造调用**。  
⇒ 属**潜伏缺陷**，非现网 UB（原报告"暂未触发"的判断成立）。

**§ 为什么不能只当"读数错"**

这些成员不只是给 getter 读，还作为 setter 的**换算/增量基准**：

- `setExcitationVoltage`（`:261`）`int cnt = (goal - m_extVoltage) / 50;` → 以 `m_extVoltage` 为**增量基准**；
- `setPulseFreq`（`:291`）、`setDelayUs`（`:382`）、`setPRZ`（`:472`）的换算基准是 **`m_sampleFreq`**；
- `setTransducerType`（`:401-419`）会把 **`m_samplePts`** 再喂给 `setSamplePts()`。

⇒ 一旦该路径被启用，垃圾值会被换算成垃圾硬件命令写下去（而不只是显示错）。

**§ 修法（已采用并已改：方案 A + 取值以 settings.ini 为准）**

选 A 的理由：一处改动对**两个 ctor 都生效**，且将来加成员不易漏。  
取值口径（你定的）：**以 `settings.ini` 为准** —— 这样"初值"与"ini 配置值"重合，两条路径产出的成员值一致。

修复后 `UltraSonic.h:189-204` 的 15 项初值（按声明顺序）：

```
175 / 150 / 1 / 2000 / 80 / Sample2000 / 66.0 / 0 / 0 / 500 / 14.0 / 1000 / 0x00 / 0x31 / 20
```

下面这张表是**反解证据** —— 证明"这些值不是随手编的，而是与单参 ctor 真实编程进硬件的状态自洽"：

| 成员                 | 反解值           | 依据（单参 ctor 写的字节 → setter 编码）                                                                                                           |
| ------------------ | ------------- | -------------------------------------------------------------------------------------------------------------------------------------- |
| `m_extVoltage`     | `180`         | `:44/:77` 写 `0xb4b4b4b4`；`setExcitationVoltage` 直接写电压值 ⇒ `0xb4=180` ✅ 与 `= 180` 注释一致                                                   |
| `m_pulseWidth`     | `150`         | `:45/:78` code `0x0c=12`；`setPulseWidth` 用 `goal/12`（整数除）⇒ 144~155ns 都落到 12；注释 `=150` ✅                                                |
| `m_pulseCnt`       | `1`           | `:47/:80` code `0x00`；`setPulseCnt` 用 `_cnt-1` ⇒ `_cnt=1` ✅                                                                            |
| `m_pulseFreq`      | `2000`        | `:46/:79` code `0xa0=160`；`goal=_ns*m_sampleFreq/1000`，取 80MHz ⇒ `_ns=2000` ✅                                                          |
| `m_sampleFreq`     | `80`（`MHz80`） | `:48/:65` code `0x00`；`setSampleFreq`：`MHz80→0x00` ⇒ **80** ✅（`MHz80=80`，`UltraSonic.h:54`）                                            |
| `m_samplePts`      | `Sample2000`  | `:40/:41` 写 `0x07d0=2000` ⇒ `Sample2000` ✅（枚举，`UltraSonic.h:45`）                                                                       |
| `m_delayUs`        | `0.0`         | `:58/:69` code `0x00000000`；`setDelayUs` 用 `_us*m_sampleFreq` ⇒ `_us=0.0` ✅（注释里缺值）                                                     |
| `m_transducerType` | `0x00`        | `:49/:51` code `0x00` ✅                                                                                                                |
| `m_filter`         | `0x00`        | `:50/:67` code `0x00` ✅                                                                                                                |
| `m_damp`           | `500`         | `:62/:73` code `0x00`；`setDamp`：`500→0x00` ✅                                                                                           |
| `m_dB`             | `14.0`        | `:39/:70` code `0x00dc=220`；`setDB` 用 `m_dB*10+0x50` ⇒ `14.0` ✅                                                                        |
| `m_prz`            | `1000`        | 注释取值；**但** `:42/:43` 写 `0x0001869e=99998`，`setPRZ` 用 `80e6/_prz` ⇒ 实际≈**800**。二者不符，见下"备注（`m_prz`）"                                     |
| `m_envelope`       | `0x00`        | `:56` code `0x00` ✅                                                                                                                    |
| `m_detector`       | `0x31`        | `:53/:75` code `0x31`；`setDetector` 文档"射频=31" ⇒ **0x31** ✅（注释里缺值）                                                                      |
| `m_refreshRate`    | `20`          | **无硬件寄存器**，仅用于 `sampling()` 的 `sleep_for`（`UltraWorker.cpp:154`）；取 `settings.ini:23` 的 `REFRESHRATE=20`（注释里缺值；见下"备注（`m_refreshRate`）"） |

**最终取值与反解值的差异（只 3 项，其余 12 项完全一致）**

| 成员             | 反解值  | 最终取值（= settings.ini） | 说明                      |
| -------------- | ---- | -------------------- | ----------------------- |
| `m_extVoltage` | 180  | **175**              | `EXCITATIONVOLTAGE=175` |
| `m_delayUs`    | 0.0  | **66.0**             | `DELAYUS=66`（你指定）       |
| `m_prz`        | ≈800 | **1000**             | `PRZ=1000`（与硬件实际不符，见下）  |


**备注（`m_prz`）**：ini/注释是 1000，但单参 ctor 写的是 `0x0001869e=99998` ⇒ `80e6/_prz` ≈ **800**，二者不符。  
因 `m_prz` **不作换算基准**（`setPRZ` 只用入参），影响仅限"成员值与硬件实际状态不符"，故按 ini 保留 1000  
（单参路径本不可达，无实际后果）。

**备注（`m_refreshRate`）**：不是硬件寄存器，仅用于 `sampling()` 的 `sleep_for`（`UltraWorker.cpp:154`），  
且构造后随即被 UI 改写（`mainwindow.cpp:518`）；由 20 改成 60 也只是"第一帧睡多久"的差别。

**顺带（同类未初始化成员）**：`UltraSonic.h:132-133` 的  
`size_t m_actualByteLength = 0; size_t m_actualPointLength = 0;` **已补初值**。  
（它们由 `read()` 赋值、只在 `emit newSamplePoints(...)`（`UltraWorker.cpp:143`）里被读，且必定在 `read()` 之后 ⇒ 原本也无风险，初值仅作保险。  
上面 `m_byte*/m_sample*` 那些大缓冲区**不用**给初值 —— `read()` 会填，初始化纯属浪费。）

**验证**：两参 ctor（`UltraSonic.cpp:100-134`）会逐个覆盖这 15 个成员 ⇒ **现网路径行为零变化**；  
单参路径（不可达）从此得到与 settings.ini 一致的确定值。  
**已改**（`UltraSonic.h:132-133`、`:189-204`）。

### 19. 串口解析使用全局状态 —— **已修**

`SerialWorker.cpp:17-20`（改后 `:17-21` 注释留档）、`:173`（原 local static）、`SerialWorker.h:62-65`

```cpp
ParseStruct   _parse;                   // 从网络上拿到的帧包
SerialWorker::ParseUnion rxdata_union;  // 解析后得到的DATA
uint32_t    location_head[2];           // index, time_us   ← 全仓无消费方（死变量）
float       location_data[3];           // (x,y,z)          ← 全仓无消费方（死变量）
```

外加一个**函数级 static**（同一个毛病）：`SerialWorker.cpp:173` `static uint32_t crcAccum = 0xffffffff;`

**§ 定性：报告的"新旧 worker 共存串扰"成立，但很窄；确定成立的是另外三条**

worker 生命周期见 `mainwindow.cpp:1616-1635`：旧 worker 只在 `m_serialConnected == false` 时被  
`deleteObjAndNewNext()` + `deleteLater()` 拆掉；而 `m_serialConnected` 只在**打开成功**时置 true  
⇒ 旧 worker **端口还开着**时点按钮走的是"断开"分支（`:1655-1667`），只关端口、**不删 worker**。  
所以共存窗口里旧 worker 的 `readyRead` 基本已断，要真撞上得卡在"关端口的队列信号还没跑完、新 worker 已开始收包"那几毫秒里 —— **能发生，不好复现**。

**确定成立的三条：**

| #   | 问题                       | 说明                                                                                                                    |
| --- | ------------------------ | --------------------------------------------------------------------------------------------------------------------- |
| (a) | **跨会话残留**                | 全局量不随重连归零。上次会话若在**半帧**结束（下位机数据流被任意切断是常态），新会话的 FSM 从残留的 `state`/`count`/`length` 开始，要撞到下一个 `0xAA 0x55` 才自恢复 → 丢帧 / 误解析 |
| (b) | **外部链接污染**               | 这 4 个都没写 `static` ⇒ **外部链接**，`_parse` 这类名字进全局符号表，与别处同名变量会 ODR 冲突                                                      |
| (c) | **`static crcAccum` 同类** | 与 `_parse` 同一份"进程级状态"，同样跨会话不清                                                                                         |

**§ 修法（已采用：搬成私有成员，一个 worker 一份状态）**

① `SerialWorker.h:62-65` 加三个成员：

```cpp
    // bug #19: 全局变量改为私有成员
    ParseStruct     m_parse = {};               // FSM状态 + 长度/CRC暂存
    ParseUnion      m_rxdata_union = {};        // 解析后的DATA
    uint32_t        m_crcAccum = 0xffffffff;    // 原_parseFSM()内的static变量
```

② `SerialWorker.cpp:17-21` 删掉 4 个全局量（含死变量 `location_head`/`location_data`）；  
③ `SerialWorker.cpp:174-175` 删掉 `_parseFSM()` 内的 local static；  
④ 函数体全部改名：`_parse.` → `m_parse.`、`rxdata_union` → `m_rxdata_union`（含 `:224` 的 `sizeof`）、`crcAccum` → `m_crcAccum`。

> **两个易错点**
>
> 1. **`ParseStruct` 必须 `= {}`**：全局量靠静态存储期**零初始化**，`state` 恰好是 `0 == OSC_PARSE_STATE_WAIT_SYNC1`（`defines.h:90`）。改成成员后若不给初值，`state` 是未初始化垃圾 ⇒ FSM 进错分支。
> 2. **函数名 `_parseFSM` 不能被误改**：重命名只能按 `_parse.`（带点）替换；按裸 `_parse` 替换会把它改成 `m_parseFSM`。

**§ 行为**

- **单会话内**：成员与全局在 `readyRead` 之间同样持久 ⇒ **行为零变化**；
- **新会话起始**：由新 worker 的成员承载，从 `WAIT_SYNC1`、`m_crcAccum=0xffffffff` 干净开始 ⇒ 修掉 (a) 跨会话残留；
- **串扰结构性不可达**：每个 worker 各持一份状态，旧 worker 队列里残留的字节只污染它自己（随即被删）。

**验证**：全仓 `grep` 裸 `_parse`（非 `_parseFSM`）/ `rxdata_union` / `crcAccum` / `location_head` / `location_data` = **0 命中**；  
无别的编译单元 `extern` 引用过这些符号。  
**已改**（`SerialWorker.h:62-65`、`SerialWorker.cpp:17-21`、`:172-328` 两个函数体内全部引用）。

**遗留（未删的注释，建议清理）**：`SerialWorker.cpp:175` 的 `//    static uint32_t m_crcAccum = 0xffffffff;` 是**复活陷阱** ——  
它位于 `_parseFSM()` 函数体内，一旦取消注释会**遮蔽**同名成员 ⇒ CRC 累加器又变"进程级一份"，**#19 原样复发**。  
同理 `:18-21` 注释掉的 4 个全局量取消注释后会被类成员遮挡（不改变行为，但成死变量）。建议直接删除、勿留注释（与 #17 口径一致）。

### 20. 空串口名判断写法错误 —— **已修（含连带修：按钮卡死 / 失败文案 / 竞态）**

`SerialWorker.cpp:53`（改前 `:52`）、`mainwindow.cpp:1424-1455`、`:1627-1634`、`:1657`、`SerialWorker.h:40`

```cpp
if(m_portName == NULL)      // ← 报告称"语义不明确"，其实功能上等价于 isEmpty()
```

**§ 报告定性过头：它本来就等价于 `isEmpty()`，不是功能 bug**

`m_portName` 是 `QString`。`NULL` 是空指针常量 ⇒ 重载解析选中  
**`QString::operator==(const char *) const`**（标准指针转换，胜过 `QString(const char*)` / `QByteArray(const char*,int)` 两个用户定义转换）：

```cpp
// qstring.h:1369 （守卫见 :1368 `#if !defined(QT_NO_CAST_FROM_ASCII) && !defined(QT_RESTRICTED_CAST_FROM_ASCII)`）
inline bool QString::operator==(const char *s) const
{ return QString::compare_helper(constData(), size(), s, -1) == 0; }
```

```cpp
// qstring.cpp:6325-6326
    if (!data2)
        return length1;          // ← 返回 size()
```

⇒ 返回 `size()` 再 `== 0` ⇒ **当且仅当为空时为真**。前提已核实：本工程 `.pro/.pri` **未定义**  
`QT_NO_CAST_FROM_ASCII` ⇒ 该重载存在、能编译。  
注意它等价的是 **`isEmpty()`**，**不是** `isNull()`（对 `QString("")`：前者真、后者假）—— 本处要的正是"空"，口径一致。

**§ 报告错的因果链**：#32 的备注写「`PORTNAME` 缺键 → 串口名变字面量 `-1` → **#20 判空失效**」。  
归因歪了：失效的不是"判空写法"，而是**值本身不是空串**；且 #32 已用 `sval` 在源头修掉。

**§ 为什么仍然改**（可读性 / 可移植性）：`== NULL` 走的是 ASCII 隐式转换路径  
（`qstring.h:200`、`:794` 那批 `QT_ASCII_CAST_WARN` 成员），一旦有人定义 `QT_NO_CAST_FROM_ASCII`  
就**直接编译不过**；对读者也不自明。`isEmpty()` 直接表达意图。

**§ 修法（已采用，共 6 处）**

① `SerialWorker.cpp:53` —— `m_portName == NULL` → `m_portName.isEmpty()`（#20 本体）；  
② `SerialWorker.cpp:55-57` —— 空名早退补 `emit signal_connectIsSuccess(false, …)`（原来**什么都不发**）；  
③ `mainwindow.cpp:1444-1451` —— 失败文案不再用 MainWindow **自己的** `m_serial->errorString()`，改用 worker 带回来的 `err`（见⑤）；  
④ `mainwindow.cpp:1627-1634` —— 主窗口侧**预检**：combo 为空 → 弹窗 + `setEnabled(true)` + `return`（不建 worker）；  
⑤ **方案 B（信号带原因）** —— `SerialWorker.h:40` → `signal_connectIsSuccess(bool ok, const QString &err)`；  
`:56` 空名传提示串、`:75` 成功传 `QString()`、`:83` 失败传 `m_serial->errorString()`（**真实 OS 原因**）；  
槽 `mainwindow.h:168` / `mainwindow.cpp:1424` 同步；connect（`:1657`）**改用函数指针版**（签名编译期校验，不怕写错）；  
⑥ **Fix X（线程启动时机）** —— 把 `thread->start()` 从 `setWorkerInThread()` 内挪到调用方 connect 之后。

**§ 根因（报告里没有、修 ④⑥ 时才暴露的竞态）—— 值得记档**

`mainwindow.cpp:1657` 的 `connect(signal_connectIsSuccess → slot_serialConnectIsOk)` 是在  
`setWorkerInThread()` **返回之后**才建立的；而 `setWorkerInThread()`（`SerialWorker.cpp:24-46`）**内部**就  
`thread->start()`。`QThread::started()` 在**新线程**里 emit（`qthread_win.cpp:403`，紧接着 `:405 thr->run()`），  
`worker` 已 `moveToThread(thread)` ⇒ AutoConnection 退化为 **DirectConnection** ⇒  
`slot_openSerialPort()` 在**新线程里立刻同步执行**。空名分支没有任何耗时调用 ⇒ 新线程马上 `emit false`，  
此刻主线程多半**还没跑到 connect** ⇒ 信号无接收者、**被丢弃** ⇒ `slot_serialConnectIsOk` 不跑  
⇒ 按钮停在 `setEnabled(false)`。

**表现**：点"连接"后按钮**偶发永久变灰**（改前是必现）。成功路径因前面隔着 `m_serial->open()`  
（ms 级系统调用）所以实践中侥幸不炸，但**同属这一竞态**。

**因此 ④ 与 ⑥ 配套**：④ 让空名根本走不到 worker（确定性），⑥ 让"建了 worker"之后的信号一定收得到（收口整类竞态）。  
`m_thread`（`SerialWorker.h:58`）此前**只声明未赋值**，⑥ 顺手用上，未加新成员。

**验证**：`SerialWorker.cpp:43` 的 `thread->start()` 已注释；全仓 `startWorkerThread` 只有  
`mainwindow.cpp:1675` 一处调用，且 `:1653`→`:1675` 之间**无 early return**；`signal_connectIsSuccess`  
只有 `:1657` 一处 connect。`QString` 是内建元类型 ⇒ 跨线程队列连接**无需** `qRegisterMetaType`（与 #12 无关）。

**已改**（`SerialWorker.h:26/40`、`SerialWorker.cpp:28/43/48-52/53/56/75/83`、  
`mainwindow.h:168`、`mainwindow.cpp:1424-1455/1627-1634/1657/1675`）。

> 残留（可选、非阻塞）：`mainwindow.cpp:1438-1443` 的旧块用 `#if 0` 保留；若要彻底防"取消注释"，按 #17 口径删掉更好。

### 21. 断开串口时 sleep 2 秒 —— **已修（改为 `waitForBytesWritten`）**

`SerialWorker.cpp:103`（改前 `:93`）

```cpp
sendCMD(DO_DISCONNECT, 0, 0, 0, 0, 0, 0);
std::this_thread::sleep_for(std::chrono::seconds(2));   // ← 阻塞 worker 线程 2 秒
```

**§ 先澄清：它不卡 UI**

`:1669` 那条 `connect(this, SIGNAL(signal_closePort()), m_serialWorker, SLOT(slot_closeSerialPort()))`  
是**跨线程队列连接**（MainWindow 在 GUI 线程、`m_serialWorker` 已 `moveToThread`）⇒ `emit` 只投递事件、  
主线程立刻返回 ⇒ **"界面卡 2 秒"不成立**（报告只说了"阻塞 worker 线程"，没说 UI，但容易误读，故记一笔）。

**§ 真正的害处：这 2 秒里端口一直没关 → 断开后 2 秒内重连必失败**

Windows 上 QSerialPort 是**独占打开**的 —— `qserialport_win.cpp` 的 `open()` 调  
`::CreateFile(..., dwShareMode = 0, ...)`，共享模式为 **0**：

```
t=0.0s  点"断开" → emit signal_closePort()（队列）→ worker 醒来 → 发 DO_DISCONNECT → sleep 2s
t=0..2s 端口仍被旧 worker 占着（独占）
t=1.0s  用户点"连接" → 新 worker → m_serial->open(COMx)
                        ↓ CreateFile 共享模式 0 被拒 → ERROR_ACCESS_DENIED（setError → errorString）
                        → emit(false, "Access is denied.") → 弹"串口连接失败"   ← #20 的 B 方案会把它原样显示
t=2.0s  旧 worker 才 close()
```

⇒ **"断开"后 2 秒内再点"连接"会报打不开串口**。窗口 2 秒，手快就撞上；且  
`_enableSerialUI()` 特意不禁用 `pushBtn_serialConnect`（`mainwindow.cpp:635`）⇒ 按钮一直可点。

> 附带：这 2 秒里旧 worker 也处理不了 `deleteObjAndNewNext()`，旧 `QThread` 多挂 2 秒（`thread` 本就有泄漏 FIXME，`SerialWorker.cpp:26`）。  
> 退出路径不受影响 —— `~MainWindow`（`mainwindow.cpp:100-125`）**不等**串口线程，不会卡退出。

**§ 根因：这 2 秒是在"赌 DO_DISCONNECT 已经发出去了"**

因为 `_send()` 里那句 `m_serial->flush()` **并不保证数据离开驱动**：

```cpp
// qserialport.cpp:1005-1014 文档："writes as much as possible ... without blocking"
// qserialport_win.cpp:396-399  实际实现：
bool QSerialPortPrivate::flush()
{ return _q_startAsyncWrite(); }      // ← 只是"发起"异步写
```

DO_DISCONNECT 帧 27 字节 @115200 ≈ **2.3 ms**，2 s 保守了 ~870 倍。

**§ 修法（已采用）**

```cpp
sendCMD(DO_DISCONNECT, 0, 0, 0, 0, 0, 0);     // TODO: 发给下位机后，应该等下位机ACK后再断开
m_serial->waitForBytesWritten(500);           // bug #21: 等 DO_DISCONNECT 真正发出，代替盲等 2s
m_serial->readAll();
m_serial->close();
```

**为什么这一行就够**（`qserialport_win.cpp` 实读确认）：`sendCMD` 已 `write()` + `flush()`  
⇒ `writeBuffer` 空、**`writeChunkBuffer` 持着该帧、`writeStarted = true`、`WriteFileEx` 在飞**。  
`QSerialPortPrivate::waitForBytesWritten(ms)` 的首个守卫是

```cpp
if (writeBuffer.isEmpty() && writeChunkBuffer.isEmpty())
    return false;                        // 仅当"确实没有在途数据"才早退
```

此处 `writeChunkBuffer` 非空 ⇒ **不会早退**，它会用 `SleepEx(remaining, TRUE)`（可被 IO 完成例程唤醒）  
**一直等到 `WriteFileEx` 完成**才返回 ⇒ 返回即"已交给驱动"。随后 `close()` 不会丢帧。  
`500 ms` 只是超时上限（实际几 ms 就回）。

**效果**：端口**毫秒级**释放 ⇒ 断开后立刻能重连；worker 线程不再被白占 2 s。

**§ 未决（本条剩下的：等 ACK，不在本条目内做）**

`:102` 的 TODO「发给下位机后，应该等下位机 ACK 后再断开」= 用户的**原设计**：  
发 `DO_DISCONNECT` → **等从机回一帧 ACK** → 再 `close()`。本条的 `waitForBytesWritten` 只保证  
"**发出去**"，不保证"**对方收到**"。

现状：`SLAVE_ACK`（`defines.h:142`）只声明无引用；`_data_extraction()`（`SerialWorker.cpp:286-327`）  
无 `SLAVE_ACK` 分支；全仓无任何等 ACK 的代码 ⇒ **协议里的 ACK 机制整体未实现**（用户印象：从机侧对  
`DO_DISCONNECT` 也还没实现）。  
**已整条记档到 `todo.md` TODO 6**（含 3 步做法 + "超时兜底必须有" + 待确认项）。


**验证**：`SerialWorker.cpp:104` 原 `sleep_for` 已注释、`:103` 已换 `waitForBytesWritten(500)`；  
全仓 `sleep_for` 只剩 `mainwindow.cpp:1116`、`UltraSonic.cpp:482`、`UltraWorker.cpp:147`（均与本条无关）。  
**已改**（`SerialWorker.cpp:103`）。

> 残留（可选、非阻塞）：`:6-7` 的 `#include <chrono>` / `#include <thread>` 现已无人使用（仅被 `:104` 注释引用），可删；`:104` 的注释掉的 sleep 亦可删（与 #17 口径一致）。

### 22. 可能空指针 —— **已修（2 处守卫；属"加固"，非必现崩溃，见"可达性"）**

`mainwindow.cpp:2609-2613`（改前 `:2564`，`on_btnSaveOne_clicked`）、`:1045-1052`（连带修：`on_actionClose_triggered`）

```cpp
void MainWindow::on_btnSaveOne_clicked()
{
    // 如果未在AScan工作状态
    if (m_controller->m_worker->getState() == UltraWorker::State::Stopped)   // ← m_controller 可能为 nullptr
        return;
```

`m_controller`（`mainwindow.h:247`）初值 `nullptr`，**唯一置空处**是 `on_actionClose_triggered`（`:1067`）。

**§ 可达性（如实记：不是必现，是窄竞态）**

`btnSaveOne` 在 `tab_sample`（`mainwindow.ui:88-1162`，按钮本身 `:1031`），由  
`_enableUltrasonicUI()`（`mainwindow.cpp:559-590`，作用于 `ui->tab_sample->findChildren<QAbstractButton *>()`）统一开关：

| 时机        | 调用                                                      | btnSaveOne |
| --------- | ------------------------------------------------------- | ---------- |
| 构造        | `:285 _enableUltrasonicUI(false)`                       | 灰          |
| 开设备成功     | `:939 _enableUltrasonicUI(true)`                        | 亮          |
| 关设备       | `:974 _enableUltrasonicUI(false)`（在 `onDeviceClosed` 内） | 灰          |
| 开始采样 / 停止 | `:1085` 亮 / `:1129` 灰                                   | —          |

⇒ **"启动后没开设备就点保存"点不到**（按钮是灰的），这条路不成立。

能撞上的是**关设备之后那"一个事件循环轮次"**，根因是**置空与禁用不同步**：

```
on_actionClose_triggered
   :1066 delete m_controller → ~UltraController（UltraController.cpp:17-26）
                                   m_thread->quit(); m_thread->wait();   ← 主线程阻塞在此
                                   子线程收尾时跑 ~UltraWorker（UltraWorker.cpp:12-16）
                                       emit workerShutdownSuccess() → 跨线程 ⇒ 队列投递
   :1067 m_controller = nullptr;      ← 此刻已空
        ↓ 返回事件循环，才轮到队列里的 onDeviceClosed
   onDeviceClosed → :974 _enableUltrasonicUI(false)   ← 到这才禁用按钮
```

`~UltraWorker` 跑在 **worker 子线程**（`UltraController.cpp:11` 把 `finished → deleteLater` 挂在子线程），  
故那个 emit 必然是**队列**信号 ⇒ 中间隔一轮事件循环，期间 `m_controller` 已空而按钮可能还亮着。

**定性**：窗口 ~1 轮事件循环，手点很难命中，**但不是不可能** ⇒ 属**加固**，不是修必现崩溃。

**§ 修法（已采用，2 处）**

① `mainwindow.cpp:2609-2613`（#22 本体）：

```cpp
void MainWindow::on_btnSaveOne_clicked()
{
    // bug #22: 设备未打开/已关闭时，m_controller==nullptr，而按钮可能仍处于enabled
    if (!m_controller || !m_controller->m_worker)
        return;
    ...
```

② `mainwindow.cpp:1045-1052`（同族，且**触发入口更硬**，故一并修）：

`on_actionClose_triggered` 自己也没守卫，而它的入口 `actionClose` **没有在 handler 里同步禁用**  
（`:943` 开、`:984` 才关，而 `:984` 在队列里）⇒ 理论上可**连点两次**：第二次进来 `m_controller` 已空，  
`:1059 disconnect(m_controller->m_worker, ...)` 崩。修法：守卫提到函数最前 + 顺手同步禁用入口。

```cpp
void MainWindow::on_actionClose_triggered()
{
    // bug #22
    if(!m_controller || !m_controller->m_worker)
        return;

    ui->actionClose->setEnabled(false);      // 与 :984 同向，立即生效，杜绝二次点击
    m_controller->m_worker->stop();          // 原 :1047-1048 的 if 判空已并入上面的守卫
    ...
    delete m_controller;
    m_controller = nullptr;
}
```

> 早退不丢清理：走到守卫时 `m_controller` 已为 `nullptr`，无可 `delete`/`disconnect`；清屏在**第一次**调用已做完。

**§ 其余未加守卫的 deref：不必动（已逐个核）**

全仓 `m_controller->m_worker->...` 约 40 处，除上面两处外**都不可达**：

| 位置                                                          | 为何安全                                                               |
| ----------------------------------------------------------- | ------------------------------------------------------------------ |
| `:1034-1038`（`on_actionOpen_triggered`）                     | 紧接 `:1032 m_controller = new UltraController`，必非空                  |
| `:1092/1105/1118`（暂停/恢复/停止）                                 | 只在对应 action enabled 时可点；`actionStart` 在构造 `:165` 就禁用               |
| `:1153-1371` 那批滑块/复选框/按钮槽                                   | 控件全在 `tab_sample`，由 `_enableUltrasonicUI` 管                        |
| `:1751-1753`（扫查时写 `getSamplePts/Freq/DB`）                   | 在 `on_pushBtn_scanStart_clicked` 内，已被 `:1701 if(!m_controller)` 罩住 |
| `:709`、`:1002-1004`（`_displayData` / `newSamplePointsSlot`） | 由 worker 的 `newSamplePoints` 触发，而 `:1064` 已 `disconnect`；设备关后不再来   |

**验证**：`grep -n "m_controller->m_worker" mainwindow.cpp` 逐个复核；上面两处现均有前置守卫。  
**已改**（`mainwindow.cpp:2611-2613`、`:1047-1051`）。

---

## 🟡 轻微 / 健壮性

### 23. 扫查中止（`index == -1`）未处理 → CScan.dat 句柄泄漏 —— **已修（中止即删文件）**

**位置**

- 记录端：`mainwindow.cpp:732`（`_displayData` 的 `if(m_newLocation_flag && m_binFile)`）
- 收尾端：`mainwindow.cpp:1527-1540`（`slot_receiveLocation` 的 `-2` / `-1` 分支）
- 中止入口：`mainwindow.cpp:1769-1775`（`on_pushBtn_scanStart_clicked` 的 abort 分支）
- 新增 helper：`mainwindow.cpp:899-920 _closeCScanFile()`；声明 `mainwindow.h:95`

**原问题**

`slot_receiveLocation` 原来只处理 `-2`，`-1`（中止）落进裸 `else` 什么都不做：

```cpp
else if(index == -2)   /*扫查完毕*/
{
    ...
    if(!m_newLocation_flag) { m_binFile->close(); delete m_binFile; m_binFile = nullptr; } // 关文件
    else if(m_newLocation_flag) { qDebug() << "...写入文件未完成..."; /* 不关！ */ }       // 泄漏
}
else
{
    // index == -1;
    // FIXME: 没有处理"中止扫查"      ← 作者自己标注
}
```

三个毛病：

1. **`-1` 无处理** ⇒ `m_binFile` 永不 `close()`/`delete` ⇒ 句柄泄漏；下一轮"开始扫查"（`:1740`）直接覆盖指针，上一份文件对象随之泄漏。
2. **`-2` 分支本身也会泄漏**：若此时 `m_newLocation_flag` 恰为 `true`（最后一条 location 尚在队列），走 `else if` **也不关文件**，只打一行 debug。
3. `if(!flag)` / `else if(flag)` 同条件互斥写法别扭。

**为什么会泄漏（时序）**

`m_newLocation_flag` 只在"正在扫查"分支（`index >= 0`，`:1507-1518`）置 `true`，**改前没有任何地方把它清回 `false`**。所以扫查中只要来过一条 location，它就恒为 `true`，`-2` 必然走 `else if` ⇒ **泄漏是常态、关闭是例外**。

**设计决定（用户拍板）**

| 触发               | 含义     | 处理                                 |
| ---------------- | ------ | ---------------------------------- |
| 从机 `index == -2` | 扫查完毕   | **保留** `CScan_*.dat`（数据完整）         |
| 从机 `index == -1` | 中止扫查   | **删除** `CScan_*.dat`（数据不完整，留着也读不了） |
| 点"中止扫查"按钮        | 主机主动中止 | 同 `-1`：**立即**删，不等从机回包              |

**为什么中止的 .dat "读不了"**（若不删就必须面对的问题）

文件头（`:1749-1763`）只写 x/y/z 三轴的 speed/step/start/end + `samplePts`/`sampleFreq`/`dB`，**不含记录条数**。读端 `qvtkwidget.cpp:214-218` 由 `xEnd/xStart/xStep` 反推应读条数：

```cpp
unsigned int XDIM = std::abs(m_scanInfo.xEnd - m_scanInfo.xStart) / m_scanInfo.xStep + 2;
unsigned int YDIM = std::abs(m_scanInfo.yEnd - m_scanInfo.yStart) / m_scanInfo.yStep + 2;
YDIM = (YDIM % 2) ? YDIM + 1 : YDIM;
const unsigned int SampleCount = XDIM * YDIM;
```

然后**固定**读 `SampleCount` 条（`:241`）。中止文件的实际记录数 < `SampleCount`，循环走到 EOF 时 `in.status() != QDataStream::Ok` ⇒ 弹「数据块头部读取失败，文件可能已损坏。」并 `_clearScene(); return;`（`:253-260`）。

⇒ **文件结构本身合法（能一路读到 EOF），但读端"按头推算条数"的算法决定了它必然报错**。与其留着让用户点开就报错，不如删掉。

**修法（已采用）**

① 抽出 `_closeCScanFile(bool aborted)`（`mainwindow.cpp:899-920`，声明 `mainwindow.h:95`），`-2` / `-1` / 中止按钮三处共用：

```cpp
void MainWindow::_closeCScanFile(bool aborted)
{
    m_newLocation_flag = false;
    if(!m_binFile)  return;

    if(!aborted && m_newLocation_flag)
        qWarning() << QStringLiteral("关闭CScan.dat时仍有未写入的location，最后一条可能丢失");

    const QString name = m_binFile->fileName();
    m_binFile->close();
    delete m_binFile;
    m_binFile = nullptr;
    m_newLocation_flag = false;

    if(aborted)                             // 中止 → 丢弃不完整的 .dat
    {
        if(!QFile::remove(name))
            qWarning() << QStringLiteral("中止：删除CScan.dat失败：") << name;
    }
}
```

② `slot_receiveLocation`（`:1527-1540`）：`-2` → `_closeCScanFile(false)`；裸 `else` 改为显式 `else /*index == -1*/` → `_closeCScanFile(true)`。**刻意不写裸 `else`**：将来新增 index 值时不会被静默吞进"中止"。

③ 中止按钮（`:1774`）：abort 分支同样 `_closeCScanFile(true)`。**理由**：主机点中止后能否再收到从机的 `-1` 取决于从机固件；不等它，点下就删，杜绝"从机不回包 ⇒ 文件永远开着"。

④ 开始扫查（`:1744`）复位 `m_newLocation_flag = false`，清掉开串口 / 上一轮残留。

⑤ `qvtkwidget.cpp` **不动**（中止文件已被删，读端不会遇到它）。

**连带修：`m_newLocation_flag` 先清后读 → 告警变死代码**（`mainwindow.cpp:901-913`）

初版实现把 `m_newLocation_flag = false;` 提到函数最前，于是 `:906` 的 `if(!aborted && m_newLocation_flag)` **恒为假** ⇒ 那条「最后一条可能丢失」的 `qWarning` 成了**死代码**，`:913` 的重复清零也随之冗余。**成因**：先清后读。

**修法（已采用）**：先取快照、再清、判据用快照：

```cpp
const bool pending = m_newLocation_flag;   // bug #23: 先取快照，下面立刻清
m_newLocation_flag = false;

if(!m_binFile)
    return;

if(!aborted && pending)                    // bug #23: 用快照判断
    qWarning() << QStringLiteral("关闭CScan.dat时仍有未写入的location，最后一条可能丢失");
...
m_binFile = nullptr;
// （原 :913 的重复 m_newLocation_flag = false; 已删）
```

⇒ 三条路径语义不变，仅救活该告警（行为差异 = 多/少打一行日志，不动数据）。  
**已改**（`mainwindow.cpp:901-907`、`:913` 删除冗余行）。

**其余残留（可选、非阻塞）**

- `:1740` `new QFile` 仍带旧注释 `// FIXME: 内存泄露`，且 `:1741 if(!m_binFile)` 恒假（`new` 失败是抛异常、不返回空）。与本条无关，另计。

### 24. `volatile std::atomic_bool`（及同批 `volatile` 成员）冗余 —— **已修**

`mainwindow.h:250-255`（首条 `m_newLocation_flag` 在 `:250`；早期一行 bullet 里记的 ":249" 是旧行号）

```cpp
volatile std::atomic_bool   m_newLocation_flag{false};
volatile int32_t            m_index;
volatile long long          m_time_us;
volatile float              m_x;
volatile float              m_y;
volatile float              m_z;
```

**问题**

1. `volatile` 加在 `std::atomic_bool` 上**是重复**：`atomic` 本身已保证"每次访问都真的发生"并带顺序语义；C++20 起 `volatile` 限定的 `std::atomic` 更已被弃用。
2. 其余 5 个 `volatile` 也**不是"跨线程保护"**：`volatile` 不提供原子性、不建立 happens-before，给不了任何跨线程保证（真正需要时应改 `std::atomic<T>`）。
3. 更根本：**这 6 个成员没有任何跨线程访问**（见下表），`volatile` / `atomic` 一概用不上。

**线程归属（证据）**

| 动作                                                     | 位置                                                                  | 触发路径                                                                                                                           | 落在哪个线程                               |
| ------------------------------------------------------ | ------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------ | ------------------------------------ |
| 写 `m_newLocation_flag`/`m_index`/`m_time_us`/`m_x,y,z` | `slot_receiveLocation` `:1511-1518`                                 | `SerialWorker::signal_sendLocation` → `connect(m_serialWorker, …, this, SLOT(slot_receiveLocation))`（`:1677-1678`）             | worker→GUI，跨线程 ⇒ **队列** ⇒ **GUI 线程** |
| 读 / 清                                                  | `_displayData` `:732`/`:745`/`:776` 等                               | `UltraWorker::newSamplePoints` → `connect(…, this, &MainWindow::newSamplePointsSlot)`（`:1062`）⇒ `newSamplePointsSlot`（`:1022`） | 同上 ⇒ **GUI 线程**                      |
| 清                                                      | `_closeCScanFile` `:901-902`、`on_pushBtn_scanStart_clicked` `:1745` | 队列槽 / 按钮槽                                                                                                                      | GUI 线程                               |


⇒ **读、写同在 GUI 线程**，连数据竞争都不存在。作者当初写 `volatile`/`atomic` 应是以为 worker 线程会直接读写；但信号是**队列投递**，实际没有。

> 注意：`newSamplePointsSlot` 里的 `m_rwLock.lockForRead()`（`:1026`）保护的是**采样缓冲 `m_ultrasonic`**（真被 worker 写，`UltraWorker.cpp:121-138`），与这批成员无关 —— 那把锁是对的，**别一起删**。

**修法（已采用）**  `mainwindow.h:250-255`

```cpp
/*volatile*/ std::atomic_bool   m_newLocation_flag{false};      // bug #24: 去掉volatile
/*volatile*/ int32_t            m_index = 0;
/*volatile*/ long long          m_time_us = 0;
/*volatile*/ float              m_x = 0;
/*volatile*/ float              m_y = 0;
/*volatile*/ float              m_z = 0;
```

去掉 `volatile`；顺手补 `= 0` 初始值（`m_index` 等原来**无初值**，只靠 `slot_receiveLocation` 首次赋值，有 `m_newLocation_flag` 兜着不会读脏值，补上更稳）。

**影响**：纯声明层清理，**行为零变化**；`if(m_newLocation_flag)`、`m_newLocation_flag = true;` 等写法照旧可用。

**残留（可选、非阻塞）**

- 用 `/*volatile*/` 注释保留痕迹，属"留旧码"写法，与 #17 口径（删干净）略有出入；追求一致可整块去掉。就这条而言注释体量极小、还能自证"此处有意为之"，留着亦无妨。

### 25. 设置窗口用默认 libusb context + 枚举出错即 `return` —— **已修（③④）／①②保留并注释**

`settingswindow.cpp:142-167`（`fillDevicesInfo`）、`:298-364`（`_listdevs`）、`:88`（构造成员枚举）、`:79`/`:134-139`（"刷新"按钮）

**背景：本工程有两套 libusb context（"通行证"）**

| 持有者                   | 怎么来的                                                                                                 | 用在哪                               |
| --------------------- | ---------------------------------------------------------------------------------------------------- | --------------------------------- |
| `UltraWorker`（采集线程）   | `UltraWorker.h:50 m_context` → `USBContextHolder.cpp:10 libusb_init(&_context)` —— **私人通行证**（非 NULL） | `USBContext.cpp:53 find()` 打开超声板子 |
| `SettingsWindow`（GUI） | `settingswindow.cpp:148 libusb_init(NULL)` —— **默认通行证**                                              | `:153` 列设备、`:332` 打开板子读名字         |

libusb 1.0.26 里两者**互相独立**，`libusb_exit(NULL)` 只回收默认那张、**不动** worker 的 ⇒ "混用"**本身不会崩**。所以本条的重点不在"崩溃"，而在下面 4 个具体问题。

**问题清单**

| # | 位置                   | 是什么                                                                              | 后果                                                                                  |
| - | -------------------- | -------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------- |
| ① | `:148`／`:156`／`:165` | 每调一次 `fillDevicesInfo()` 就 `libusb_init(NULL)`→`libusb_exit(NULL)` 建/销一个 context | 白费功夫（Windows 上等于重扫驱动栈）+ GUI 线程卡顿；**不影响正确性**                                         |
| ② | `:332`               | worker 已用私人通行证开着板子，这里又用默认通行证 `NULL` 打开**同一块**（只为读产品名）                            | 多余；若驱动**独占**则返回 `NULL` → `:337 continue` → **板子从列表消失**；两 handle 分属两 context         |
| ③ | `:345`               | `:332` 已 open 到手，读字符串描述符失败就 `return` —— **句柄没关就走**                               | ①**句柄泄漏**；②`return` 从 `_listdevs()` 整个退出 ⇒ `:314` 的 `while` 立即结束，后面设备一个不列           |
| ④ | `:322`               | 读设备描述符失败就 `return`。**注意该行在 VID 过滤 `:328` 之前**，对**系统里每个** USB 设备都执行               | 系统里**任一无关设备**（键盘/集线器/虚拟设备…）读失败 → **整个列表作废，板子轮不到**；且 `:300` 已 `clear()` ⇒ 上次认出的板子也没了 |

**严重度取决于使用流程（用户实测）**

- **主流程（绝大多数）：先插设备 → 再开软件。** 枚举发生在**启动时**（`mainwindow.cpp:57 new SettingsWindow` → `settingswindow.cpp:88`）。此时 ④/③ 一触发 ⇒ **一开机列表就是空的**；且顺序不变 ⇒ **再点刷新也一样**，除非拔掉那个坏设备。⇒ **直接开不了设备。**
- **少数流程：先开软件 → 后插设备 → settings → 刷新。** 同上 ⇒ **刷新后认不出刚插的板子**。

⇒ ③/④ 从"轻微"升为**真 bug**（能挡用户开设备）；①②仍是"多余/脆弱"。

**修法（③④ 已改）**

```cpp
// ④ settingswindow.cpp:322
        if (r < 0)
        {
            fprintf(stderr, "failed to get device descriptor");
            continue;                            // 原 return —— 只跳过这个设备
        }

// ③ settingswindow.cpp:345
        if (r < 0)
        {
            fprintf(stderr, "failed to get string descriptor");
            libusb_close(devhandle);             // 新增：先关句柄（原路径漏关）
            continue;                            // 原 return
        }
        if(devhandle != nullptr)
            libusb_close(devhandle);             // 正常路径的关，保留不动
```

**①②保留、只加注释**（`settingswindow.cpp:148`/`:156`/`:165` 与 `:332`，`UltraWorker.h:50`）：

- ① 改它的收益在主流程为 **0**（启动只枚举 1 次），风险却全压在那条唯一用得上的"先开后插"刷新路径上 ⇒ **不动**。若真要动，必须先把 `libusb_init/exit` 移到构造/析构，再实测三步：①开软件(不插)→插板→刷新能认出；②拔掉→刷新消失；③再插→刷新出现。任一步失败即回退。
- ② 只在"设备采集中又开 settings 点刷新"时才撞（`mainwindow.cpp:1167-1170 on_actionSettings_triggered` 无守卫），保留即可。
- 已加的注释：`:148 // usb默认通行证`、`:156`/`:165 // 注销`、`UltraWorker.h:50 // usb私有通行证`。

**验证（改后）**

1. 先插板子 → 开软件 → settings → 板子在列表 ✅
2. 先开软件(不插) → 插板子 → 刷新 → 板子出现 ✅
3. 插一个别的 U 盘 → 刷新 → **板子仍在列表**（以前一个坏设备会把整表清空）✅

**残留（可选、非阻塞）**

- `devhandle`（`:309`）在 `libusb_close` 后**未置 `nullptr`**；因每次用前必在 `:332` 重新赋值、且 `:329`/`continue` 路径不会用到它，**当前安全**（此为改前既有写法，本次未动）。
- `refresh()`（`:134-139`）**丢弃 `fillDevicesInfo()` 的返回值**；combo 为空时没有提示，用户只能反复点刷新猜。可加一行提示，属增强。

### 26. `LargeCurvature` KUKA 后处理 —— **原描述已更正（"写出空行"不成立）；待修**

**触发与 UI**：`mainwindow.cpp:2544-2589 on_pBtn_openSrcDatFile_clicked`  
UI 是 `mainwindow.ui:2542` 按钮 `pBtn_openSrcDatFile` —— 位于 tab「3D」（`mainwindow.ui:2476 tab_3D`）左上角 `QGroupBox name="groupBox"`（标题「后处理」，`:2497`）里，**只显示图标**（`openCScan.png`，`text` 为空）。

**它实际做什么**（用真实样例 `build-AaronUSD_rpi-…-Release/chuiwei719.src|.dat` 逐行核对）

| 输入               | 输出                        | 变换                                                                                                                                                                                                                                                            |
| ---------------- | ------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `chuiwei719.src` | `chuiwei719_new.src`      | ① 第一个 `;FOLD LIN TagN` 组前插 `DECL INT RET`＋`;FOLD INI…`＋`PTP XHOME` 初始化块（`:56-88`）；② 第二个组前插 `RSI_CREATE/RSI_ON` 块（`:93-109`）；③ 每个 `;FOLD LIN TagN … Tool[x]:<名> Base[y]` → `Tool[x] Base[1]`（`:61/:97/:116`）；④ 末行 → `RSI_OFF/$OUT[100]=TRUE/END` 块（`:119-129`） |
| `chuiwei719.dat` | `_media.dat` → `_new.dat` | ① 第 5 行前插 EXTERNAL DECLARATIONS 块（`:178-192`）；② `,s ,t` → `,s 0,t`（`:245/:260`）；`TOOL_NO x,BASE_NO y,` → `TOOL_NO 1,BASE_NO 1,`（`:251/:265`）                                                                                                                  |

⇒ 产出的是一份 **RSI 就绪、把全部运动切到 `Base[1]`** 的 KUKA 程序（`DEF…END` / `DEFDAT` 结构完整）。

**它隐含的输入结构假设**（= 原「全依赖固定行号」的真实含义）

- `.src`：**4 行头**（`&ACCESS/&REL/&PARAM/DEF`）＋ **每 9 行一组**的 `;FOLD LIN TagN` 组（组头在第 5,14,23,… 行）＋ **末行 `END`**。样例 `chuiwei719.src` = 20093 行 = 4 ＋ 9×2232 ＋ 1 ✅
- `.dat`：**4 行头** ＋ `DECL E6POS XTag0` / `DECL FDAT FTag0` / `DECL LDAT LCPDAT1` ＋ **其后 E6POS/FDAT 严格交替**。样例 `chuiwei719.dat` ✅

**原描述更正**：原写「输入行数不足时会写出**空行**」——**不成立**。已用分支穷尽性模拟核实（含"`newline` 跨轮保留"这一细节）：三个循环对 `lineCnt` 的划分是**穷尽**的，任何行数下每轮都至少命中一个分支 ⇒ 不会留下未赋值的 `newline`。真正的症状是**结果错**：

1. **末行被 END 块覆盖**（`:119-129`）：`if(lineCnt == lineCntSrc)` 与前面所有分支**并列且排最后**，行数不足时（如 `N=5`/`N=14`）会把该行本该命中的 `B5`/`B14` 关键块**吞掉**。
2. **结构不符 ⇒ 输出错，且完全静默**（只进 `qDebug`，UI 无提示）。
3. **`newline` 未每轮重置**（`:46`/`:172`/`:231`）—— 当前靠"分支恰好穷尽"侥幸不发作；一旦有人改条件就会**静默重复上一行**。建议循环内 `lineCnt++;` 后加 `newline = line + "\n";` 作默认透传（**零行为变化**，只是拆掉地雷）。

**新发现（同模块，`mainwindow.cpp` 槽内）**

- **"必须成对"没真正校验**：`:2556 if(fileNames.size() %2 != 0)` 只判**个数奇偶** ⇒ 选两个 `.src`（或两个 `.dat`）也会通过。
- **死变量**：`:2546-2547 srcFileName/datFileName` 赋值后从未被读（`:2571`/`:2576` 用的是 `fileName`）。
- **取消对话框也弹框**：`:2550` 取消 ⇒ `fileNames` 空 ⇒ `0%2==0` 不拦 ⇒ 仍弹「后处理文件为：」。
- **正则脆弱**：`:61/:97/:116` 的 `Tool\[(\d+)\]:[^B]+Base\[(\d+)\]`，`[^B]+` 在**工具名含大写 `B`** 时失配 ⇒ **静默不替换** `Base`。

**状态**：**未改代码**。经用户决定：**本条不处理**（大曲率模块整体未完成，"操作 KUKA 机器人"的部分另立计划）。

### 27. `_clearScene()` 不清 A 扫描对话框 —— **已修（一行接上 `_closeAscanDialog()`）**

**位置**：`qvtkwidget.cpp:1149-1213 _clearScene()`、`:1265-1343 _showAscanDialog()`、`:1345-1351 _closeAscanDialog()`、`:1071-1084 setPickAscanMode()`；成员 `qvtkwidget.h:137 m_ascanDialog`、`:136 m_pickAscanMode`

**对话框的生命周期（现状）**

- **建/更新**：`_showAscanDialog`（`:1265`）；由 `setPickAscanMode(true)`（`:1108`）或点击体数据（`:1425`）触发
- **关**：只有两条路 —— ① 取消勾选 → `setPickAscanMode(false)`（`:1076-1083`）→ `close()`；② 用户自己关窗 → `WA_DeleteOnClose`（`:1296`）→ `finished` lambda（`:1322-1340`）清指针
- `finished` 在 `close()` 内**同步**触发：先清 `m_ascanDialog`/`m_ascanPlot`，之后才 `deleteLater` ⇒ 正常路径**不会**悬垂

**问题**：`openFile()`（`:128`）在重载新文件前调 `_clearScene()`（`:157` 等），但 **`_clearScene()` 完全不碰 `m_ascanDialog`** ⇒

1. **旧 A 扫描窗口留在屏幕上**，标题/波形仍是**上一份文件**的（"留旧窗口" ✓ 真）
2. `_clearScene()` 把 `m_pickIndicatorLine/Actor/Mapper` 置空（`:1171-1177`），但 **`m_pickAscanMode` 仍为 `true`** ⇒ 模式"半死"：指示线不再出现（`_updatePickIndicator:1355` 直接 return），点击却仍会更新那个旧对话框

**描述更正**：原写"**悬垂指针**"——**不成立**（同 #26 的"空行"一样，症状描述不准）。`m_ascanDialog` 是 `this`(QVtkwidget) 的子对象、`m_ascanPlot` 是 `dlg` 的子对象；关窗时 `finished` 先清指针、之后才 `deleteLater`，不存在"已删还被解引用"。真实症状是**陈旧窗口 + 模式状态不一致**。

**关键线索**：`_closeAscanDialog()`（`:1345-1351`）**写好了、也声明了（`qvtkwidget.h:84`），却从未被任何地方调用** —— 它正是为"打开新文件前先关掉它"预留的接口，只是没接上。

**修法（最小）**：在 `_clearScene()` 开头调用它

```cpp
void QVtkwidget::_clearScene()
{
    // 0. 先关掉 A 扫描对话框（它显示的是上一份文件的数据）
    this->_closeAscanDialog();
    ...
```

效果：`_closeAscanDialog` → `close()` → `finished` lambda（`:1322-1340`）连带清 `m_ascanDialog`/`m_ascanPlot`、隐藏指示线、**`m_pickAscanMode = false`**、同步取消 `checkBox_selectAscanPt` ⇒ 上面 1、2 一并解决。

**可选加固**：`_closeAscanDialog` 目前**依赖 `finished` 才清指针**；而 `QDialog::closeEvent` 仅在 `isVisible()` 时才走 `reject()`→`finished`（隐藏状态直接 accept，不发信号）。本项目中对话框总是 `show()` 过，实践无碍；若要更稳，可在 `_closeAscanDialog` 里先摘指针：

```cpp
void QVtkwidget::_closeAscanDialog()
{
    if (m_ascanDialog)
    {
        QDialog* dlg = m_ascanDialog;
        m_ascanDialog = nullptr;     // 先摘，不依赖 finished
        m_ascanPlot   = nullptr;
        dlg->close();                // WA_DeleteOnClose ⇒ deleteLater
    }
}
```

**已改**（`qvtkwidget.cpp:1151-1153`）：在 `_clearScene()` 开头加 `this->_closeAscanDialog();`。  
可选加固（先摘指针再 `close`）**未做** —— 属可选，对话框在本项目中总是 `show()` 过、`finished` 必发，不做也对。

### 28. `autoAdjustRangeChanged()` 把**信号**当函数调用 —— **已修**

`surfacegraph.cpp:115-116`（原记 `:108`，行号已变），位于 `SurfaceGraph::fillScanProxy()` 末尾

```cpp
m_graph->axisX()->autoAdjustRangeChanged(true);
m_graph->axisZ()->autoAdjustRangeChanged(true);
```


**为什么是 bug（Qt 5.14.2 源码核实）**

- `qabstract3daxis.h:53` `Q_PROPERTY(bool autoAdjustRange READ isAutoAdjustRange WRITE setAutoAdjustRange **NOTIFY autoAdjustRangeChanged**)` —— 即 `autoAdjustRangeChanged` 是 **NOTIFY 信号**（`.h:107 Q_SIGNALS:` / `:114`），真正的 setter 是 `setAutoAdjustRange`
- `qabstract3daxis.cpp:379-385`：信号是在 setter 里被 `emit` 的：  
  `void setAutoAdjustRange(bool a){ if(d->m_autoAdjust!=a){ d->m_autoAdjust=a; emit autoAdjustRangeChanged(a);} }`
- `qobjectdefs.h:93` `#define Q_SIGNALS public …` ⇒ **直接调用信号能编译**，但只是"发信号"、**不改状态**
- 全仓 `grep autoAdjustRange` **只有这两行、无任何 `connect`** ⇒ **纯空操作**

**意图**：让 X/Z 轴自动跟随扫查网格。对照 `:108 m_graph->axisY()->setRange(0.0f, 2.0f)` —— Qt 的 `setRange/setMin/setMax` 内部都会顺带 `setAutoAdjustRange(false)`（`.cpp:250/:343/:359`），Y 因此被锁死；作者想让 X/Z 不被这样锁住。

**修法（已采用）**

```cpp
m_graph->axisX()->setAutoAdjustRange(true);     // :115
m_graph->axisZ()->setAutoAdjustRange(true);     // :116
```

**⚠️ 当前行为零变化（须知）**：`QAbstract3DAxisPrivate::m_autoAdjust` **默认即 `true`**（`.cpp:408`），且全仓**从未对 X/Z 调过 `setRange/setMin/setMax`** ⇒ 它们一直是 `true`；而 `setAutoAdjustRange` 内部 `if (m_autoAdjust != autoAdjust)` 会**提前 return**。本次修的是"**意图表达错误**"（原写法看着像设置、其实什么都没做）；将来一旦 X/Z 被 `setRange`（或在 3D 视图里拖动轴改了范围），这两行才真正生效。

**残留（可选、非阻塞）**：这两行落在 `#if 1`（`:97`）… `#endif`（`:113`）**之外**，而该 `#if` **没有 `#else`**，属空守卫。可删掉 `:97`/`:113`，或把两行挪进块内，保持一致。**未做**。

**已改**（`surfacegraph.cpp:115-116`）。

**调用链（备忘）**：`MainWindow::on_checkBox_scanShow_stateChanged`（`mainwindow.cpp:2078`）→ `:2111 m_scan3dWidget->makeScanGrid(...)` → `Scan3DWidget::makeScanGrid`（`scan3dwidget.cpp:162`）→ `:172 m_modifier->fillScanProxy(...)` → `SurfaceGraph::fillScanProxy`（`surfacegraph.cpp:39`，本条目所在函数）。即**只在勾选「显示扫查窗口」时执行一次**。

---

## 📌 补充（修复过程中新发现）

### 29. 扫查点推进用「永不重置」的 static 计数器 —— **已修（+ 连带修一处整数除零）**

`mainwindow.cpp:2526-2543`（原记 `:2487-2494`）、`scanShowWidget.cpp:127-136`（原记 `:126-131`）

```cpp
// 改前
void MainWindow::on_pushButton_clicked()
{
    // 更新扫描显示
    static int j =0;                            // ← 永不重置、永不设上限
    m_scanShowWidget->updateScanPoint(j);       // 更新扫描点的位置
    m_scanShowWidget->updateScanImageActor(j);  // 更新c扫描图
    j++;
}
```

- `j` 是**函数内静态变量**，跨扫查、跨会话**单调递增、永不回零**；
- 一旦 `j` 超过 `m_xTotal * m_yTotal`，`updateScanImageActor()` 的边界检查**永远提前 return** → **C 扫描图不再更新**（功能失效，不崩溃）；
- `updateScanPoint()` **完全没有边界检查**，选点球会跑出扫查网格；
- 与 **bug #9 同源**：正是这个无上限的 `j`，让 `j == m_xTotal*m_yTotal` 那一刻可达（#9 已把 `>` 改成 `>=`）。

**🆕 连带发现（比"跑出网格"严重）：`updateScanPoint` 会整数除零**

`scanShowWidget.cpp:127-132` 改前：

```cpp
void ScanShowWidget::updateScanPoint(unsigned int index)
{
    m_scanPoint->SetCenter(m_xStart+index%m_xTotal * m_xStep, m_yStart+index/m_xTotal*m_yStep, Zoffset);
    ...
```

`index % m_xTotal` / `index / m_xTotal` 是**整数除法**，而 `m_xTotal` **默认 0**（`scanShowWidget.h:61`），只在
`makeScanActors()` 里赋值（`scanShowWidget.cpp:168-195`），而它**只在 `mainwindow.cpp:2154`（勾选"显示扫查窗口"）时调用**。
⇒ Test 页那个「更新扫描显示」按钮（`mainwindow.ui:2870`）**随时可点**；**没先打开过扫查窗口就点 → `% 0` → 整数除零（UB / 崩溃）**。
（`updateScanImageActor` 靠 `index >= m_xTotal*m_yTotal` 即 `>= 0` 恒真而侥幸安全，**只有 `updateScanPoint` 是漏网的**。
另：`m_scanPoint` 是 `vtkNew<vtkSphereSource>` **值成员**（`scanShowWidget.h:85`），**不存在**空解引用。）

**修法（已采用）**

① `scanShowWidget.cpp:128-131` —— 给 `updateScanPoint` 补两个守卫（与 `updateScanImageActor` 对齐）：

```cpp
    if(m_xTotal == 0 || m_yTotal == 0)          // 防整数除零：makeScanActors 未调用时 m_xTotal 默认 0
        return;
    if(index >= m_xTotal * m_yTotal)            // 防越界：与 updateScanImageActor 一致
        return;
```

② `scanShowWidget.h:41` —— 新增 inline getter 供调用方判边界：

```cpp
    unsigned int totalPoints() const { return m_xTotal * m_yTotal; }
```

③ `mainwindow.cpp:2526-2543` —— 计数器**回绕**（未采用"改成员变量 + 每次扫查复位"那条）：

```cpp
void MainWindow::on_pushButton_clicked()
{
    static unsigned int j = 0;                        // int → unsigned，与接口一致
    const unsigned int total = m_scanShowWidget->totalPoints();
    if(total == 0)                                    // 网格未建 → 早退（同时挡掉两个 update）
    {
        qDebug() << QStringLiteral("扫描网格尚未建立，忽略本次点击");
        return;
    }
    m_scanShowWidget->updateScanPoint(j);
    m_scanShowWidget->updateScanImageActor(j);
    j = (j + 1) % total;                              // 回绕，避免无限增长
}
```

> 语义选择：**回绕**（走完一圈从头来；重涂同一批点是幂等的）。若想"停在最后一个点"则为 `if(j + 1 < total) ++j;`。

**残留（可选）**：若中途重开扫查窗口换了量程，旧 `j` 可能 ≥ 新 `total` ⇒ 该次点击被守卫挡掉、下一次才恢复；可在两个 update 调用前 `j %= total;`。

**另**：这个 Test 按钮 + `static j` 本就是**占位实现**；"按 `m_index` 由数据驱动推进"的正解属 `todo.md` TODO 3（VTK 取代 Scan3DWidget）一线。

**已改**（`scanShowWidget.cpp:128-131`、`scanShowWidget.h:41`、`mainwindow.cpp:2526-2543`）。

### 30. `fillScanProxy` 步进为 0 → 除零 / `(int)inf` 未定义行为 —— **已修**

`surfacegraph.cpp:47-52`（守卫）、`:58`/`:65`（除法）；调用点 `mainwindow.cpp:2108-2121`（原记 `:2069-2082`）

调用链：`mainwindow.cpp:2108-2121` → `Scan3DWidget::makeScanGrid`（`scan3dwidget.cpp:162-176`）→ `SurfaceGraph::fillScanProxy`。

```cpp
58    int xAxisCount = std::abs(xEnd - xStart) / xStep + 1;     // xStep==0 → +inf
65    int zAxisCount = std::abs(yEnd - yStart) / yStep + 1;     // yStep==0 → +inf
```

调用点的守卫**只检查了起止不相等**，没有检查步进是否为 0：

```cpp
2108        if(m_currentMoveSettings.xStart != m_currentMoveSettings.xEnd
2109                && m_currentMoveSettings.yStart != m_currentMoveSettings.yEnd)
```

而 `m_currentMoveSettings.xStep` 初值为 **0**（`mainwindow.h:48`），且 **ini 里的值不会更新它**——`_setSerialUI()`（`mainwindow.cpp:535-555`）先 `blockSignals(true)` 再 `setValue(...)`，因此 `on_dSpinBox_xStep_valueChanged`（`mainwindow.cpp:1920-1926`）不会触发；只有从机回传 `CONFIG_X_STEP`（`mainwindow.cpp:1554-1555`）或用户手动改 spinbox 才会变成真值。而 `xStart`/`xEnd` 可由 `CONFIG_X_START`/`CONFIG_X_END` **单独先到**。

⇒ `xStep == 0` 且 `xStart != xEnd` 时 → `std::abs(Δ)/0.0f = +inf` → `(int)inf` **未定义行为**（与 #10 同类）。

**修法**：在 `SurfaceGraph::fillScanProxy()` 函数体开头（`Q_UNUSED` 之后、除法之前）加守卫：

```cpp
    if(xStep == 0.0f || yStep == 0.0f)
    {
        qWarning() << QStringLiteral("步进为0，无法构建扫查网格") << xStep << yStep;
        return;
    }
```

> 补充：`dSpinBox_xStep` 的 `minimum = 0.1`（`mainwindow.ui:1398`），所以 ini 里 `-1` 的默认值会被 spinbox 自动钳到 0.1 —— **`-1` 这条路径不可达**，真正可达的是 **0**。

**已改**（`surfacegraph.cpp:47-52`）。

### 31. 「扫查过程」窗口关闭后 checkbox 不同步（窗口状态双入口）

`mainwindow.cpp:2096`（`on_checkBox_vtkScanShow_stateChanged`）、`mainwindow.cpp:275`（现有连接）、  
`scanShowWidget.h:48`（`signals:`）、`scanShowWidget.cpp`（无 `closeEvent`）

「扫查过程」窗口（`ScanShowWidget`）的**关闭按钮**与 **`checkBox_vtkScanShow`** 是两个互不知情的状态入口。  
同族控件 `Scan3DWidget` 的做法是本工程内**正确**的范式，`ScanShowWidget` 却**三件套一件都没有**：

| 件     | `Scan3DWidget`（有）                                              | `ScanShowWidget`（原缺）                   |
| ----- | -------------------------------------------------------------- | -------------------------------------- |
| 信号    | `scan3dwidget.h:28` `void signal_hidden();`                    | `scanShowWidget.h:48` 的 `signals:` 是空的 |
| 关闭钩子  | `scan3dwidget.cpp:179-184` `closeEvent` → hide + emit + ignore | 无 `closeEvent`                         |
| 回连主窗口 | `mainwindow.cpp:275` → `checkBox_scanShow` 置 Unchecked         | 无对应 `connect`                          |

**表现**：点窗口右上角 X → `QWidget` 默认只 `hide()`（对象不销毁，这点没错），但**没有任何信号回传**  
→ `checkBox_vtkScanShow` 仍停在 Checked → 「复选框显示已勾选、窗口却不见了」。且再打开要**点两下**  
（第一下变 Unchecked 只是 hide 一个已隐藏的窗口，看着毫无反应；第二下才 Checked → `show()`）。

**修法（已采用，与 `Scan3DWidget` 同构）**：

① `scanShowWidget.h`：

```cpp
signals:
    void signal_hidden();

protected:
    virtual void closeEvent(QCloseEvent *event) override;
```

② `scanShowWidget.cpp`（加 `#include <QCloseEvent>`）：

```cpp
void ScanShowWidget::closeEvent(QCloseEvent *event)
{
    this->hide();            // 只隐藏，不销毁（窗口要复用）
    emit signal_hidden();
    event->ignore();
}
```

③ `mainwindow.cpp:275` 旁并列一条：

```cpp
    connect(m_scanShowWidget, &ScanShowWidget::signal_hidden, this,
            [=](){ ui->checkBox_vtkScanShow->setCheckState(Qt::Unchecked); });
```

不会递归：`setCheckState` 只在状态**真的变化**时才发 `stateChanged`，届时  
`on_checkBox_vtkScanShow_stateChanged` 里的 `hide()` 作用于一个已隐藏的窗口，是空操作。  
`QCloseEvent` 已在 `qwidget.h:80` 前向声明，经 `<QVTKOpenGLNativeWidget.h>` 可见，头文件无需额外 include。  
**已按此修改（`scanShowWidget.h:48-52`、`scanShowWidget.cpp:32/266-271`、`mainwindow.cpp:276-277`）。**

> 关联：窗口「是不是独立窗口」由 **#14** 的 parent 取舍决定（带 parent = transient window，  
> 不进程任务栏、随主窗口最小化），与本条无关。

> 备注：`ScanShowWidget` 与 `Scan3DWidget` 功能重叠，后者依赖 Qt Data Visualization —— 见  
> `todo.md` **TODO 3**（用 VTK 取代 `Scan3DWidget`）。

### 32. `SettingsWindow` 读 ini 的「缺键默认值」会静默变成 0 —— **已修**

`SettingsWindow.cpp:226-292`（改前 `:228-262`）

```cpp
// 改前：缺键 → QVariant(-1) → toString() = "-1" → toUInt() 解析失败 → 返回 0（不是 -1！）
settings->value("REFRESHRATE", -1).toString().toUInt(nullptr, 10);
```

"缺键"与"值写坏"都得到 **0**；而同一文件的 `toDouble` 那边 `"-1"` 是**合法数字** ⇒ 得 **-1.0**  
—— 同一份 ini、同一种"缺键"，两种类型给两个不同的东西。后果举例：

| ini 里漏写             | 成员变  | 后果                                                                                                                  |
| ------------------- | ---- | ------------------------------------------------------------------------------------------------------------------- |
| `REFRESHRATE`       | 0    | `UltraSonic.cpp:134` **直接赋值**（不经过 `setRefreshRate` 的 [1,60] 钳位）→ `UltraWorker.cpp:154` `sleep_for(0ms)` ⇒ 采集线程空转、刷屏 |
| `SAMPLEFREQ`        | 0    | `mainwindow.cpp:710` `1.0f/0` = **inf** ⇒ 横坐标全废                                                                     |
| `DB`                | -1.0 | `setDB` 把 <0 钳成 0 ⇒ 静默变 **0 dB**                                                                                    |
| `EXCITATIONVOLTAGE` | 0    | `setExcitationVoltage` 把 <10 钳成 10 ⇒ 静默变 **10 V**                                                                   |

串口段更糟：`portName = value("PORTNAME", -1).toString()` —— `toString()` 对 `-1` 是"成功"的  
⇒ 缺键时串口名变成**字面量字符串 `"-1"`**（不是空串），而 **#20**「空串口名判断写法错误」正靠"是否为空"来判 ⇒ 判断直接失效。

**修法（已采用）**：加一个 `sval` lambda（`SettingsWindow.cpp:213-217`），  
**键不存在**、**键存在但值为空（`KEY=`）**&#x4E24;种情形，均落回"以 settings.ini 标准值写的字符串默认值"：

```cpp
    auto sval = [settings](const char* key, const QString& def) {
        const QString s = settings->value(key, def).toString();
        return s.isEmpty() ? def : s;
    };
```

超声段 `:254-274`、串口段 `:276-292` 全部改用 `sval`（默认值逐条取自 settings.ini）。  
键存在时结果与改前**逐字相同**；旧块用 `#if 0` 保留。  
**残余**：值写坏（如 `REFRESHRATE=abc`）仍会得 0 —— 需 `toUInt(&ok,...)` 判 `ok` 才能盖住，影响小，暂不处理。  
**已改**（`SettingsWindow.cpp:213-217`、`:254-274`、`:276-292`）。

### 33. `FILTER` 的读取进制是 10，与它自己的约定（十六进制）不符 —— **已修**

`SettingsWindow.cpp:266`（改前 `:238`）

`FILTER` 的约定是**十六进制**（`settings.ini:17` 注释 `00=全通，ff=其他`；`setFilter`（`UltraSonic.cpp:421-433`）里比的也是 `0xff`），  
而 `ENVELOPE`（`:264`）、`DETECTOR`（`:265`）读的都是 **base 16** —— 只有 `filter` 写成 **base 10**。  
⇒ 一旦有人照 ENVELOPE/DETECTOR 的写法填 `FILTER=ff`，`toUInt(nullptr,10)` 解析 "ff" **失败 → 静默返回 0**  
⇒ 永远停在"全通"，滤波开不起来。

**修法**：`toUInt(nullptr, 10)` → `toUInt(nullptr, 16)`。  
当前 `FILTER=0` ⇒ 改后仍是 0（全通）⇒ **行为零变化**。  
**已改**（`SettingsWindow.cpp:266`）。

### 34. 「复位」按 delay 基准设 x 轴 → 与全仓 0 基不一致（波形跑出视野）—— **已修**

`mainwindow.cpp:1362-1385`（改前 `:1368`、`:1371-1373`）

波形数据点与闸门都是 **0 基**：

- `_displayData`（`mainwindow.cpp:717`）`x[i] = i * samplePeriod_us` ⇒ 数据落在 **[0, 25] µs**（2000 点 @ 80 MHz = 25 µs 窗口）；
- 启动时轴也是 0 基：`:336 setRange(0.0, xRange_us)`；
- `_refreshWaveGate`（`:829-876`）的闸门比较用 `x[0]` / `x[length-1]`（`:835-839`）；
- "闸门 key → 采样点下标"换算用 `startKey / samplePeriod_us`（`:762-763`）。

**唯独**"复位"（`on_btnReset_clicked`）用 `delayUs` 做基准：

```cpp
// 改前
const double delayUs = m_controller->m_worker->m_ultrasonic->getDelayUs();   // = 66
double left  = delayUs;                        // 66
double right = delayUs + xRange_us;            // 91
ui->plot->xAxis->setRange(left, right);        // 轴 = [66, 91]
```

轴被设成 **[66, 91]**，而数据全在 **[0, 25]** ⇒ **一个点都不在可视区内，画面空白**（DELAYUS=66 时必现，  
66 µs 是 25 µs 窗口的 2.6 倍）。四条 0 基 + 这一条 delay 基，就是不一致的根。

**修法（已采用：改成 0 基）**：删掉 `delayUs` 取值行，`left = 0.0; right = xRange_us;`  
（刻度随之显示 `0.00us ~ 25.00us`，与启动轴、闸门坐标、落盘下标口径统一）。

```cpp
    double left = 0.0;              // 0 基，与 _displayData 的 x[] 和启动轴 [0, xRange_us] 一致
    double right = xRange_us;
    ui->plot->xAxis->setRange(left, right);
```

> 注意：**66 µs 仍然生效** —— `mainwindow.cpp:500` 送进 `doubleSpinBoxDelay` →  
> `on_doubleSpinBoxDelay_valueChanged`（`:1174`）→ `setDelayUs(66)` → 写入硬件延迟寄存器；  
> 只是它**不再参与 x 轴显示**（轴显示"窗口内相对时间"而非"绝对时间 66–91 µs"）。  
> 副作用：`getDelayUs()`（`UltraSonic.cpp:558`）因此暂无调用者（无警告，保留备用）。  
> **备选（未采用）**：若要让 x 轴显示绝对时间，需把 `_displayData` 的 `x[i]`、`_refreshWaveGate` 的比较、  
> 闸门→下标换算一并改成 delay 基 —— 牵动闸门/落盘，属 `todo.md` TODO 4（搁置）范围。

**已改**（`mainwindow.cpp:1373-1375`）。

> 关联：本条（x 轴统一到 0 基）正是 `todo.md` **TODO 4** 里闸门坐标约定所依赖的前提。

### 35. USB 接触不良必崩 —— `UltraSonic::write()` 抛 `USBError` 没人接 —— **已修**

> 本条原记于 `todo.md` **TODO 7**（2026-10-13 建档），2026-10-13 修复后转入本文件。

`UltraSonic.cpp:575-588`（改前）、`UltraWorker.cpp:119`（改前）、`UltraSonic.cpp:246-253`、`mainwindow.cpp:1178-1387`

**性质**：崩溃 / 异常安全 —— **`bug.md` #1、#2 的延伸与收尾**。#1/#2 当时只补了 `read()`，**同一行上的 `write()` 从头到尾没人接**。

**现象**：A 扫描**运行/显示**时，USB 设备接触不良（线松、抖动、瞬时掉线）⇒ **软件崩溃**。

**崩溃链路**（已逐段核实）：

```
m_ultrasonic->write({0xff,0x08,...})      UltraWorker.cpp:119   ← ★ 在 try 之外
  └─ UltraSonic::write()                  UltraSonic.cpp:575-588
       └─ m_device->submit(&request)      UltraSonic.cpp:585
            └─ Device::submit()           AaronUSB/USBDevice.cpp:371
                 └─ BulkTransfer::submit()   AaronUSB/USBBulkTransfer.cpp:60-123
                      ├─ :79   libusb_submit_transfer() != SUCCESS  → throw USBError
                      └─ :119  status ∈ {ERROR, TIMED_OUT, CANCELLED,
                                STALL, NO_DEVICE, OVERFLOW}         → throw USBError
```

异常无人接 ⇒ 逃出 `sampling()` ⇒ QThread 线程入口（非 noexcept）⇒ **`std::terminate()`**。

**四处入口**（本轮全查，此前只知 ①）：

| # | 位置 | 触发场景 | 是否崩溃 |
|---|---|---|---|
| ① | `UltraWorker.cpp:119` —— 采样循环每轮**第一个** USB 操作，在 `try` 之外 | 运行中一抖，下个刷新周期内必崩 | ★ 崩溃（主因） |
| ② | `mainwindow.cpp:1178-1387` 共 **33 处** GUI 线程直接调 `setXXX()` | USB 一坏，在界面上动**任何**下拉框/滑块就崩 | ★ 崩溃 |
| ③ | `UltraSonic.cpp:249-251` —— `~UltraSonic()` 里还有 3 次 `write()` | **关闭设备 / 退出程序**时（`mainwindow.cpp:1077 stop()` → `:1091 delete m_controller` → `~UltraController` quit/wait → 线程退出 → `deleteLater` → `~UltraWorker` → `~UltraSonic`） | ★ 崩溃 |
| ④ | `UltraWorker.cpp:130` / `:136` 的 `continue` | 读取持续失败 | 非崩溃：跳过 `:147 sleep_for` ⇒ **热自旋满核**；跳过 `:149-155` ⇒ **pause 失效** |

> **为什么 ③ 比 ① 更直接**：析构函数默认是 `noexcept(true)`（`UltraSonic` 成员皆 `shared_ptr`/数组/POD）⇒ **在里面抛异常当场 `std::terminate()`**，连"逃出线程"都不用。

**覆盖核对**：全仓共 **7 个 `m_device->submit()` 调用点**，改后逐一确认都被罩住 ——
`:587`（`write()` 内）/ `:601`（`read(ByteCnt_t)`，只被构造函数 `:38/:158/:200` 调用，而构造函数被 `UltraWorker::launch()` 的 `try/catch` 罩住）/ `:626/:645/:664/:683/:702`（`read()` 内，被 worker 的 `try` 罩住）。

> 不可达项：`UltraWorker.cpp:143` 的 `getRawSampleData()` 也在 `try` 之外（`UltraSonic.cpp:734` `default:` 分支 `throw`），但 `setSamplePts`（`:336`）只接受 4000/2000/1000/500/250 ⇒ 不可达，仅记一笔。

**修法（A + B + C 三处，均已实施）**：

- **A（一处治 33 处 + 入口③）** `UltraSonic.cpp:575-596`：让 `write()` **自己吞掉 `USBError` 并返回 `-1`**，不再向上抛。要点：① `:579` 原有的 `throw` 一并改成 `return -1`；② 现有调用方**本来就全部忽略返回值** ⇒ 行为零变化，只是把"崩"变成"这条命令没发出去"；③ `qWarning` 所需的 `<QDebug>` 本就在 `:2`。**`~UltraSonic` 走的就是 `write()` ⇒ 入口③ 随之自动治好。**
- **B（worker 兜底 + 顺手修入口④）** `UltraWorker.cpp:111-176`：`write()` 挪进 `try`；删掉两个 `catch` 里的 `continue`，统一落到 `sleep_for`（**热自旋消失、pause 恢复**）；`unlock()` 只在 `try/catch` 之后收一次（与 #1 口径一致）；`res` 移进循环、初值 `-1`（与旧的 `continue` 语义等价）。
- **C（把"接触不良"变成可见状态）** `UltraWorker.h:41/:65-66` 新增信号 `workerDeviceLost()` + 计数器 `m_usbFailCount`（`kMaxUsbFailures = 3`）；`UltraWorker.cpp` 在 `unlock()` 后统计**连续**失败（成功一次即清零），达阈值即 `emit workerDeviceLost()` + `break`；`mainwindow.cpp:1023-1043` 新增槽 `onDeviceLost()`（连接 `:1086`、断开 `:1113`）—— 停采样、恢复工具栏到"已停止"状态、`_enableUltrasonicUI(false)`、状态栏提示 + 弹窗。跨线程由 `QObject::connect` 自动排队到 GUI 线程；槽体**不碰 `m_controller`** ⇒ 即使 worker 已销毁也不会悬垂。

**已改**：`UltraSonic.cpp:575-596`、`UltraWorker.cpp:111-176`、`UltraWorker.h:41/:65-66`、`mainwindow.h:118`、`mainwindow.cpp:1023-1043/:1086/:1113`。
旧实现以 `#if 1 / #else` 形式保留在 `UltraWorker.cpp:178-220`（对照用，与 `surfacegraph.cpp:97` 风格一致）。

**残留（有界，非崩溃）**：

- `USBBulkTransfer.cpp:84-87` 的 `while(!complete) libusb_handle_events(ctx);` 仍**忽略返回值**。已核实 `Transfer::getContext()`（`USBTransfer.cpp:37-40`）返回的是**设备自己的 context**（非默认 context）⇒ 不存在"在错误 context 上等事件 ⇒ 永久死循环"；配合 `timeout = 1000`（`USBTransfer.cpp:17`）**有界**。**保持现状**。
- 失败期间每轮最多耗时 `write 1s + read 1s` ⇒ **N=3 约 4~6 秒**才判定掉线；点"关闭设备"时 `~UltraSonic` 的 3 次 write 再 **+3 秒**。均有限、可接受。
- 计数只认"抛异常"路径（`usbOk`）；`write()` 的 `-1` 返回值与 `read()` 返回 `-1`（短包，`UltraSonic.cpp:619/:638/:657/:676/:695`）**未纳入**。真掉线时 `read()` 会抛 `USBError`，主场景能抓到；仅"半死"状态（OUT 坏而 IN 活、或持续短包）会漏检 —— 如需更严，可把 `linkOk = (write()==LIBUSB_SUCCESS) && 无异常 && res!=-1` 一并纳入计数（未采用）。

**验收**：编译通过；运行中拔 USB / 摇晃接头 → 不崩、波形停住、约 4~6 秒后弹"设备掉线"；该状态下拖滑块/关闭设备/退出程序 → 均不崩；失败期间 CPU 不飙；暂停/恢复仍有效。

---

## 修复优先级建议

1. **采集/退出路径**：1、2、3、4 —— 同一批问题，建议一起修。
2. **内存越界**：5、6、7、8 —— 尽早补边界检查（9、10 已修，见第 4 条）。
3. **跨平台**：11 —— 影响树莓派分支编译。
4. **早期提交已修（本轮补记）**：9、10、14、30 —— 代码在更早的提交里就已改好，`bug.md` 条目当时没同步；本轮已把条目对齐。
5. **本轮已修**：11、12、16、17、18、19、20、21、22、23、24、25、27、28、29、31、32、33、34、**35**（详见各条末尾的"已改"）。其中 **29** 连带修了 `updateScanPoint` 的整数除零；**35** 是 #1/#2 的收尾（`write()` + 关闭/退出路径 + 热自旋），并新增了"设备掉线"可见状态。
6. **待办留档（不改代码）**：13（误报）、15（前提/invariant）、26（用户决定不处理）；闸门相关统一见 `todo.md` TODO 4。
7. **已转入 todo**：21 剩下的「等从机 ACK 再断开」→ `todo.md` **TODO 6**；「不再依赖 QtDataVisualization，后续改 VTK」→ `todo.md` **TODO 3**。
8. **反向转入**：`todo.md` 原 **TODO 7**（USB 接触不良崩溃）已于 2026-10-13 修复并转入本文件 → **#35**；`todo.md` 中该条已删除。
