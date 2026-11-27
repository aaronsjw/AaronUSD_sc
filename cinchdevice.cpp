#include "cinchdevice.h"

#include <QElapsedTimer>
#include <QThread>
#include <QMutex>
#include <QSerialPortInfo>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QCoreApplication>
#include <QTextStream>

#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>
#include <cstdio>

#ifdef Q_OS_WIN
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

//==============================================================================
// 参数映射表（唯一需要上台架校准的地方）
//------------------------------------------------------------------------------
//  界面量            原 UltraSonic        Cinch 实际                说明
//  ---------------------------------------------------------------------------
//  采样频率          setSampleFreq(80)    AT+SAMPL(0/1/2)           FPGA 50/100/200M
//                                        -> 等效 6.25/12.5/25 MHz  固定 ÷8 抽取
//  采样点            setSamplePts(2000)   AT+DATA 码 = 点数/1024    1024..16384
//  波形延迟          setDelayUs(12)       AT+D = us × 125           码值单位 8ns（实测标定）
//  激励电压          setExcitationVoltage AT+VOL                    只有 50 / 100 两档
//  重复频率          setPRZ(1000)         AT+FR                     1..2000 Hz
//  脉冲宽度          setPulseWidth(150)   AT+PUL = ns / 10           码值 1..150
//  检波方式          setDetector(0x31)    AT+DEMOD                  见 setDetector
//  滤波              setFilter(0x00)      AT+FILTE 1..5             见 setFilter
//  帧间隔/刷新率     setRefreshRate(20)   AT+TW = ms                直接决定帧率
//  脉冲个数/阻尼/    —— 无对应指令 ——    只记本地值                原设备 FX2 私有寄存器
//  换能器/包络/dB                                                   没有对应 AT
//
//  ⚠ AT+D 已于 2026-11-26 真机标定：码值单位是 **8 ns**，不是 1 ns。
//    实测：设定 0.5/1.0/1.5/2.0 us 时，采集窗起点依次为 4/8/12/16 us，
//    正好是设定值的 8 倍；表面回波恒定落在 24.4 us 绝对时刻（水距约 18 mm）。
//    因此下发码 = us × 125。（原来按 ×1000 发，实际延迟变成 8 倍，
//    12 us 会被当成 96 us，回波整段落在窗外的噪声里 —— 这就是"只看到噪声"的真因。）
//
//  ⚠ AT+PUL = ns/10 仍是假设（按默认码 020 反推），改这个系数不影响其它逻辑。
//==============================================================================

static void logLine(const QString &s)
{
    static QMutex m;
    QMutexLocker lk(&m);
    const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/logs");
    QDir().mkpath(dir);
    QFile f(dir + QStringLiteral("/cinch.log"));
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz "))
           << s << QLatin1Char('\n');
    }
}

#ifdef Q_OS_WIN

//------------------------------------------------------------------------------
// RawDataPort：原生重叠 I/O
//
// 不用 QSerialPort 的原因：同一端口同一时刻，.NET SerialPort 与裸串口都能
// 读到设备 93 字节状态回显，QSerialPort 一个字节都读不到（写却是通的，设备
// 确实执行了命令）。属于 QSerialPort 打开方式/SetCommTimeouts 与 CH340、CDC
// 驱动不兼容，不是协议问题。顺带也去掉了 QSerialPort 的内部读线程。
//------------------------------------------------------------------------------
class RawDataPort
{
public:
    ~RawDataPort() { close(); }

    bool open(const QString &name, QString *err);
    void close();
    bool isOpen() const { return m_h != INVALID_HANDLE_VALUE; }
    bool configure(int baud, int guardMs, bool dtr = true, bool rts = true);
    QByteArray readAvailable(int budgetMs);
    bool waitIdle(int ms);
    bool writeBytes(const QByteArray &data, QString *err);

private:
    bool issueRead();

    HANDLE     m_h = INVALID_HANDLE_VALUE;
    OVERLAPPED m_ovl = {};
    QByteArray m_chunk;
    bool       m_pending = false;
};

bool RawDataPort::open(const QString &name, QString *err)
{
    close();

    const QString path = QStringLiteral("\\\\.\\%1").arg(name);
    m_h = ::CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),
                        GENERIC_READ | GENERIC_WRITE,
                        0, nullptr, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED, nullptr);
    if (m_h == INVALID_HANDLE_VALUE) {
        const DWORD e = ::GetLastError();
        logLine(QStringLiteral("RawDataPort::open %1 失败 err=%2").arg(path).arg(e));
        if (err) *err = QStringLiteral("打开 %1 失败 (err=%2)").arg(path).arg(e);
        return false;
    }

    if (!::SetupComm(m_h, 1 << 20, 1 << 20))
        logLine(QStringLiteral("SetupComm 失败（忽略）"));

    ::PurgeComm(m_h, PURGE_RXCLEAR | PURGE_TXCLEAR);

    //------------------------------------------------------------------
    // 关键：读超时必须设成「有数据就立刻返回」。
    //
    // 默认 COMMTIMEOUTS 全 0 = 不设总超时，重叠 ReadFile 会一直等到
    // 读满 m_chunk(64KB) 才完成（或者报错），于是上层拿到的是攒成
    // 64KB 一簇的帧：65536/4104 ≈ 16 帧一簇、簇间隔约 380ms。
    // 实测「收到字节 262144 = 4×65536」「帧 2~8 全在同一毫秒到达」
    // 都是这个原因，界面自然只剩 1~2 fps。
    //
    // MAXDWORD + 两个 0 是 MSDN 规定的「立即返回缓冲区中已有字节」组合。
    //------------------------------------------------------------------
    COMMTIMEOUTS to = {};
    to.ReadIntervalTimeout         = MAXDWORD;
    to.ReadTotalTimeoutMultiplier  = 0;
    to.ReadTotalTimeoutConstant    = 0;
    to.WriteTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant   = 0;
    if (!::SetCommTimeouts(m_h, &to))
        logLine(QStringLiteral("SetCommTimeouts 失败 err=%1").arg(::GetLastError()));

    m_chunk.resize(65536);

    m_ovl = OVERLAPPED();
    m_ovl.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!m_ovl.hEvent) {
        ::CloseHandle(m_h);
        m_h = INVALID_HANDLE_VALUE;
        if (err) *err = QStringLiteral("CreateEvent 失败");
        return false;
    }

    m_pending = false;
    logLine(QStringLiteral("RawDataPort::open %1 OK").arg(path));
    return true;
}

void RawDataPort::close()
{
    if (m_h == INVALID_HANDLE_VALUE)
        return;

    // 先等挂起的读自然完成：带着挂起 IRP 去 CloseHandle，CDC 驱动会让它一直
    // 等到内部超时（实测 30 秒，界面直接卡死）。停止推流后挂起的读通常
    // 60~70ms 就返回，等一下即可。
    if (m_pending)
        waitIdle(250);

    const HANDLE h  = m_h;
    const HANDLE ev = m_ovl.hEvent;

    // 同步关闭：startStream() 依赖「关掉数据口 → 下发 AT → 再打开」这个序列，
    // 数据口必须真正释放后才能重开，异步关闭会让 openDataPort 撞上 err=5。
    // 前提是 launch() 和 startStream() 在同一线程（见 UltraController），
    // 跨线程 CloseHandle 才会被 CDC 驱动阻塞。
    if (!m_pending) {
        if (ev) ::CloseHandle(ev);
        ::CloseHandle(h);
    } else {
        // 仍有挂起的读：CancelIoEx 后交后台线程，避免主线程被驱动超时拖死。
        std::thread([h, ev]() {
            ::CancelIoEx(h, nullptr);
            ::WaitForSingleObject(ev, 500);
            if (ev) ::CloseHandle(ev);
            ::CloseHandle(h);
        }).detach();
    }

    m_h = INVALID_HANDLE_VALUE;
    m_pending = false;
    m_ovl = {};
    m_chunk.clear();
}

bool RawDataPort::waitIdle(int ms)
{
    if (!m_pending)
        return true;
    QElapsedTimer t;
    t.start();
    while (m_pending && t.elapsed() < ms)
        readAvailable(20);
    return !m_pending;
}

bool RawDataPort::configure(int baud, int guardMs, bool dtr, bool rts)
{
    if (m_h == INVALID_HANDLE_VALUE)
        return false;

    DCB dcb;
    ::ZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength     = sizeof(DCB);
    dcb.BaudRate      = DWORD(baud);
    dcb.fBinary       = TRUE;
    dcb.fParity       = FALSE;
    dcb.ByteSize      = 8;
    dcb.Parity        = NOPARITY;
    dcb.StopBits      = ONESTOPBIT;
    dcb.fDtrControl   = dtr ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
    dcb.fRtsControl   = rts ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
    dcb.fOutxCtsFlow  = FALSE;
    dcb.fOutxDsrFlow  = FALSE;
    dcb.fOutX         = FALSE;
    dcb.fInX          = FALSE;
    dcb.fAbortOnError = FALSE;

    // SetCommState 会向设备发线序请求，个别固件不响应就会一直等；
    // 放后台线程做，主线程最多等 guardMs，超时也不影响裸读。
    const HANDLE h = m_h;
    std::shared_ptr<std::atomic<int>> flag = std::make_shared<std::atomic<int>>(0);
    std::thread th([h, dcb, flag]() mutable {
        flag->store(::SetCommState(h, &dcb) ? 1 : 2);
    });
    th.detach();

    QElapsedTimer t;
    t.start();
    while (flag->load() == 0 && t.elapsed() < guardMs)
        ::Sleep(5);

    const int r = flag->load();
    if (r != 1)
        logLine(QStringLiteral("SetCommState %1（继续裸读）")
                    .arg(r == 0 ? QStringLiteral("超时") : QStringLiteral("失败")));
    return r == 1;
}

bool RawDataPort::issueRead()
{
    if (m_h == INVALID_HANDLE_VALUE)
        return false;

    ::ResetEvent(m_ovl.hEvent);

    DWORD got = 0;
    const BOOL ok = ::ReadFile(m_h, m_chunk.data(), DWORD(m_chunk.size()), &got, &m_ovl);
    if (!ok) {
        const DWORD e = ::GetLastError();
        if (e != ERROR_IO_PENDING) {
            logLine(QStringLiteral("ReadFile 失败 err=%1").arg(e));
            return false;
        }
    }
    m_pending = true;
    if (ok)
        ::SetEvent(m_ovl.hEvent);   // 立即完成时事件不会自动置位
    return true;
}

QByteArray RawDataPort::readAvailable(int budgetMs)
{
    QByteArray out;
    if (m_h == INVALID_HANDLE_VALUE)
        return out;

    QElapsedTimer t;
    t.start();
    int idle = 0;

    for (int guard = 0; guard < 64; ++guard) {
        if (!m_pending && !issueRead())
            break;

        const int remain = budgetMs - int(t.elapsed());
        const DWORD r = ::WaitForSingleObject(m_ovl.hEvent,
                                              remain > 0 ? DWORD(remain) : 0);
        if (r == WAIT_OBJECT_0) {
            DWORD got = 0;
            if (!::GetOverlappedResult(m_h, &m_ovl, &got, FALSE)) {
                m_pending = false;
                ::ResetEvent(m_ovl.hEvent);
                break;
            }
            m_pending = false;
            ::ResetEvent(m_ovl.hEvent);
            if (got == 0) {
                if (++idle > 3)
                    break;
                continue;
            }
            idle = 0;
            out.append(m_chunk.constData(), int(got));
            continue;               // 还有数据就接着收
        }
        if (r == WAIT_TIMEOUT)
            break;                  // 预算用完，m_pending 保持，下次接着等
        break;
    }
    return out;
}

bool RawDataPort::writeBytes(const QByteArray &data, QString *err)
{
    if (m_h == INVALID_HANDLE_VALUE)
        return false;

    HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) {
        if (err) *err = QStringLiteral("CreateEvent 失败");
        return false;
    }

    OVERLAPPED ov;
    ::ZeroMemory(&ov, sizeof(ov));
    ov.hEvent = ev;

    DWORD wrote = 0;
    BOOL ok = ::WriteFile(m_h, data.constData(), DWORD(data.size()), &wrote, &ov);
    if (!ok) {
        const DWORD e = ::GetLastError();
        if (e == ERROR_IO_PENDING) {
            if (::WaitForSingleObject(ev, 500) == WAIT_OBJECT_0)
                ok = ::GetOverlappedResult(m_h, &ov, &wrote, FALSE);
            else
                ::CancelIoEx(m_h, &ov);
        }
        if (!ok) {
            if (err) *err = QStringLiteral("WriteFile 失败 (err=%1)").arg(::GetLastError());
            ::CloseHandle(ev);
            return false;
        }
    }
    ::CloseHandle(ev);
    return wrote == DWORD(data.size());
}

//------------------------------------------------------------------------------
// CmdPort：指令端薄封装（内部就是 RawDataPort）
//------------------------------------------------------------------------------
class CmdPort
{
public:
    bool open(const QString &name)
    {
        QString err;
        if (!m_raw.open(name, &err)) {
            m_err = err;
            return false;
        }
        m_raw.configure(115200, 800);
        m_open = true;
        return true;
    }

    void close() { m_raw.close(); m_open = false; }
    bool isOpen() const { return m_open; }

    qint64 write(const QByteArray &d)
    {
        QString err;
        if (!m_raw.writeBytes(d, &err)) {
            m_err = err;
            return -1;
        }
        return d.size();
    }

    void clear()
    {
        m_rx.clear();
        m_raw.readAvailable(0);
    }

    QByteArray takeRx()
    {
        const QByteArray d = m_rx;
        m_rx.clear();
        return d;
    }

    bool waitForReadyRead(int ms)
    {
        QElapsedTimer t;
        t.start();
        do {
            m_rx += m_raw.readAvailable(qMin(30, qMax(1, ms)));
            if (!m_rx.isEmpty())
                return true;
            QThread::msleep(2);
        } while (t.elapsed() < ms);
        return false;
    }

    QString errorString() const { return m_err; }

private:
    RawDataPort m_raw;
    QByteArray  m_rx;
    QString     m_err;
    bool        m_open = false;
};

#endif // Q_OS_WIN

//==============================================================================
// CinchDevice
//==============================================================================

CinchDevice::CinchDevice()
    : m_paramLock(new QMutex)
{
#ifdef Q_OS_WIN
    m_cmd  = new CmdPort;
    m_data = new RawDataPort;
#endif
    m_samples.resize(m_pts);
    std::fill(m_samples.begin(), m_samples.end(), int16_t(0));
}

CinchDevice::~CinchDevice()
{
    close();
#ifdef Q_OS_WIN
    delete m_cmd;
    delete m_data;
    m_cmd = nullptr;
    m_data = nullptr;
#endif
    delete m_paramLock;
    m_paramLock = nullptr;
}

double CinchDevice::fpgaClockMHz(int code)
{
    switch (qBound(0, code, 2)) {
    case 0:  return 50.0;
    case 1:  return 100.0;
    default: return 200.0;
    }
}

// 选一个跟请求最接近的 FPGA 档。界面若给 80（原设备的值）会落到 200M 档，
// 即等效 25 MHz，与真机默认一致，时间轴不会差 3 倍。
int CinchDevice::codeForFreq(double mhz)
{
    int best = 2;
    double bestErr = 1e30;
    for (int c = 0; c <= 2; ++c) {
        const double eff = fpgaClockMHz(c) / 8.0;
        const double e = qAbs(eff - mhz);
        if (e < bestErr) { bestErr = e; best = c; }
    }
    return best;
}

bool CinchDevice::open(const QString &cmdPort, const QString &dataPort, QString *err)
{
    close();

#ifdef Q_OS_WIN
    m_cmdName  = cmdPort;
    m_dataName = dataPort.isEmpty() ? cmdPort : dataPort;

    if (!m_cmdName.isEmpty()) {
        if (!m_cmd->open(m_cmdName)) {
            if (err) *err = QStringLiteral("指令端 %1 打开失败：%2")
                                .arg(m_cmdName, m_cmd->errorString());
            return false;
        }
        logLine(QStringLiteral("指令端已开 %1").arg(m_cmdName));
    }

    if (!m_dataName.isEmpty() && m_dataName == m_cmdName) {
        // 同一个端口不能既发 AT 又收二进制帧（Windows 也不允许同一 COM 口
        // 被 CreateFile 打开两次），这种配置一定是用户选错了，直接报清楚。
        if (err) *err = QStringLiteral("指令端与接收端不能是同一个端口（%1）")
                            .arg(m_cmdName);
        return false;
    }

    if (!m_dataName.isEmpty() && m_dataName != m_cmdName) {
        // 双口模式下 open() 就把数据口打开一次。这一步不能省：CDC 端要靠
        // DTR/RTS 握手进入工作状态，startStream() 里「关掉 → 下发 AT → 再打开」
        // 的序列实测是必需的（省掉后 AT+MWAVEFORM 发了但一帧都不推）。
        //
        // ⚠ 前提是 launch() 与 startStream() 必须在同一线程：UltraController
        //   用 QueuedConnection 把 launch 派到 worker 线程，就是为了避免
        //   「主线程创建 CDC 句柄、子线程 CloseHandle」导致驱动永久阻塞。
        // CDC 口的 CloseHandle 不是立刻完成：上一个句柄还在关时 CreateFile
        // 会返回 err=5。重试几次，别让用户看到「停止后马上再开始就报占用」。
        QString e2;
        bool ok = false;
        for (int attempt = 0; attempt < 6; ++attempt) {
            if (m_data->open(m_dataName, &e2)) { ok = true; break; }
            if (attempt < 5)
                QThread::msleep(250);
        }
        if (!ok) {
            if (err) *err = QStringLiteral("接收端 %1 打开失败：%2").arg(m_dataName, e2);
            return false;
        }
        m_data->configure(115200, 800);
        logLine(QStringLiteral("接收端已开 %1").arg(m_dataName));
    }
    // 只配了接收端（没指令端）也算打开成功：只能被动收帧，发不了 AT
    return (m_cmd && m_cmd->isOpen()) || (m_data && m_data->isOpen());
#else
    Q_UNUSED(cmdPort) Q_UNUSED(dataPort)
    if (err) *err = QStringLiteral("当前只实现了 Windows 串口后端");
    return false;
#endif
}

void CinchDevice::close()
{
    stopStream();
#ifdef Q_OS_WIN
    if (m_data) m_data->close();
    if (m_cmd)  m_cmd->close();
#endif
    m_buf.clear();
    m_framePts = 0;
    m_streaming = false;
}

bool CinchDevice::isOpen() const
{
#ifdef Q_OS_WIN
    return (m_cmd && m_cmd->isOpen()) || (m_data && m_data->isOpen());
#else
    return false;
#endif
}

void CinchDevice::sendCmd(const QString &cmd)
{
#ifdef Q_OS_WIN
    if (!m_cmd || !m_cmd->isOpen())
        return;
    m_cmd->write((cmd + QStringLiteral("\r\n")).toLatin1());
#else
    Q_UNUSED(cmd)
#endif
}

bool CinchDevice::sendCmdSync(const QString &cmd, int timeoutMs)
{
#ifdef Q_OS_WIN
    if (!m_cmd || !m_cmd->isOpen())
        return false;

    m_cmd->clear();
    sendCmd(cmd);

    QElapsedTimer t;
    t.start();
    QByteArray rx;
    while (t.elapsed() < timeoutMs) {
        if (!m_cmd->waitForReadyRead(qMin(30, timeoutMs)))
            continue;
        rx += m_cmd->takeRx();
        if (rx.contains("OK") || rx.contains("ERROR"))
            break;
    }
    logLine(QStringLiteral("AT> %1   resp=%2").arg(cmd, QString::fromLatin1(rx.left(64))));
    return rx.contains("OK");
#else
    Q_UNUSED(cmd) Q_UNUSED(timeoutMs)
    return false;
#endif
}

// 11 条必须全发完。设备在采集态常常一条 AT 都不回，但写入照样生效；
// 一旦中途放弃，剩下的命令就丢了，设备被配成半截状态。
bool CinchDevice::sendAllParameters(QString *err)
{
    Params p;
    {
        QMutexLocker lk(m_paramLock);
        p = m_p;
    }

    int timeoutMs = 300;
    int okCount = 0;
    auto send = [&](const QString &cmd) {
        if (sendCmdSync(cmd, timeoutMs))
            ++okCount;
        else
            timeoutMs = 120;      // 已经确认不回 OK，后面别每条都等满
    };

    send(QStringLiteral("AT+GAIN=\"%1\"").arg(p.gain));
    send(QStringLiteral("AT+D=\"%1\"").arg(p.waveformDelay));
    send(QStringLiteral("AT+SAMPL=\"%1\"").arg(p.fpgaSampling));
    send(QStringLiteral("AT+DATA=\"%1\"")
             .arg(QString::number(p.dataLength).rightJustified(2, QLatin1Char('0'))));
    send(QStringLiteral("AT+VOL=\"%1\"").arg(p.voltage));
    send(QStringLiteral("AT+FR=\"%1\"")
             .arg(QString::number(p.repetitionFreq).rightJustified(4, QLatin1Char('0'))));
    send(QStringLiteral("AT+STIMU=\"%1\"").arg(p.transmitMode));
    send(QStringLiteral("AT+FILTE=\"%1\"").arg(p.filter));
    send(QStringLiteral("AT+DEMOD=\"%1\"").arg(p.demodulation));
    send(QStringLiteral("AT+PUL=\"%1\"")
             .arg(QString::number(p.pulseWidth).rightJustified(3, QLatin1Char('0'))));
    send(QStringLiteral("AT+TW=\"%1\"")
             .arg(QString::number(p.waveInterval).rightJustified(4, QLatin1Char('0'))));

    if (err) {
        if (okCount == 0)
            *err = QStringLiteral("11 条参数均无应答（写入通常仍生效，继续采集）");
        else if (okCount < 11)
            *err = QStringLiteral("参数下发 %1/11 条有应答").arg(okCount);
        else
            err->clear();
    }
    logLine(QStringLiteral("参数下发 %1/11").arg(okCount));
    return true;    // 永远不因为「没回 OK」而中止：写入是生效的
}

bool CinchDevice::openDataPort(QString *err)
{
#ifdef Q_OS_WIN
    if (!m_data || m_dataName.isEmpty() || m_dataName == m_cmdName)
        return true;                    // 单口模式，数据也从指令端出
    if (m_data->isOpen())
        return true;

    QString e2;
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (m_data->open(m_dataName, &e2)) {
            m_data->configure(115200, 800);
            m_buf.clear();
            return true;
        }
        if (attempt < 5)
            QThread::msleep(250);
    }
    if (err) *err = QStringLiteral("接收端 %1 打开失败：%2").arg(m_dataName, e2);
    return false;
#else
    Q_UNUSED(err)
    return false;
#endif
}

bool CinchDevice::startStream(QString *err)
{
#ifdef Q_OS_WIN
    if (!isOpen()) {
        if (err) *err = QStringLiteral("端口未打开");
        return false;
    }

    // 先把设备复位到停止态。上次异常退出（强杀进程等）可能让设备仍停在
    // 推流状态，此时再发 MWAVEFORM 会被忽略，表现为「一条字节都不来」。
    if (m_cmd && m_cmd->isOpen()) {
        sendCmd(QStringLiteral("AT+SWAVEFORM"));
        QThread::msleep(30);
    }

    // 硬规则：数据口一开，指令端立刻全哑。要下发参数必须先关数据口。
    if (m_data && m_data->isOpen()) {
        if (FILE *f = fopen("worker_dbg.log", "a")) { fprintf(f, "  [ss] closing data port\n"); fclose(f); }
        m_data->close();
        QThread::msleep(60);
        if (FILE *f = fopen("worker_dbg.log", "a")) { fprintf(f, "  [ss] data port closed\n"); fclose(f); }
    }

    if (m_cmd && m_cmd->isOpen()) {
        QString e2;
        sendAllParameters(&e2);
        if (err) *err = e2;
        if (FILE *f = fopen("worker_dbg.log", "a")) { fprintf(f, "  [ss] params sent\n"); fclose(f); }
    }

    if (m_data && !m_dataName.isEmpty() && m_dataName != m_cmdName) {
        QString e2;
        if (!openDataPort(&e2)) {
            if (err) *err = e2;
            return false;
        }
        QThread::msleep(30);
        if (FILE *f = fopen("worker_dbg.log", "a")) { fprintf(f, "  [ss] data port reopened\n"); fclose(f); }
    }

    // 推流指令必须在数据口打开之后发才有效
    sendCmd(QStringLiteral("AT+MWAVEFORM"));
    if (FILE *f = fopen("worker_dbg.log", "a")) { fprintf(f, "  [ss] MWAVEFORM sent\n"); fclose(f); }

    m_framePts = 0;          // 参数可能变了，帧长重新校准
    m_streaming = true;
    return true;
#else
    Q_UNUSED(err)
    return false;
#endif
}

void CinchDevice::stopStream()
{
    if (m_streaming)
        sendCmd(QStringLiteral("AT+SWAVEFORM"));
    m_streaming = false;
}

//------------------------------------------------------------------------------
// 帧解析
//   帧 = FE FE | N 点 × 2 字节（大端，低 12 位有效）| FF EE
//   输出转成 raw - 2048（有符号、零点 0），上层直接当 double 画。
//------------------------------------------------------------------------------
bool CinchDevice::parseBuffer()
{
    if (m_buf.isEmpty())
        return false;

    static const QByteArray kHead = QByteArray::fromHex("fefe");
    const int kMaxPts = 16 * 1024;
    const quint8 FF = 0xFF, EE = 0xEE;

    int guard = 0;
    while (guard++ < 64) {
        const int idx = m_buf.indexOf(kHead);
        if (idx < 0) {
            if (m_buf.size() > 1)
                m_buf.remove(0, m_buf.size() - 1);   // 只留最后 1 字节，防帧头被切断
            return false;
        }
        if (idx > 0)
            m_buf.remove(0, idx);
        if (m_buf.size() < 6)
            return false;

        // 帧长只在「数据长度码 × 1024」里挑，而且必须帧尾是 FF EE。
        //
        // 原来是从帧头往后找最近的 FF EE 反推帧长，这在载荷里出现 FF EE 时
        // 会锁到一个错误长度上，之后整条流永久失步。实测后果：4 秒收到
        // 208 KB/s 的数据，却只解出 3 fps 的帧，其余全被当垃圾丢掉。
        // 现在只认 16 个合法候选，尾巴对不上就认为还没收全或者失步。
        int usePts = -1;
        for (int k = 1; k <= 16; ++k) {
            const int pts = k * 1024;
            const int len = 2 + pts * 2 + 2;
            if (m_buf.size() < len)
                break;                              // 更长的更不可能，直接等
            if (quint8(m_buf.at(len - 2)) == FF && quint8(m_buf.at(len - 1)) == EE) {
                usePts = pts;
                break;
            }
        }

        if (usePts < 0) {
            // 一帧都没凑够：继续等数据，别丢
            if (m_buf.size() < 2 + kMaxPts * 2 + 2)
                return false;
            // 已经够最大帧长还匹配不上 ⇒ 这个 FE FE 是载荷里的假帧头
            m_buf.remove(0, 2);
            continue;
        }

        if (usePts != m_framePts) {
            if (m_framePts != 0)
                logLine(QStringLiteral("帧长校准：%1 点（原按 %2 点）")
                            .arg(usePts).arg(m_framePts));
            m_framePts = usePts;
        }

        const int frameLen = 2 + usePts * 2 + 2;
        const uchar *q = reinterpret_cast<const uchar *>(m_buf.constData()) + 2;
        if (m_samples.size() != usePts)
            m_samples.resize(usePts);
        for (int i = 0; i < usePts; ++i) {
            const quint16 v = quint16((quint16(q[2 * i]) << 8) | quint16(q[2 * i + 1]));
            m_samples[i] = int16_t(int(v & 0x0FFF) - 2048);   // 12bit 无符号 -> 有符号
        }
        m_actualPointLength = size_t(usePts);

        m_lastFrameRaw = m_buf.left(frameLen);
        m_buf.remove(0, frameLen);
        ++m_frameCount;
        return true;     // 一次只交一帧，节奏交给上层
    }
    return false;
}

bool CinchDevice::pollFrame(int budgetMs)
{
#ifdef Q_OS_WIN
    if (!m_data || !m_data->isOpen())
        return false;

    // 关键：一凑够一帧就立刻返回，不能把 budget 等满。
    // 原来第一次调用 readAvailable(budget) 会一直读到超时为止，等于给自己
    // 加了一个固定延迟：TW=10（23ms 一帧）也会被拖成 50ms 一帧，实测
    // 帧率卡在 14fps 不动，看着像是「AT+TW 没生效」。改成 3ms 一小片，
    // 片与片之间解析，够了就走。
    QElapsedTimer t;
    t.start();
    while (true) {
        // 先把缓冲里已完整的帧消化掉：一次只交一帧，剩下的可能就在缓冲里，
        // 不先解析的话要等设备来新数据才动，会平白多出一帧延迟。
        if (parseBuffer())
            return true;

        const QByteArray d = m_data->readAvailable(budgetMs <= 0 ? 0 : 3);
        if (!d.isEmpty()) {
            m_bytesTotal += quint64(d.size());
            m_buf.append(d);
            if (m_buf.size() > 8 * 1024 * 1024)
                m_buf = m_buf.right(4 * 1024 * 1024);
            continue;
        }
        if (budgetMs <= 0)
            return false;               // 只做一次探测
        if (t.elapsed() >= budgetMs)
            return false;
    }
#else
    Q_UNUSED(budgetMs)
    return false;
#endif
}

//==============================================================================
// 参数接口（与 UltraSonic 同名，上层界面不改）
//==============================================================================

void CinchDevice::setExcitationVoltage(uint8_t vol)
{
    const int code = (vol >= 100) ? 100 : 50;     // 真机只有 50V / 100V 两档
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.voltage != code) { m_p.voltage = code; changed = true; }
    }
    if (changed) sendCmd(QStringLiteral("AT+VOL=\"%1\"").arg(code));
}

void CinchDevice::setPulseWidth(unsigned int ns)
{
    const int code = qBound(1, int(ns / 10), 150);   // AT+PUL 码 = ns / 10
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.pulseWidth != code) { m_p.pulseWidth = code; changed = true; }
    }
    if (changed)
        sendCmd(QStringLiteral("AT+PUL=\"%1\"")
                    .arg(QString::number(code).rightJustified(3, QLatin1Char('0'))));
}

void CinchDevice::setPulseFreq(unsigned int ns)
{
    QMutexLocker lk(m_paramLock);
    m_pulseFreq = ns;      // 设备无对应指令，仅记录
}

void CinchDevice::setPulseCnt(unsigned int cnt)
{
    QMutexLocker lk(m_paramLock);
    m_pulseCnt = cnt;      // 设备无对应指令，仅记录
}

void CinchDevice::setSampleFreq(double mhz)
{
    if (mhz <= 0.0)
        return;
    const int code = codeForFreq(mhz);
    const double eff = fpgaClockMHz(code) / 8.0;

    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.fpgaSampling != code) { m_p.fpgaSampling = code; changed = true; }
        m_effectiveFreqMhz = eff;
    }
    if (changed)
        sendCmd(QStringLiteral("AT+SAMPL=\"%1\"").arg(code));
}

void CinchDevice::setSamplePts(unsigned int pts)
{
    // 点数 = 码 × 1024；码 1..16
    const int code = qBound(1, int((pts + 512) / 1024), 16);
    const int real = code * 1024;

    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.dataLength != code) { m_p.dataLength = code; changed = true; }
        m_pts = real;
    }
    if (changed) {
        sendCmd(QStringLiteral("AT+DATA=\"%1\"")
                    .arg(QString::number(code).rightJustified(2, QLatin1Char('0'))));
        m_framePts = 0;      // 点数变了，帧长重新校准
        m_buf.clear();
    }
}

void CinchDevice::setGain(unsigned int gain)
{
    const int code = qBound(0, int(gain), 100);
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.gain != code) { m_p.gain = code; changed = true; }
    }
    if (changed) sendCmd(QStringLiteral("AT+GAIN=\"%1\"").arg(code));
}

void CinchDevice::setTransmitMode(unsigned int mode)
{
    const int code = qBound(0, int(mode), 9);
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.transmitMode != code) { m_p.transmitMode = code; changed = true; }
    }
    if (changed) sendCmd(QStringLiteral("AT+STIMU=\"%1\"").arg(code));
}

void CinchDevice::setDelayUs(double us)
{
    const int code = qBound(0, int(us * 125.0), 999999);   // AT+D 码值单位 8ns：1 us = 125
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        m_delayUs = us;
        if (m_p.waveformDelay != code) { m_p.waveformDelay = code; changed = true; }
    }
    if (changed) sendCmd(QStringLiteral("AT+D=\"%1\"").arg(code));
}

void CinchDevice::setTransducerType(unsigned int type)
{
    QMutexLocker lk(m_paramLock);
    m_transducerType = type;   // 设备无对应指令，仅记录
}

void CinchDevice::setFilter(unsigned int filter)
{
    // 原设备 0x00 = 全通，0xFF = 其他；Cinch AT+FILTE 1..5
    //   1 = 10M  2 = 30M  3 = 5M  4 = 20M  5 = 电容耦合
    const int code = (filter == 0x00) ? 5 : 1;
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.filter != code) { m_p.filter = code; changed = true; }
    }
    if (changed) sendCmd(QStringLiteral("AT+FILTE=\"%1\"").arg(code));
}

void CinchDevice::setDamp(unsigned int damp)
{
    QMutexLocker lk(m_paramLock);
    m_damp = damp;             // 设备无对应指令，仅记录
}

void CinchDevice::setDB(double dB)
{
    QMutexLocker lk(m_paramLock);
    m_dB = dB;                 // 设备无 dB 指令，只是记录/存档用
}

void CinchDevice::setPRZ(unsigned int hz)
{
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.repetitionFreq != int(hz)) { m_p.repetitionFreq = int(hz); changed = true; }
    }
    if (changed)
        sendCmd(QStringLiteral("AT+FR=\"%1\"")
                    .arg(QString::number(int(hz)).rightJustified(4, QLatin1Char('0'))));
}

void CinchDevice::setEnvelope(unsigned int envelope)
{
    QMutexLocker lk(m_paramLock);
    m_envelope = envelope;     // 包络由 AT+DEMOD 检波档体现，不单独发
}

void CinchDevice::setDetector(unsigned int detector)
{
    // 原设备码值        Cinch AT+DEMOD
    //   0x31 射频    ->  1  射频
    //   0x01 全波    ->  3  全波
    //   0x11 负波    ->  5  负半波
    //   0x21 正波    ->  0  正半波
    int code = 1;
    switch (detector) {
    case 0x31: code = 1; break;
    case 0x01: code = 3; break;
    case 0x11: code = 5; break;
    case 0x21: code = 0; break;
    default:   code = 1; break;
    }
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.demodulation != code) { m_p.demodulation = code; changed = true; }
    }
    if (changed) sendCmd(QStringLiteral("AT+DEMOD=\"%1\"").arg(code));
}

void CinchDevice::setRefreshRate(unsigned int ms)
{
    // AT+TW 就是帧间隔毫秒数，直接决定刷新率（50 -> 20fps，10 -> 43fps）
    const int code = qBound(1, int(ms), 9999);
    bool changed = false;
    {
        QMutexLocker lk(m_paramLock);
        if (m_p.waveInterval != code) { m_p.waveInterval = code; changed = true; }
    }
    if (changed)
        sendCmd(QStringLiteral("AT+TW=\"%1\"")
                    .arg(QString::number(code).rightJustified(4, QLatin1Char('0'))));
}

//==============================================================================
// 端口自动识别
//==============================================================================
bool CinchDevice::detectPorts(QString *cmdPort, QString *dataPort)
{
    if (cmdPort) cmdPort->clear();
    if (dataPort) dataPort->clear();

    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &pi : ports) {
        const QString desc = pi.description();
        const QString manu = pi.manufacturer();

        // 蓝牙串口在 Windows 上打开会长时间阻塞，必须排除
        if (desc.contains(QStringLiteral("Bluetooth"), Qt::CaseInsensitive) ||
            desc.contains(QStringLiteral("蓝牙")))
            continue;
        // 扫查架用的是 Eltima 虚拟串口，不是采集设备
        if (manu.contains(QStringLiteral("Eltima")) ||
            desc.contains(QStringLiteral("Virtual Serial Port")))
            continue;

        if (cmdPort && cmdPort->isEmpty() &&
            (pi.vendorIdentifier() == 0x1A86 ||
             desc.contains(QStringLiteral("CH340"), Qt::CaseInsensitive))) {
            *cmdPort = pi.portName();
            continue;
        }
        if (dataPort && dataPort->isEmpty() &&
            (pi.vendorIdentifier() == 0x0483 ||
             desc.contains(QStringLiteral("STMicroelectronics"), Qt::CaseInsensitive) ||
             manu.contains(QStringLiteral("STMicroelectronics"), Qt::CaseInsensitive))) {
            *dataPort = pi.portName();
        }
    }

    return (cmdPort && !cmdPort->isEmpty()) || (dataPort && !dataPort->isEmpty());
}
