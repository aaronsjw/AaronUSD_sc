#ifndef AUDIOCAPTURE_H
#define AUDIOCAPTURE_H

#include <QObject>
#include <QAudioInput>
#include <QBuffer>

class AudioCapture : public QObject
{
    Q_OBJECT
public:
    explicit AudioCapture(QObject *parent = nullptr);
    ~AudioCapture();

    bool startRecording();                      // 开始录音，resume
    void stopRecording();                       // 停止录音，suspend

    QByteArray getRecordedData() const;         // 获取录音数据，PCM
    QAudioFormat format() const { return m_format; }        // 获得当前使用的音频格式（只读）

    static bool saveToWavFile(const QByteArray &pcmData, const QString &filePath, const QAudioFormat &format);  // 将 PCM 数据保存为 WAV 文件

private:
    void _ensureDeviceCreated();                // 确保音频设备对象已创建

signals:
    void recordingFinished();                   // 录音正常停止
    void error(const QString& msg);             // 发生错误

private:
    QAudioInput     *m_audioInput = nullptr;
    QBuffer         m_buffer;                   // 内存缓冲区，存储原始PCM数据
    QAudioFormat    m_format;                   // 音频格式
    QAudioDeviceInfo m_deviceInfo;              // 保存设备信息
};

#endif // AUDIOCAPTURE_H
