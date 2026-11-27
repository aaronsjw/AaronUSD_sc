#include "aichat.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>    // 发送请求，GET/POST/PUT/DELETE
#include <QNetworkReply>            // 服务器响应，回复对象
#include <QNetworkRequest>          // 请求参数
#include <QTimer>
#include <QUrl>

static const char *kApiUrl = "https://api.deepseek.com/chat/completions";

AiChat::AiChat(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);   // 只触发1次
    connect(m_timer, &QTimer::timeout, this, &AiChat::onTimeout);
}

AiChat::~AiChat()
{
    // 提前abort在途请求，并释放reply
    this->_cleanupReply();
}

void AiChat::setApiKey(const QString &key)
{
    m_apiKey = key.trimmed();       // 设置api key
}

bool AiChat::hasApiKey() const
{
    return !m_apiKey.isEmpty();
}

void AiChat::setModel(const QString &model)
{
    m_model = model.trimmed().isEmpty() ?
                QStringLiteral("deepseek-chat")     // 默认deepseek
                : model.trimmed();
}

bool AiChat::isStreaming() const
{
    // 网络层是否有在途reply
    return m_reply != nullptr;
}

/*
 *
 *
 */
void AiChat::ask(const QString &systemPrompt,       // 系统提示词
                 const QJsonArray &history,         // 历史上下文
                 const QString &question,           // 本次提问
                 const QString &fallbackText)       // 默认文本
{
    // 上个请求还在流式输出中，抢占取消
    if (m_reply)
    {
        this->cancel();
    }

    m_rx.clear();
    m_fullText.clear();
    m_fallback = fallbackText;
    m_gotChunk = false;
    m_finished = false;


    if(m_apiKey.isEmpty())
    {
        // 端侧模式
        this->_finishLocal(QStringLiteral("no_api_key"));
        return;
    }
    else
    {
        // 云端模式：组装OpenAi messages
        QJsonArray messages;

        // 1.system
        QJsonObject sys;
        sys.insert(QStringLiteral("role"), QStringLiteral("system"));
        sys.insert(QStringLiteral("content"), systemPrompt);
        messages.append(sys);

        // 2.history
        for(const QJsonValue &v : history)
        {
            messages.append(v);
        }

        // 3.user
        QJsonObject user;
        user.insert(QStringLiteral("role"), QStringLiteral("user"));
        user.insert(QStringLiteral("content"), question);
        messages.append(user);

        //
        QJsonObject body;
        body.insert(QStringLiteral("model"), m_model);
        body.insert(QStringLiteral("messages"), messages);
        body.insert(QStringLiteral("stream"), true);
        body.insert(QStringLiteral("temperature"), 0.5);
        body.insert(QStringLiteral("max_tokens"), 1024);

        // Request
        QNetworkRequest req{QUrl(QString::fromLatin1(kApiUrl))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("Accept", "text/event-stream");
        req.setRawHeader("Authorization", (QStringLiteral("Bearer ") + m_apiKey).toUtf8());

        //
        m_reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));     // post()后立刻返回reply，信号实现异步http
        connect(m_reply, &QNetworkReply::readyRead, this, &AiChat::onReadyRead);
        connect(m_reply, &QNetworkReply::finished, this, &AiChat::onReplyFinished);

        m_timer->start(30000);   // 30秒超时
    }
}

void AiChat::cancel()
{
    // 如果没有在途reply
    if (!m_reply)
        return;

    // 处理在途reply
    QNetworkReply *r = m_reply;
    m_reply = nullptr;
    m_timer->stop();
    r->abort();             // 发QNetworkReply::finished
    r->deleteLater();

    // 处理已收到的部分
    if (!m_finished)
    {
        m_finished = true;
        emit finished(m_fullText, QStringLiteral("cloud"));   // 保留已输出的部分
    }
}

/********
  5个事件：

  data: {   "id":"...",                         // 本次回答的5个事件共享1个ID
            "object":"chat.completion.chunk",   // 流式
            "created":1700000000,
            "model":"deepseek-chat",
            "choices":[{"index":0,              // 第0个候选
                        "delta":{"role":"assistant","content":""},  // 开头：content=""
                        "finish_reason":null}]  // 结束的原因
         }

  data: {   "id":"...",
            "object":"chat.completion.chunk",
            "choices":[{"index":0,
                        "delta":{"content":"好"},        // 正文增量：emit chunk("好")
                        "finish_reason":null}]}

  data: {"id":"...","object":"chat.completion.chunk",
         "choices":[{   "index":0,
                        "delta":{"content":"区"},        // 正文增量： emit chunk("区")
                        "finish_reason":null}]}

  data: {"id":"...","object":"chat.completion.chunk",
         "choices":[{   "index":0,
                        "delta":{},                     // 结束：
                        "finish_reason":"stop"}]}

  data: [DONE]      // emit finished("好区", "cloud")     // DONE
*/


/*
 * 槽：SSE增量解析
 *
 */
void AiChat::onReadyRead()
{
    if (!m_reply)
        return;

    int pos;

    m_rx += m_reply->readAll();                 // 碎片累加
    while((pos = m_rx.indexOf('\n')) >= 0)      // 只处理完整行
    {
        // 去掉\n
        QByteArray line = m_rx.left(pos).trimmed();     // 剩下的留给下次readyRead
        m_rx.remove(0, pos + 1);

        this->_processLine(line);
    }
}

/*
 * 槽：finished
 *
 */
void AiChat::onReplyFinished()
{
    // 这个槽的sender() ===> m_reply
    QNetworkReply *r = qobject_cast<QNetworkReply *>(sender());
    if (!r || r != m_reply)
        return;

//    QNetworkReply *r = m_reply;
    m_reply = nullptr;
    m_timer->stop();

    // 读最后一批数据
    m_rx += r->readAll();
//    const QByteArray rest = m_rx.trimmed();
//    if(rest.startsWith("data:") && rest.mid(5).trimmed() == "[DONE]")
//    {
//        m_finished = true;
//    }

    const QNetworkReply::NetworkError netErr = r->error();
    const QString errStr = r->errorString();
    r->deleteLater();

#if 1
    if(!m_finished)
    {
        m_rx += '\n';
        int pos;
        while((pos = m_rx.indexOf('\n')) >= 0)
        {
            QByteArray line = m_rx.left(pos).trimmed();
            m_rx.remove(0, pos +1);
            this->_processLine(line);
        }
    }

    if(m_finished)
        return;

    if (!m_gotChunk)
    {
        // 1个chunk都没收到：网络错误/401/空响应
        this->_finishLocal(netErr == QNetworkReply::NoError
                           ? QStringLiteral("empty_response")
                           : errStr);
    }
    // 非正常结束2：
    else
    {
        // 收到部分chunk
        m_finished = true;
        emit finished(m_fullText, QStringLiteral("cloud"));
    }

#else
    if(m_finished)
    {
        // 正常结束
        return;
    }
    else
    {
        // 非正常结束1：
//        m_finished = true;
        if (!m_gotChunk)
        {
            // 1个chunk都没收到：网络错误/401/空响应
            this->_finishLocal(netErr == QNetworkReply::NoError
                               ? QStringLiteral("empty_response")
                               : errStr);
        }
        // 非正常结束2：
        else
        {
            // 收到部分chunk
            m_finished = true;
            emit finished(m_fullText, QStringLiteral("cloud"));
        }
    }
#endif
}

void AiChat::onTimeout()
{
    if (!m_reply)
        return;

    // 处理reply
    QNetworkReply *r = m_reply;
    m_reply = nullptr;
    r->abort();
    r->deleteLater();

    if (m_finished)
    {
        return;
    }
    else
    {
//        m_finished = true;

        if(!m_gotChunk)
        {
            this->_finishLocal(QStringLiteral("timeout"));
        }
        else
        {
            m_finished = true;
            emit finished(m_fullText, QStringLiteral("cloud"));
        }
    }
}

void AiChat::_finishLocal(const QString &reason)
{
    Q_UNUSED(reason);

    if (m_finished)
        return;
    m_finished = true;
    m_timer->stop();

    if (!m_fallback.isEmpty())
    {
        m_fullText = m_fallback;
        emit chunk(m_fallback);
    }
    emit finished(m_fullText, QStringLiteral("local"));
}

void AiChat::_cleanupReply()
{
    // 在途请求
    if (m_reply)
    {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->abort();
        r->deleteLater();
    }
    // 定时器
    if (m_timer)
    {
        m_timer->stop();
    }
}

/*
 * 处理一行 SSE 文本（不含结尾 \n）：
 *   - 非data: 行（event:/id:/:注释/空行）  → 忽略
 *   - data: [DONE]                       → 逻辑收尾，emit finished
 *   - data: {JSON}                       → 取 choices[0].delta.content，emit chunk
 */
void AiChat::_processLine(const QByteArray &line)
{
    // 已结束：忽略后续任何数据
    //  [DONE]
    //  cancel
    //  timeout
    if (m_finished)
        return;

    // event:/id:/:注释/空行，跳过
    if (!line.startsWith("data:"))
        return;

    // 去掉 "data:" 前缀
    const QByteArray payload = line.mid(5).trimmed();

    // 情况1：[DONE]
    if (payload == "[DONE]")
    {
        m_timer->stop();

        if(m_reply)
        {
            QNetworkReply *r = m_reply;
            m_reply = nullptr;
            r->abort();
            r->deleteLater();
        }

        m_finished = true;
        emit finished(m_fullText, QStringLiteral("cloud"));
        return;
    }

    // 情况2：数据包
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return;                                  // 坏包/半包，忽略

    const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty())
        return;                                  // 没有候选（错误事件包等）

    const QJsonObject delta = choices.at(0).toObject().value(QStringLiteral("delta")).toObject();
    const QString text = delta.value(QStringLiteral("content")).toString();
    if (text.isEmpty())
        return;                                  // 事件1（role+空content）、事件4（delta={}）

    m_gotChunk = true;                           // 标记"收到过正文"
    m_fullText += text;
    if(m_reply)
        m_timer->start(30000);
    emit chunk(text);                            // 通知 GUI 追加
}
