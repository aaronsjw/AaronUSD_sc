#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QThread>
#include <QElapsedTimer>            // 鼠标拖动下发延迟us限流
//#include <QtDataVisualization>
#include "qcustomplot.h"
#include "porositymaterial.h"       // 孔隙率材料库

#include "ascanbuffer.h"            // 64帧AScan滑动窗口
#include "onnxmodels.h"             // 推理模型
#include <QFutureWatcher>   // 能否用class声明，把include放到cpp中？
#include <memory>
#include <QJsonArray>       // AiChat


class HelpWindow;
class SettingsWindow;
class Scan3DWidget;
class QSerialPort;
class SerialWorker;
//class Q3DScatter;
class VolumetricModifier;
class QVtkwidget;
class WaveGate;
class ScanShowWidget;
class LargeCurvature;       // 大曲率模块
class AudioCapture;         // 语音识别模块
class UltraController;
class PorosityWizard;       // 孔隙率评估向导
class QMouseEvent;
class AiChat;               //


#define CUSTOM_LINE_COLORS   15
#define GCP_CUSTOM_LINE_COLORS 4



QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE


/*
 * 主界面
 */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    struct MoveSettings
    {
        uint32_t    xSpeed  =0;     // mm/s
        uint32_t    ySpeed  =0;
        uint32_t    zSpeed  =0;
        float       xStep   =0;      // mm
        float       yStep   =0.0f;
        float       zStep   =0.0f;
        float       xStart  =0.0f;     // mm
        float       xEnd    =0.0f;
        float       yStart  =0.0f;
        float       yEnd    =0.0f;
        float       zStart  =0.0f;
        float       zEnd    =0.0f;
        bool        xSpeed_flag =false;
        bool        ySpeed_flag =false;
        bool        zSpeed_flag =false;
        bool        xStep_flag  =false;
        bool        yStep_flag  =false;
        bool        zStep_flag  =false;
        bool        xStart_flag =false;
        bool        xEnd_flag   =false;
        bool        yStart_flag =false;
        bool        yEnd_flag   =false;
        bool        zStart_flag =false;
        bool        zEnd_flag   =false;
    };

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

protected:
    void closeEvent(QCloseEvent *event) override;   // 录音中关闭程序会崩溃


private:
    void setAppSize(int wMargin, int hMargin);  // 设置界面尺寸
    void createUI();                            // 建立QT_UI界面
    void setupPlot();                           // 建立A-Scan波形图
    void setupVtkWidget();                      // 建立3D选项卡

    void _setUltrasonicUI() const;          // 打开usb设备成功slot中，根据Settings，设置UI控件（sample选项卡）初值
    void _setSerialUI() const;
    void _enableUltrasonicUI(bool) const;
    void _enableVtkUI(bool) const;          // TODO: 加一个vtk初值
    void _enableSerialUI(bool) const;
    void _fillPortsInfo(QComboBox* combox); // 填充串口控件初始值

    void _displayData(const int16_t* pts, unsigned int length);     // 绘制&保存A-Scan
    void _refreshWaveGate(const QVector<double>& x, const unsigned int length, const double samplePeriod_us) const;
    void _refreshstatusBar() const;
    void _closeCScanFile(bool aborted);         // bug #23: 关CScan.dat并复位标记，-2/-1共用

    void _applyDelayDrag();                         // 把当前拖拽延迟写入控件
    bool _hitAnyWaveGate(const QPoint& pos) const;  // 鼠标是否落在闸门上
    void _shiftVisibleGates(double dxUs);           // 延迟变化时同步平移界波/层波/底波闸门

    void _setupAudioCapture();          // 创建语音识别模块






signals:
    // MainWindow信号===>worker
    void startSamplingSignal();

    // MainWindow信号===>Serial
    void signal_deleteObjAndNewNext();
    void signal_closePort();
    void signal_sendCMD(uint16_t,float,float,uint32_t,uint32_t,int32_t,int32_t);


public:
    // 仅供 --autostart 无人值守自检：依次触发「打开设备」和「开始采集」，
    // 走的是与工具栏按钮完全相同的槽函数，不绕过任何界面逻辑。
    void autostartForTest();

    // --autostart 自检统计：到达界面的帧数/帧长/峰值
    quint64 m_dbgFrames = 0;
    int     m_dbgLastLen = 0;
    int     m_dbgLastPeak = 0;
    quint64 drawFrames() const { return m_drawFrames; }   // 实际绘制帧数
    quint64 lastSeq() const { return m_lastSeq; }         // 界面最后画到的序号
    quint64 workerSeq() const;                            // 采集线程已产出的帧序号
    qint64  workerGapAvg() const;                         // 采集线程产帧间隔均值(ms)
    qint64  workerGapMax() const;                         // 采集线程产帧间隔最大值(ms)
    qint64  drawSpanAvg() const                           // 相邻两次绘制的平均间隔(ms)
    {
        const quint64 n = (m_drawFrames > 1) ? (m_drawFrames - 1) : 0;
        return n ? (m_drawSpanSum / qint64(n)) : 0;
    }
    int     renderIntervalMs() const { return m_renderIntervalMs; }
    qint64  slotGapAvg() const { return m_slotGapN ? (m_slotGapSum / qint64(m_slotGapN)) : 0; }
    qint64  slotGapMax() const { return m_slotGapMax; }
    qint64  drawCostAvg() const { return m_drawFrames ? (m_drawCostSum / qint64(m_drawFrames)) : 0; }
    qint64  drawCostMax() const { return m_drawCostMax; }
    quint64 throttled() const { return m_throttled; }

    // 基准：强制同步重绘一次，返回耗时(ms)，用来量 QCustomPlot 的真实绘制成本
    qint64 plotBench(int times = 1);
    bool   isPlottingNow() const { return isPlotting; }

    // _displayData 分段耗时（ns 累计），用于定位绘制瓶颈
    quint64 m_profVec = 0, m_profSet = 0, m_profGate = 0, m_profReplot = 0, m_profN = 0;
    quint64 m_tickCount = 0;      // onRenderTick 被调用次数（诊断定时器是否跑满）
    quint64 m_skipNoFrame = 0;    // 因「没有新帧」而跳过的次数
    quint64 m_skipNotPlot = 0;    // 因「isPlotting==false」跳过
    quint64 m_skipNoLen = 0;      // 因「帧长为 0」跳过
    quint64 m_slotNs = 0;         // newSamplePointsSlot 累计耗时(ns)
    qint64  m_tickSpanMs = 0;     // 从首次 tick 到最近一次 tick 的时长

private slots:
    void onDeviceOpenSuccess();
    void onDeviceOpenFail();
    void onDeviceClosed();
    void onDeviceLost();    // 连续USB失败，判定设备掉线
    void newSamplePointsSlot(const int16_t* pts, unsigned int length);
    void onRenderTick();    // 按固定节拍绘制最新帧（采集与绘制解耦）


    /*** "工具栏" slots ***/
    void on_actionOpen_triggered();
    void on_actionClose_triggered();
    void on_actionStart_triggered();
    void on_actionPause_triggered();
    void on_actionResume_triggered();
    void on_actionStop_triggered();
    void on_actionHelp_triggered();
    void on_actionSettings_triggered();
    void on_actionFullScreen_triggered(bool checked);

    /*** "Sample" slots ***/
    void on_comboFreq_currentTextChanged(const QString &arg1);              // 采样频率
    void on_spinBoxExtVoltage_valueChanged(int vol);                        // 激励电压
    void on_doubleSpinBoxDelay_valueChanged(double arg1);                   // delay
    void on_sliderRefresh_valueChanged(int value);                          // 刷新率
    void on_spinBoxPRZ_valueChanged(int arg1);                              // 脉冲重复频率
    void on_spinBoxPulseCnt_valueChanged(int _cnt);                         // 脉冲个数
    void on_spinBoxPulseWidth_valueChanged(int _ns);                        // 单脉冲宽度
    void on_spinBoxPulseFreq_valueChanged(int _ns);                         // 脉冲间隔频率
    void on_comboDamp_currentTextChanged(const QString &arg1);              // 阻尼
    void on_comboEnvelope_currentTextChanged(const QString &arg1);          // 包络
    void on_comboBoxSamplePts_currentTextChanged(const QString &arg1);      // 采样点
    void on_comboDetector_currentTextChanged(const QString &arg1);          // 检波方式
    void on_comboTransducerType_currentTextChanged(const QString &arg1);    // 换能器类型
    void on_comboFilter_currentTextChanged(const QString &arg1);            // 滤波器

    /*** "Sample-ultrasonic" slots ***/
    void on_btnLeft_clicked();                              // 左移
    void on_btnRight_clicked();                             // 右移
    void on_btnLLeft_clicked();                             // 左左移
    void on_btnRRight_clicked();                            // 右右移
    void on_btnExtend_clicked();                            // x轴展开
    void on_btnCompress_clicked();                          // x轴压缩
    void on_btndBAdd_clicked();                             // +dB
    void on_btndBSub_clicked();                             // -dB
    void on_btnReset_clicked();                             // 重置
    void on_checkBox_Twave_stateChanged(int arg1);          // 全波闸门显示
    void on_checkBox_Fwave_stateChanged(int arg1);          // 界波闸门显示
    void on_checkBox_Iwave_stateChanged(int arg1);          // 层波闸门显示
    void on_checkBox_Bwave_stateChanged(int arg1);          // 底波闸门显示
    void on_checkBox_gateTracking_stateChanged(int arg1);   // 门跟踪，提取全波闸门中的最大值

    void onPlotMousePress(QMouseEvent* event);              // A-Scan水平拖动 = 延迟
    void onPlotMouseMove(QMouseEvent* event);
    void onPlotMouseRelease(QMouseEvent* event);




    /*** serial slots ***/
    void slot_serialConnectIsOk(bool, const QString&);
    void slot_receiveVersion(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    void slot_receiveLocation(int32_t, long long, float, float, float);
    void slot_receiveConfig(float, float, uint32_t, uint32_t, int32_t, int32_t);

    /*** "Move"控件 ***/
    void on_pushBtn_serialConnect_clicked(bool checked);
    void on_pushBtn_scanStart_clicked(bool checked);
    void on_pushBtn_scanPause_clicked(bool checked);
    void on_pushButton_moveCancel_clicked();
    void on_pushButton_xPos_clicked();
    void on_pushButton_xNeg_clicked();
    void on_pushButton_xStart_clicked();
    void on_pushButton_xEnd_clicked();
    void on_pushButton_yPos_clicked();
    void on_pushButton_yNeg_clicked();
    void on_pushButton_yStart_clicked();
    void on_pushButton_yEnd_clicked();
    void on_pushButton_zPos_clicked();
    void on_pushButton_zNeg_clicked();
    void on_pushButton_zStart_clicked();
    void on_pushButton_zEnd_clicked();
    void on_pushButton_setHome_clicked();
    void on_pushButton_moveRel_clicked();
    void on_pushButton_moveAbs_clicked();

    /*** "Move"配置 ***/
    void on_spinBox_xSpeed_valueChanged(int arg1);
    void on_spinBox_ySpeed_valueChanged(int arg1);
    void on_spinBox_zSpeed_valueChanged(int arg1);
    void on_dSpinBox_xStep_valueChanged(double arg1);
    void on_dSpinBox_yStep_valueChanged(double arg1);
    void on_dSpinBox_zStep_valueChanged(double arg1);
    void on_pushButton_updateSettings_clicked();
    void on_pushButton_requireSettings_clicked();
    void on_pushButton_set_xStart_clicked();
    void on_pushButton_set_xEnd_clicked();
    void on_pushButton_set_yStart_clicked();
    void on_pushButton_set_yEnd_clicked();
    void on_pushButton_set_zStart_clicked();
    void on_pushButton_set_zEnd_clicked();
    void on_checkBox_scanShow_stateChanged(int arg1);

    /*** "vtk" slots ***/
    void on_pBtn_openVtkFile_clicked();
    void on_pushButton_testQt_clicked();
    void on_pushButton_toImage_clicked();
    void on_hSlider_opacity_valueChanged(int value);
    void on_checkBox_slices_stateChanged(int arg1);
    //    void on_pushButton_slicesReset_clicked();
    void on_pBtn_saveVtkFile_clicked();
    void on_checkBox_defectSurface_stateChanged(int arg1);  // 显示缺陷等值面
    void on_checkBox_selectAscanPt_stateChanged(int arg1);  // 体扫描对应的AScan窗口



    /*** 总tabwidget ***/
    void on_tabWiget_Control_currentChanged(int index);     // 选项卡切换

    // 后加的
    void on_checkBox_vtkScanShow_stateChanged(int arg1);
    void on_pushButton_clicked();




    /*** "大曲率" slots ***/
    void on_pBtn_openSrcDatFile_clicked();

    /*** "语音识别" slots ***/
    void on_pushButton_AudioInput_toggled(bool checked);




private:
    Ui::MainWindow      *ui;
    HelpWindow          *m_helpWindow = nullptr;        // 帮助窗口
    SettingsWindow      *m_settingsWindow = nullptr;    // 参数配置窗口
    Scan3DWidget        *m_scan3dWidget = nullptr;      // 动态扫查窗口，QtDataVisualization
    ScanShowWidget      *m_scanShowWidget = nullptr;    // FIXME: 动态扫查窗口，vtk
    UltraController     *m_controller = nullptr;        // FIXME: 改成智能指针？

    /*volatile*/ std::atomic_bool   m_newLocation_flag{false};      // bug #24: 去掉volatile
    /*volatile*/ int32_t            m_index = 0;
    /*volatile*/ long long          m_time_us = 0;
    /*volatile*/ float              m_x = 0;
    /*volatile*/ float              m_y = 0;
    /*volatile*/ float              m_z = 0;

    /* Main info */
    bool    isOpened = false;       // 是否打开设备
    bool    isPlotting = false;     // 是否正在绘制
    double  m_xScale = 1.0;         // 显示范围，1%~100%
    double  m_xOffset = 0.0;        // x轴显示偏移

    //------------------------------------------------------------------
    // 采集与绘制解耦（解决「设备 40fps、界面只有 3~4 帧」）
    //
    //   worker 线程：pollFrame 收到帧 → emit（只搬运，不等待界面）
    //   newSamplePointsSlot：memcpy 到 m_frameBuf → 距上次绘制 ≥25ms 就画，
    //                        否则直接 return（丢中间帧）
    //
    // 好处：画得慢只会掉显示帧，绝不会反压采集线程；
    //       界面永远显示最新数据。
    //
    // 曾经用「30Hz 定时器主动拉取最新帧」实现，实测显示只有 12 帧（1.6fps）：
    // 采集 191 帧、slot 执行 191 次且单次仅 0.001ms，但定时器 147 次判定里
    // 135 次「序号没变」—— 定时器与 191 个 queued 信号事件在同一个主线程
    // 事件队列里互相延后，定时器被拖到 46.8ms 一拍，且每拍都恰好落在两帧之间。
    // 结论：定时器这条路是多余的，帧到达本身就是最准的节拍。
    //------------------------------------------------------------------
    QTimer          *m_renderTimer   = nullptr;  // 保留对象，不再启动（见下方说明）
    QVector<int16_t> m_frameBuf;                 // 本帧副本（主线程独占）
    int              m_frameLen      = 0;
    bool             m_hasNewFrame   = false;
    quint64          m_lastSeq       = 0;        // 已绘制的最新帧序号（诊断用）
    quint64          m_drawFrames    = 0;        // 已绘制帧数（自检用）
    int              m_renderIntervalMs = 20;    // 最小绘制间隔，即显示上限 50fps
    QElapsedTimer    m_drawClock;                // 上次绘制时刻（节流用）
    qint64           m_drawSpanSum   = 0;        // 相邻两次绘制的累计间隔（自检用）
    // 诊断：slot 到达间隔 / 被节流丢弃次数 / 单次绘制总耗时
    QElapsedTimer    m_slotClock;
    qint64           m_slotGapSum    = 0;
    qint64           m_slotGapMax    = 0;
    quint64          m_slotGapN      = 0;
    quint64          m_throttled     = 0;
    qint64           m_drawCostSum   = 0;
    qint64           m_drawCostMax   = 0;

    // 闸门
    WaveGate        *m_Twave = nullptr;
    WaveGate        *m_Fwave = nullptr;
    WaveGate        *m_Iwave = nullptr;
    WaveGate        *m_Bwave = nullptr;
    QFile           *m_binFile = nullptr;
    QDataStream     m_binOut;
    int             m_isRecording = 0;          // FIXME: 记录A-Scan波形，不一定需要
    QCPItemTracer   *m_TwaveTracer = nullptr;

    // AScan水平拖动 = 调延迟
    bool    m_delayDragging = false;    // 是否正在拖拽调延迟
    int     m_dragLastX     = 0;        // 上一次鼠标 x（像素）
    int     m_dragTotalPx   = 0;        // 本次累计位移，用于区分单击/拖动
    double  m_dragDelayUs   = 0.0;      // 拖拽中的延迟（µs，保留小数）
    double  m_pendingGateShiftUs = 0.0; // 待随下一帧一起移动的闸门位移（µs）
    QElapsedTimer m_dragTimer;          // 下发限流





    /*** Serial ***/
    bool            m_serialConnected = false;
    QSerialPort     *m_serial = nullptr;
    SerialWorker    *m_serialWorker = nullptr;
    MoveSettings    m_currentMoveSettings;


    /*** vtk ***/
    QVtkwidget          *m_vtkWidget = nullptr;


    /*** 大曲率 ***/
    LargeCurvature      *m_largeCurvature = nullptr;


    /*** 语音识别 ***/
    AudioCapture        *m_audioCapture = nullptr;


    /* Line colors */
    QColor line_colors[CUSTOM_LINE_COLORS];
    QColor gui_colors[GCP_CUSTOM_LINE_COLORS];


#pragma region 记录AScan波形到csv和nde模块 {
private slots:
    void on_btnSaveImg_clicked();                           // 保存截图
    void on_btnSaveOne_clicked();                           // 保存一条AScan波形到csv文件
    void on_btnSaveMany_toggled(bool checked);           // 记录多条AScan波形到csv文件

private:
    void _setRecordingTimer();          // 初始化记录定时器
    void _startManyRecording();         // 开始记录（倒计时结束后调用）
    void _stopManyRecording();          // 停止记录、保存csv和nde、清理
    QVector<double> _getCurrentWaveformValues() const;                  // 从customplot中获取一帧波形幅值序列
    void _writeOneWaveToBuffer();                                       // 写入一帧波形到m_waveBuffer
    void _saveManyToCSV(const QVector<QVector<double>>& waves,
                        const QString& baseFileName = QString()) const;     // 多帧保存到csv文件
    void _saveManyToNDE(const QVector<QVector<double>>& waves,
                        const QString& baseFileName = QString()) const;     // 多帧保存到nde文件
    // 连续记录相关
private:
    QTimer       *m_manyRecordTimer;        // 记录定时器，间隔=1000/记录帧频(ms)
    QTimer       *m_countdownDisplayTimer;  // 倒计时显示定时器，先倒计时，再触发记录
    bool          m_manyRecording;          // 是否正在记录
    int           m_manyTotalRecords;       // 计划记录次数
    int           m_manyRecordedCount;      // 已记录次数
    int           m_manyFrameFreq = 10;     // 本次记录用的帧频(Hz), bug #16
    QVector<QVector<double>> m_waveBuffer;  // 每条波形存入一个 QVector<double>
#pragma endregion }



#pragma region 工件信息处理模块 {
private:
    void _setupSpeciments();            // 初始化加载工件库

private slots:
    void on_btnSpecimens_clicked();

private:
    QString m_currentSpecimenName;          // 当前选用的工件名称
    QJsonObject m_currentSpecimenFields;    // 当前工件json的各字段

#pragma endregion }


// ---------------- 孔隙率评估模块 ----------------
#pragma region 孔隙率评估模块 {

public:
    int poroMaterialCount() const;                                          // 孔隙库的数量
    PoroMaterial poroMaterialAt(int i) const;                               // 孔隙库的第i套材料
    bool upsertPoroMaterial(const PoroMaterial& m, QString* why = nullptr); // 新增/覆盖孔隙曲线
    bool removePoroMaterial(const QString& name);                           // 删除材料，内置材料不能删除
    bool poroTimeDiff(double& dt_us) const;                                 // 获取当前帧界波/底波闸门峰值时刻差，Δt(µs)
    bool poroAttenuation(double& delta_dB, double& aF, double& aB) const;   // 获取当前帧界波/底波幅值与ΔdB

private slots:
    void on_checkBox_porosity_stateChanged(int arg1);       // 孔隙率数值实时显示
    void on_pushButton_poroWizard_clicked();                // 孔隙率评估向导按钮


private:
    void _setupPorosity();                     // 装载孔隙率数据库，<exe>/data/porosity_materials.json
    int    _poroDefaultIndex() const;          // 默认MUT-1公式
    double _gatePeak(const QVector<double>& x, const QVector<double>& y,
                     WaveGate* gate, double* tOut = nullptr) const;                 // 闸门内峰值幅值
    void   _updatePorosityDisplay(double att, double AF, double AB, bool valid);    // 波形图孔隙率数值

private:
    QVector<PoroMaterial> m_poroMaterials;      // 孔隙率模型库
    QCPItemText *m_porosityText = nullptr;      // 右上角实时孔隙率显示
    double       m_poroSmooth   = 0.0;          // 孔隙率EMA平滑值，抑制逐帧跳动
    bool         m_poroClipLatch = false;       // 超量程锁存，防止红/绿逐帧闪烁

#pragma endregion }


// ---------------- AI缺陷评估模块 ----------------
#pragma region AI缺陷评估模型 {

private:
    void _setupAiService();                         // 主窗口构造时，加载模型
    MetaFields _currentMetaFields() const;          // 从m_currentSpecimenFields获取元数据

    void _onAiTick();                               // 1s定时器：条件判断+后台推理，主窗口启动后一直在跑
    void _onAiResult(const PredictResult &res);     // 推理完成，Future启动
    void _refreshAiLabel(const QString &status);    // 更新label
    void _resetAiWindow(const QString &reason);     // 清空64帧AScan滑动窗口

private:
    std::shared_ptr<OnnxModels>     m_onnxModels;               // models由推理子线程、窗口主线程共享
    QFutureWatcher<PredictResult>   *m_aiWatcher = nullptr;     // 推理的Future

    AScanBuffer m_ascanBuffer;          // 64帧AScan滑动窗口
    QTimer      *m_aiTimer = nullptr;   // 1s定时器

    bool    m_aiLoad = false;           // 模型是否加载
    bool    m_aiBusy = false;           // 模型正在推理
    bool    m_aiHasResult = false;      // 推理结果是否有效

    PredictResult   m_lastAiResult;

#pragma endregion }


// ---------------- AI Chat模块 ----------------
#pragma region AiChat模块 {

private:
    enum class AiBackend { Cloud, Master, Edge };
    enum class ChatRole { Ai, User };              // 聊天消息来源：AI / 用户

private slots:
    void on_pushButton_AiBackend_clicked();


private:
    void _setupAiChat();                            // 创建客户端、绑定按钮/回车、欢迎语
    void _sendAiQuestion();                         // 发送（流式中则=停止）
    bool _handleAiCommand(const QString &text);     // 本地命令（模型列表/序号/当前模型）

    QString _aiSystemPrompt() const;                // 构建系统提示词
    QString _aiFallbackAnswer() const;              // 离线模板回答

    // 追加一条纯文本消息：按角色着色（AI 浅绿 / 用户浅蓝），统一左对齐
    void _appendChatPlain(const QString &text, ChatRole role = ChatRole::Ai);

    void _appendChatText(const QString &text);      // 流式追加纯文本（模型增量）
    void _setChatBusy(bool busy);                   // 按钮 发送/停止、输入框启用
    void _saveChatHistory(const QString &user, const QString &assistant);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;   // 聊天框的回车发送

private:
    AiChat     *m_aiChat = nullptr;
    QJsonArray  m_chatHistory;              // 历史上下文，6条
    bool        m_chatStreaming = false;    // 在途：发送按钮、输入框、回车禁止
    QString     m_chatFull;                 // 本次回答全文
    QString     m_chatPendingQuestion;      // 等待回答的问题

    AiBackend   m_aiBackend = AiBackend::Cloud;     // 当前后端


#pragma endregion }



};
#endif // MAINWINDOW_H
