#ifndef ULTRAWORKER_H
#define ULTRAWORKER_H

#include <QObject>
#include <QElapsedTimer>
#include <QMutex>
#include <QWaitCondition>
#include <QReadWriteLock>
#include <atomic>
#include <memory>
#include <vector>

#include "cinchdevice.h"     // 代表具体的超声设备（Cinch 双串口）
#include "settingswindow.h"  // 为了获得 UltraSettings

/*
 * 线程worker类
 *      包含一个设备类（CinchDevice）
 *      负责moveToThread
 *
 * 与 AaronUSD_ai 的差别只在设备层：原来是 libusb + Cypress 批量传输，
 * 现在是两条串口 + AT 指令。对上层暴露的信号（newSamplePoints）完全不变，
 * 所以 mainwindow 一行都不用改。
 */
class UltraWorker : public QObject
{
    Q_OBJECT
public:
    enum State
    {
        Stopped,
        Running,
        Paused,
    };

public:
    explicit UltraWorker(QObject *parent = nullptr);
    ~UltraWorker() override;

    // 串口设备没有 vid/pid 概念，保留这个重载只为兼容旧调用
    void launch(uint16_t _vid, uint16_t _pid);
    void launch(SettingsWindow::UltraSettings _settings);
    State getState() const;

signals:
    void workerLaunchSuccess();
    void workerLaunchFailed();
    void workerShutdownSuccess();
    void newSamplePoints(const int16_t* pts, unsigned int length);
    void workerDeviceLost();        // 串口设备掉线
    void logMessage(const QString &text);   // 设备层日志（状态栏用）

public slots:
    void start();           // 开始采集
    void stop();            // 停止采集
    void pause();
    void resume();
    void sampling();        // 耗时操作，while run

public:
    // 成员名沿用 m_ultrasonic：mainwindow 里 30 多处 m_ultrasonic->xxx() 不用动
    std::shared_ptr<CinchDevice>  m_ultrasonic;

//***************************** 以下只与线程相关

private:
    State           m_state = Stopped;
    std::atomic_bool m_stopFlag;
    std::atomic_bool m_pauseFlag;

    QMutex          m_mutex;
    QWaitCondition  m_condition;

    static constexpr int kMaxEmptyPolls = 300;  // 连续空轮询（约 3s）判掉线
    int m_emptyPolls = 0;

    // 发出指针后立刻被下一帧覆盖会造成撕裂。用 8 个槽轮转，
    // 上层排队连接拿到数据时至少还有 8 帧余量。
    static constexpr int kSlots = 8;
    std::vector<std::vector<int16_t>> m_slots;
    int m_slotIdx = 0;

    // 「只保留最新帧」限流：上一帧还没被界面取走就丢弃新帧，不再 emit。
    // 设备 100+fps 而界面只按 30Hz 画，不限流的话信号队列会无限堆积，
    // 内存上涨、显示越来越滞后。采集循环本身照常全速跑，只是不发罢了。
    std::atomic_bool m_framePending{false};

    // 界面拉取用的「最新一帧」（写者：采集线程；读者：界面线程）
    QMutex             m_latestLock;
    std::vector<int16_t> m_latest;
    quint64            m_latestSeq = 0;

public:
    // 界面按自己的节拍「拉取」最新一帧。
    //
    // 为什么不用信号推送：信号是 QueuedConnection，投递到主线程事件队列后
    // 要和 QTimer 事件竞争，实测出现「定时器跑了 146 次、却 134 次没看到新帧」
    // 的错位，显示只有 1.6fps。改成按需拉取后，界面每次节拍都能确定拿到
    // 当前最新数据，与事件队列顺序无关。
    //
    // out 会被填成最新一帧；seq 返回该帧的序号，界面据此判断是否有更新。
    // 返回 false 表示还没有任何帧。
    bool fetchLatestFrame(QVector<int16_t> &out, quint64 *seq = nullptr);
    quint64 latestSeq() const { return m_latestSeq; }   // 诊断用

    // 界面取走一帧后调用（保留兼容；拉取模式不再需要）
    void ackFrame() { m_framePending = false; }

    // 诊断：产帧间隔（判断设备侧供帧是均匀还是成簇）
    QElapsedTimer m_emitClock;
    qint64        m_emitGapSum = 0;
    qint64        m_emitGapMax = 0;
    quint64       m_emitGapN   = 0;
    qint64 emitGapAvg() const { return m_emitGapN ? (m_emitGapSum / qint64(m_emitGapN)) : 0; }
    qint64 emitGapMax() const { return m_emitGapMax; }

    QReadWriteLock  m_rwLock;   // 保留声明；采集与绘制已解耦，不再用它互斥
};

#endif // ULTRAWORKER_H
