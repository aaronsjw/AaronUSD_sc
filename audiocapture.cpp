#include "audiocapture.h"
#include <QAudioDeviceInfo>
#include <QDebug>
#include <QFile>
#include <QDataStream>
#include <QTimer>

AudioCapture::AudioCapture(QObject *parent)
    : QObject(parent),
      m_audioInput(nullptr)
{
    // 默认音频格式: 16000Hz, 单声道, 16bit, 小端
    m_format.setSampleRate(16000);
    m_format.setChannelCount(1);
    m_format.setSampleSize(16);
    m_format.setCodec("audio/pcm");
    m_format.setByteOrder(QAudioFormat::LittleEndian);
    m_format.setSampleType(QAudioFormat::SignedInt);

    m_deviceInfo = QAudioDeviceInfo::defaultInputDevice();
    if (!m_deviceInfo.isFormatSupported(m_format))
    {
        // 若设备不支持，提前调整为最近的格式
        m_format = m_deviceInfo.nearestFormat(m_format);
    }
}

AudioCapture::~AudioCapture()
{
    if (m_audioInput)
    {
        // 先调用 stop() 完全停止音频流（同步）
        m_audioInput->stop();
        // 显式删除设备对象，避免依赖 Qt 父子自动删除
        delete m_audioInput;
        m_audioInput = nullptr;
    }
    m_buffer.close();
}

bool AudioCapture::startRecording()
{
    this->_ensureDeviceCreated();

    // 每次开始录音前清空旧数据（新录音独立保存）
    m_buffer.close();
    m_buffer.setData(QByteArray());
    m_buffer.open(QIODevice::ReadWrite | QIODevice::Truncate);

    const QAudio::State state = m_audioInput->state();

    if (state == QAudio::SuspendedState)
    {
        // 从挂起恢复，数据自动写入 m_buffer
        m_audioInput->resume();
    }
    else if (state == QAudio::StoppedState || state == QAudio::IdleState)
    {
        // 首次启动或完全停止后重新启动
        m_audioInput->start(&m_buffer);
    }
    else
    {
        // ActiveState（理论上不应在录音中再次调用 start）
        // 为了健壮性，不做额外处理
    }

    return m_audioInput->error() == QAudio::NoError;
}

void AudioCapture::stopRecording()
{
    if (m_audioInput)
    {
        // 挂起而不是 stop，下次 resume 不再重新打开设备
        if (m_audioInput->state() == QAudio::ActiveState || m_audioInput->state() == QAudio::IdleState)
        {
            m_audioInput->suspend();
        }
        m_buffer.close();
        emit recordingFinished();
    }
}

QByteArray AudioCapture::getRecordedData() const
{
    return m_buffer.data();
}

bool AudioCapture::saveToWavFile(const QByteArray &pcmData, const QString &filePath, const QAudioFormat &format)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly))
        return false;

    // 准备 WAV 头信息
    quint16 channels = format.channelCount();
    quint16 sampleBits = format.sampleSize();
    quint32 sampleRate = format.sampleRate();
//    quint16 byteRate = channels * sampleBits / 8;
    quint32 dataSize = pcmData.size();
    quint32 fileSize = 36 + dataSize;

    // 写入 RIFF 头
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << fileSize;
    out.writeRawData("WAVE", 4);

    // 写入 fmt 子块
    out.writeRawData("fmt ", 4);
    out << (quint32)16;                 // PCM = 1
    out << (quint16)1;                  // 音频格式 PCM
    out << channels;
    out << sampleRate;
    out << (quint32)(sampleRate * channels * sampleBits / 8); // 字节率
    out << (quint16)(channels * sampleBits / 8);              // 数据块对齐
    out << sampleBits;

    // 写入 data 子块
    out.writeRawData("data", 4);
    out << dataSize;
    out.writeRawData(pcmData.constData(), dataSize);

    file.close();
    return true;
}

void AudioCapture::_ensureDeviceCreated()
{
    if (m_audioInput)
        return;  // 已存在

    m_audioInput = new QAudioInput(m_deviceInfo, m_format, this);

    // 打开缓冲区
    m_buffer.close();
    m_buffer.setData(QByteArray());
    m_buffer.open(QIODevice::ReadWrite | QIODevice::Truncate);
}
