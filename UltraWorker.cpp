#include "UltraWorker.h"

#include <QThread>
#include <QDebug>
#include <QElapsedTimer>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>

UltraWorker::UltraWorker(QObject *parent) : QObject(parent)
{
    m_slots.resize(kSlots);
}

UltraWorker::~UltraWorker()
{
    qDebug() << "UltraWorker::~UltraWorker(): " << QThread::currentThread();
    if (m_ultrasonic)
        m_ultrasonic->close();
    emit workerShutdownSuccess();
}

//------------------------------------------------------------------------------
// 打开设备
//
// 串口设备没有 vid/pid，端口由 UltraSettings 的 cmdPort/dataPort 给出；
// 两个都空时按 USB VID/PID 自动识别（CH340 = 指令端，STM32 CDC = 接收端）。
//------------------------------------------------------------------------------
void UltraWorker::launch(uint16_t _vid, uint16_t _pid)
{
    Q_UNUSED(_vid) Q_UNUSED(_pid)

    SettingsWindow::UltraSettings s;
    s.cmdPort.clear();
    s.dataPort.clear();
    launch(s);
}

void UltraWorker::launch(SettingsWindow::UltraSettings _settings)
{
    try
    {
        m_ultrasonic = std::make_shared<CinchDevice>();

        QString cmd = _settings.cmdPort;
        QString dat = _settings.dataPort;
        if (cmd.isEmpty() && dat.isEmpty()) {
            CinchDevice::detectPorts(&cmd, &dat);
            qInfo() << QStringLiteral("自动识别串口: cmd=") << cmd << QStringLiteral(" data=") << dat;
        }
        if (cmd.isEmpty() && dat.isEmpty()) {
            qWarning() << QStringLiteral("没有可用的采集串口");
            emit workerLaunchFailed();
            m_ultrasonic.reset();
            return;
        }

        QString err;
        if (!m_ultrasonic->open(cmd, dat, &err)) {
            qWarning() << QStringLiteral("打开设备失败: ") << err;
            emit logMessage(QStringLiteral("打开设备失败：%1").arg(err));
            emit workerLaunchFailed();
            m_ultrasonic.reset();
            return;
        }

        // 把 ini 里的参数灌进设备（这一步在数据口关闭状态下做，
        // 所以 AT 能一条条收到 OK；startStream 时还会整批再下发一次兜底）
        m_ultrasonic->setSampleFreq(_settings.sampleFreq);
        m_ultrasonic->setSamplePts(_settings.samplePts);
        m_ultrasonic->setDelayUs(_settings.delayUs);
        m_ultrasonic->setExcitationVoltage(_settings.extVoltage);
        m_ultrasonic->setPulseWidth(_settings.pulseWidth);
        m_ultrasonic->setPulseCnt(_settings.pulseCnt);
        m_ultrasonic->setPulseFreq(_settings.pulseFreq);
        m_ultrasonic->setTransducerType(_settings.transducerType);
        m_ultrasonic->setFilter(_settings.filter);
        m_ultrasonic->setDamp(_settings.damp);
        m_ultrasonic->setDB(_settings.dB);
        m_ultrasonic->setPRZ(_settings.prz);
        m_ultrasonic->setEnvelope(_settings.envelope);
        m_ultrasonic->setDetector(_settings.detector);
        m_ultrasonic->setRefreshRate(_settings.refreshRate);

        emit logMessage(QStringLiteral("设备已打开：指令端 %1，接收端 %2")
                            .arg(cmd, dat.isEmpty() ? cmd : dat));
        emit workerLaunchSuccess();
    }
    catch (std::exception& x)
    {
        std::cout << "cannot open device: " << x.what() << std::endl;
        emit workerLaunchFailed();
        m_ultrasonic.reset();
    }
}

UltraWorker::State UltraWorker::getState() const
{
    return m_state;
}

void UltraWorker::start()
{
    qDebug() << "\tstart(): " << QThread::currentThread();

    // GUI 子系统没有控制台，qDebug 看不到；自检时把关键判断落盘
    if (FILE *f = fopen("worker_dbg.log", "a")) {
        fprintf(f, "start(): ultrasonic=%p isOpen=%d\n",
                (void *)m_ultrasonic.get(),
                m_ultrasonic ? int(m_ultrasonic->isOpen()) : -1);
        fclose(f);
    }

    if (!m_ultrasonic || !m_ultrasonic->isOpen()) {
        emit logMessage(QStringLiteral("设备未打开，无法开始采集"));
        return;
    }

    m_stopFlag = false;
    m_pauseFlag = false;
    m_state = Running;
    m_emptyPolls = 0;
    m_framePending = false;     // 新一次采集，清掉上一轮残留的限流标志

    // 下发参数 → 开数据口 → AT+MWAVEFORM
    QString err;
    if (!m_ultrasonic->startStream(&err)) {
        if (FILE *f = fopen("worker_dbg.log", "a")) {
            fprintf(f, "startStream FAILED: %s\n", err.toUtf8().constData());
            fclose(f);
        }
        emit logMessage(QStringLiteral("启动推流失败：%1").arg(err));
        m_state = Stopped;
        return;
    }
    if (FILE *f = fopen("worker_dbg.log", "a")) {
        fprintf(f, "startStream ok, err='%s'\n", err.toUtf8().constData());
        fclose(f);
    }
    if (!err.isEmpty())
        emit logMessage(err);

    emit logMessage(QStringLiteral("开始采集：%1 点/帧，等效采样 %2 MHz，帧间隔 %3 ms")
                        .arg(m_ultrasonic->getSamplePts())
                        .arg(m_ultrasonic->getSampleFreq(), 0, 'f', 2)
                        .arg(m_ultrasonic->getRefreshRate()));

    this->sampling();
}

//------------------------------------------------------------------------------
// 界面拉取最新一帧
//------------------------------------------------------------------------------
bool UltraWorker::fetchLatestFrame(QVector<int16_t> &out, quint64 *seq)
{
    QMutexLocker lk(&m_latestLock);
    if (m_latestSeq == 0 || m_latest.empty())
        return false;

    out.resize(int(m_latest.size()));
    std::memcpy(out.data(), m_latest.data(), m_latest.size() * sizeof(int16_t));
    if (seq)
        *seq = m_latestSeq;
    return true;
}

void UltraWorker::stop()
{
    qDebug() << "\tstop(): " << QThread::currentThread();

    if (m_ultrasonic)
        m_ultrasonic->stopStream();

    if(m_state == Running)
    {
        m_stopFlag = true;
        m_condition.wakeAll();
    }
}

void UltraWorker::pause()
{
    qDebug() << "\tpause(): " << QThread::currentThread();

    if(m_state == Running)
    {
        m_pauseFlag = true;
    }
}

void UltraWorker::resume()
{
    qDebug() << "\tresume(): " << QThread::currentThread();

    if(m_state == Running)
    {
        m_pauseFlag = false;
        m_condition.wakeAll();
    }
}

//------------------------------------------------------------------------------
// 采样循环
//
// 设备是自走推流的（AT+MWAVEFORM 之后按 AT+TW 的间隔吐帧），所以这里不需要
// 每帧发一次请求 —— 这正是原 libusb 版本每帧 write+read 的往返开销所在。
// pollFrame(10) 会阻塞最多 10ms 等数据，没有数据就返回 false，
// 循环自然按 10ms 节奏空转，不会烧 CPU。
//------------------------------------------------------------------------------
void UltraWorker::sampling()
{
    qDebug() << "\tsampling(): " << QThread::currentThread();

    if (FILE *f = fopen("worker_dbg.log", "a")) {
        fprintf(f, "sampling() enter\n");
        fclose(f);
    }

    while(!m_stopFlag)
    {
        if (!m_ultrasonic) {
            break;
        }

        bool got = false;
        size_t len = 0;

        // 不再加 m_rwLock：pollFrame 只动 CinchDevice 自己的缓冲，本线程独占。
        // 原来这里 lockForWrite 会等界面把上一帧画完，一帧 250ms 就把采集
        // 压到 3~4fps —— 设备侧明明是 40fps。
        try
        {
            got = m_ultrasonic->pollFrame(10);
            if (got)
                len = m_ultrasonic->m_actualPointLength;
        }
        catch (std::exception &e)
        {
            qDebug() << "poll error: " << e.what();
            got = false;
        }

        if (got && len > 0 && !m_stopFlag)
        {
            m_emptyPolls = 0;

            // 拷到轮转槽里再发指针，避免上层还在用时被下一帧覆盖
            std::vector<int16_t> &slot = m_slots[size_t(m_slotIdx)];
            if (slot.size() != len)
                slot.resize(len);
            const int16_t *src = m_ultrasonic->getRawSampleData();
            if (src)
                std::copy(src, src + len, slot.begin());
            const int idx = m_slotIdx;
            m_slotIdx = (m_slotIdx + 1) % kSlots;

            // 给界面拉取用的副本。加锁只保护一次 4KB 拷贝（微秒级），
            // 界面那边同样只拷 4KB，两边不会互相拖慢。
            {
                QMutexLocker lk(&m_latestLock);
                m_latest.assign(src ? src : m_slots[size_t(idx)].data(),
                                (src ? src : m_slots[size_t(idx)].data()) + len);
                ++m_latestSeq;
            }

            // 诊断：产帧间隔
            if (m_emitClock.isValid()) {
                const qint64 gap = m_emitClock.elapsed();
                m_emitGapSum += gap;
                ++m_emitGapN;
                if (gap > m_emitGapMax) m_emitGapMax = gap;
            }
            m_emitClock.restart();

            // 信号仍保留：AI 的 64 帧滑动窗口靠它填充
            emit newSamplePoints(m_slots[size_t(idx)].data(), unsigned(len));
        }
        else if (!got)
        {
            // 连续三秒没有一帧：设备可能只推了一帧就停了，或被拔掉
            if (++m_emptyPolls >= kMaxEmptyPolls) {
                qWarning() << QStringLiteral("连续无波形，判定设备掉线");
                emit logMessage(QStringLiteral("超过 3 秒没有收到波形，已停止采集。"
                                               "请检查串口连接后重新打开设备。"));
                emit workerDeviceLost();
                break;
            }
        }

        if(m_pauseFlag)
        {
            m_mutex.lock();
            m_condition.wait(&m_mutex);
            m_mutex.unlock();
        }
    }
    m_pauseFlag = false;
    m_stopFlag = false;
    m_state = Stopped;

    qDebug() << "UltraWorker::sampling([[[exit]]]): " << QThread::currentThread();
}
