#ifndef AICHAT_H
#define AICHAT_H

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QByteArray>

class QNetworkAccessManager;    // HTTP客户端
class QNetworkReply;            // 一次请求的回复对象
class QTimer;                   // 网络超时

class AiChat : public QObject
{
    Q_OBJECT
public:
    explicit AiChat(QObject *parent = nullptr);
    ~AiChat() override;

    // 配置，由MainWindow调用
    void setApiKey(const QString &key);
    bool hasApiKey() const;
    void setModel(const QString &model);
    bool isStreaming() const;               // 当前有请求尚未结束，正在流式输出中

    // GUI: 调用aichat.ask
    void ask(const QString &systemPrompt,   // GUI提供的系统提示词，包括端侧模型推理结果和元数据等
             const QJsonArray &history,     // 6轮历史对话
             const QString &question,       // 本次提问
             const QString &fallbackText);  // 离线回答模板
    void cancel();      // 请求A尚未结束，请求B抢占，取消当前回答

/*
 * MainWindow <---------------- AiChat
 *      chunk: 流式增量
 *      finished: 结束一次请求
 *      failed: 已经输出部分后失败
 */
signals:
    void chunk(const QString &text);                              // 流式增量
    void finished(const QString &fullText, const QString &mode);  // mode: "cloud"/"local"
    void failed(const QString &error);                            // 已有部分内容后出错

/*
 * AiChat <-------------------- DeepSeek/QNetwork
 *      onReadyRead()       <-- data
 *      onReadyRead()       <-- data
 *      onReadyRead()       <-- [DONE]
 *      onReplyFinished()   <-- 一次请求结束
 *      onTimeout()         <-- 超时
 */
private slots:
    void onReadyRead();         // 服务端有新数据--->SSE解析
    void onReplyFinished();
    void onTimeout();

private:
    void _finishLocal(const QString &reason);   // 离线文本
    void _cleanupReply();
    void _processLine(const QByteArray &line);  // 处理一行SSE文本，不含结尾\n

private:
    QNetworkAccessManager *m_nam = nullptr;     // HTTP客户端
    QNetworkReply *m_reply = nullptr;           // 当前请求
    QTimer *m_timer = nullptr;                  // 网络超时

    QByteArray m_rx;        // SSE接收缓冲
    QString m_fullText;     // 完整回答
    QString m_fallback;     // 本地离线文本

    QString m_apiKey;
    QString m_model = QStringLiteral("deepseek-chat");

    bool m_gotChunk = false;    // 是否收到增量chunk
    bool m_finished = false;    // 向GUI宣告一次请求结束

};

#endif // AICHAT_H
