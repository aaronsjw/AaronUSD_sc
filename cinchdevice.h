#ifndef CINCHDEVICE_H
#define CINCHDEVICE_H

//==============================================================================
// CinchDevice —— Cinch 超声采集设备的串口后端
//
// 【为什么有这个文件】
//   AaronUSD_sc 以 AaronUSD_ai（libusb + Cypress FX2 批量传输）为界面骨架，
//   但手上的设备是 Cinch 手持机：两条串口 + AT 指令 + 私有二进制帧。
//   本类把设备通信整体换掉，对外仍然提供与原来 UltraSonic 完全同名的方法，
//   因此 mainwindow.cpp 里那 30 多处 m_ultrasonic->xxx() 一行都不用改。
//
// 【硬件事实】（全部来自 reverse_cpp 的实测，见该工程 README「五」）
//   指令端：CH340（VID_1A86&PID_7523），115200 8N1，AT 文本指令，行尾 \r\n
//   接收端：STM32 CDC（VID_0483&PID_5740），115200 8N1，只吐二进制帧
//   帧格式：FE FE | N×2 字节（大端，低 12 位有效）| FF EE
//   点数  ：N = 数据长度码 × 1024（码 7 -> 7168 点，单帧 14340 字节）
//   采样率：AT+SAMPL 的 FPGA 时钟 ÷ 8 才是等效采样率（200M -> 25 MHz）
//   帧间隔：AT+TW 就是帧间隔毫秒数（TW=50 -> 20fps，TW=10 -> 43fps）
//
// 【两条硬规则】
//   1) 数据口一旦打开，指令端立刻全哑（AT 能写生效，但读不到任何应答）。
//      所以要读参数必须先把数据口关掉再发 AT。
//   2) 不能用 QSerialPort 读 CDC 口：同一端口同一时刻 .NET/裸串口都读得到，
//      QSerialPort 一个字节都读不到（驱动层不兼容）。因此这里和 reverse_cpp
//      一样，用原生重叠 I/O（CreateFile + ReadFile + OVERLAPPED）。
//==============================================================================

#include <QString>
#include <QVector>
#include <QByteArray>

class RawDataPort;   // 定义在 cinchdevice.cpp，原生重叠 I/O 读口
class CmdPort;       // 同上，指令端薄封装
class QMutex;

class CinchDevice
{
public:
    // 设备参数的「线上码值」集合。单位/档位注释见 cinchdevice.cpp 顶部映射表。
    struct Params
    {
        int gain           = 50;     // AT+GAIN
        int waveformDelay  = 1500;   // AT+D    （码 = 微秒 × 125，码值单位 8ns，实测标定）
        int fpgaSampling   = 2;      // AT+SAMPL 0/1/2 = FPGA 50/100/200 MHz
        int dataLength     = 7;      // AT+DATA 码，点数 = 码 × 1024
        int voltage        = 100;    // AT+VOL
        int repetitionFreq = 400;    // AT+FR
        int transmitMode   = 1;      // AT+STIMU
        int filter         = 5;      // AT+FILTE 1..5
        int demodulation   = 1;      // AT+DEMOD 0..5（1 = 射频）
        int pulseWidth     = 20;     // AT+PUL
        int waveInterval   = 50;     // AT+TW 帧间隔 ms
    };

public:
    CinchDevice();
    ~CinchDevice();

    // 打开双串口。dataPort 与 cmdPort 相同或为空时只开一条（单口调试用）。
    bool open(const QString &cmdPort, const QString &dataPort, QString *err);
    void close();
    bool isOpen() const;

    QString cmdPortName() const { return m_cmdName; }
    QString dataPortName() const { return m_dataName; }

    //------------------------------------------------------------------
    // 采集控制
    //------------------------------------------------------------------
    // 下发 11 条参数 → 打开数据口 → AT+MWAVEFORM 开始推流
    bool startStream(QString *err);
    // AT+SWAVEFORM，停止推流（数据口保持打开，见 .cpp 里的说明）
    void stopStream();
    bool isStreaming() const { return m_streaming; }

    // 读并解析一帧。budgetMs 为本次最多等待时间（0 = 只做一次探测）。
    // 返回 true 表示解析出一帧完整数据，getRawSampleData() 可读。
    bool pollFrame(int budgetMs = 10);

    // 最近一帧的原始字节（含 FE FE / FF EE），取证用
    QByteArray lastRawFrame() const { return m_lastFrameRaw; }

    // 实测帧长（点）。0 表示还没触发过自校准，此时按参数推算。
    int calibratedPoints() const { return m_framePts > 0 ? m_framePts : m_pts; }

    // 累计从数据口收到的字节数（诊断用：判断是设备吐得慢还是我们读得慢）
    quint64 bytesTotal() const { return m_bytesTotal; }

    //------------------------------------------------------------------
    // 与 UltraSonic 同名的参数接口（上层界面依赖这些名字）
    //------------------------------------------------------------------
    void setExcitationVoltage(uint8_t vol);     // 激励电压 V
    void setGain(unsigned int gain);            // 增益（AT+GAIN）
    void setTransmitMode(unsigned int mode);    // 发射模式（AT+STIMU）
    void setPulseWidth(unsigned int ns);        // 脉冲宽度 ns
    void setPulseFreq(unsigned int ns);         // 脉冲串频率 ns（设备无对应 AT）
    void setPulseCnt(unsigned int cnt);         // 脉冲个数（设备无对应 AT）
    void setSampleFreq(double mhz);             // 等效采样率 MHz
    void setSamplePts(unsigned int pts);        // 采样点数
    void setDelayUs(double us);                 // 波形延迟 us
    void setTransducerType(unsigned int type);  // 换能器种类（设备无对应 AT）
    void setFilter(unsigned int filter);        // 滤波
    void setDamp(unsigned int damp);            // 阻尼（设备无对应 AT）
    void setDB(double dB);                      // dB（设备无对应 AT，仅记录）
    void setPRZ(unsigned int hz);               // 重复频率 Hz
    void setEnvelope(unsigned int envelope);    // 包络（设备无独立 AT）
    void setDetector(unsigned int detector);    // 检波方式
    void setRefreshRate(unsigned int ms);       // 帧间隔 ms

    double       getSampleFreq() const { return m_effectiveFreqMhz; }
    unsigned int getSamplePts() const  { return unsigned(m_pts); }
    double       getDelayUs() const    { return m_delayUs; }
    double       getDB() const         { return m_dB; }
    unsigned int getGain() const       { return unsigned(m_p.gain); }
    unsigned int getExcitationVoltage() const { return unsigned(m_p.voltage); }
    unsigned int getTransmitMode() const { return unsigned(m_p.transmitMode); }
    unsigned int getFilter() const     { return unsigned(m_p.filter); }
    unsigned int getDemodulation() const { return unsigned(m_p.demodulation); }
    unsigned int getPulseWidthCode() const { return unsigned(m_p.pulseWidth); }
    unsigned int getRefreshRate() const { return unsigned(m_p.waveInterval); }
    unsigned int getRepetitionFreq() const { return unsigned(m_p.repetitionFreq); }

    // 上一帧样本：已转成「零点为 0」的有符号 16 位（raw - 2048）。
    // 上层 _displayData() 直接把 pts[i] 当 double 画，所以零点必须是 0。
    const int16_t *getRawSampleData() const
    {
        return m_samples.isEmpty() ? nullptr : m_samples.constData();
    }
    size_t m_actualPointLength = 0;

    //------------------------------------------------------------------
    // 端口自动识别（设置窗口与命令行都用）
    //------------------------------------------------------------------
    // 按 USB VID/PID 找指令端与接收端；找不到的填空。
    static bool detectPorts(QString *cmdPort, QString *dataPort);

private:
    bool sendAllParameters(QString *err);
    bool sendCmdSync(const QString &cmd, int timeoutMs);
    void sendCmd(const QString &cmd);
    bool parseBuffer();                 // 返回 true 表示解析出一帧
    bool openDataPort(QString *err);

    static double fpgaClockMHz(int code);
    static int    codeForFreq(double mhz);

private:
    CmdPort     *m_cmd = nullptr;
    RawDataPort *m_data = nullptr;
    QString      m_cmdName;
    QString      m_dataName;

    Params       m_p;                 // 当前参数（线上码值）
    double       m_effectiveFreqMhz = 25.0;
    int          m_pts = 7168;        // 期望点数
    double       m_delayUs = 12.0;
    double       m_dB = 14.0;
    unsigned int m_damp = 500;
    unsigned int m_pulseCnt = 1;
    unsigned int m_pulseFreq = 2000;
    unsigned int m_transducerType = 0;
    unsigned int m_envelope = 0x00;

    QByteArray   m_buf;
    QVector<int16_t> m_samples;
    QByteArray   m_lastFrameRaw;
    int          m_framePts = 0;      // 实测校准帧长
    quint32      m_frameCount = 0;    // 累计解析出的帧数（判断本次是否出新帧）
    quint64      m_bytesTotal = 0;    // 累计收到的原始字节
    bool         m_streaming = false;
    QMutex      *m_paramLock = nullptr;
};

#endif // CINCHDEVICE_H
