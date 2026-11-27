#include "onnxmodels.h"
#include "ascanbuffer.h"

#include <onnxruntime_cxx_api.h>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// 模型id常量
static const QString kModelRf = QStringLiteral("rf");
static const QString kModelDl = QStringLiteral("dl");


namespace {

// Json对象中，根据key取value
QString jsonString(const QJsonObject &o, const char *key, const QString &def = QString())
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() ? v.toString() : def;
}

// 计算390维统计特征，文件级别
//      1个nde文件 = 64帧*[mean, std, max, min ,range, RMS] + 全局[mean, std, max, min, range, RMS]
static void computeSignalFeatures(const QVector<qint16> &frames, int validLen, std::vector<float> &out)
{
    const int rows = AScanBuffer::Rows;
    const int stride = AScanBuffer::Cols;

    out.clear();
    out.reserve(rows * 6 + 6);

    double gSum = 0.0, gSq = 0.0;
    float gMin = 0.0f, gMax = 0.0f;
    bool first = true;

    // 64帧
    for (int r = 0; r < rows; ++r)
    {
        const qint16 *row = frames.constData() + r * stride;
        double sum = 0.0, sumsq = 0.0;
        float mn = 0.0f, mx = 0.0f;
        for (int c = 0; c < validLen; ++c)
        {
            const float v = row[c];
            if (c == 0) { mn = mx = v; }
            else { mn = std::min(mn, v); mx = std::max(mx, v); }
            sum += v;
            sumsq += static_cast<double>(v) * v;
        }
        const double mean = sum / validLen;
        const double var = std::max(0.0, sumsq / validLen - mean * mean);
        out.push_back(static_cast<float>(mean));                            // mean
        out.push_back(static_cast<float>(std::sqrt(var)));                  // std
        out.push_back(mx);                                                  // max
        out.push_back(mn);                                                  // min
        out.push_back(mx - mn);                                             // range
        out.push_back(static_cast<float>(std::sqrt(sumsq / validLen)));     // RMS

        gSum += sum;
        gSq += sumsq;
        if (first) { gMin = mn; gMax = mx; first = false; }
        else { gMin = std::min(gMin, mn); gMax = std::max(gMax, mx); }
    }

    // 全局6维
    const double n = static_cast<double>(rows) * validLen;
    const double mean = gSum / n;
    const double var = std::max(0.0, gSq / n - mean * mean);
    out.push_back(static_cast<float>(mean));
    out.push_back(static_cast<float>(std::sqrt(var)));
    out.push_back(gMax);
    out.push_back(gMin);
    out.push_back(gMax - gMin);
    out.push_back(static_cast<float>(std::sqrt(gSq / n)));
}

} // namespace

//*************************************************************************************
struct OnnxModels::Impl
{
    // ORT Env 对应进程
    //  --Ort::Session  ← 加载rf.onnx
    //  --Ort::Session  ← 加载deep.onnx
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "AaronUSD_ai"};                                     // ORT环境
    Ort::MemoryInfo memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault); // 张量内存位置

    // sessions
    //  --"rf" → Session(rf.onnx),
    //  --"dl" → Session(deep.onnx)
    std::unordered_map<std::string, std::unique_ptr<Ort::Session>> sessions;    // ORT sessions：model_id, session，共享数据需要加锁
    mutable std::mutex mutex;         // perdict()子线程


    QString modelDir;                 // ai_models目录
    QString rfFile, dlFile;           // 模型文件名

    std::string dlInput, dlOutput;          // 深度学习模型：AScan-->logits
    std::string rfInput, rfLabel, rfProb;   // 随机森林模型：features-->label+probabilities

    QStringList metaFields;                 // 元数据：fiber, fiberGrade, matrixGrade, structure
    QVector<QStringList> metaCategories;    //
    int nSignalFeatures = 390;              // 390维
    int nFeatures = 409;                    // 390维+元数据19维

    double rfAccuracy = 0.0;
    double dlAccuracy = 0.0;
};

OnnxModels::OnnxModels() : m_impl(new Impl)
{
    // 构造函数
    // 只创建Impl，模型加载在load()
}

OnnxModels::~OnnxModels() = default;

bool OnnxModels::load(const QString &dir, QString *error)
{
    m_loaded = false;
    if (!m_impl)
        m_impl.reset(new Impl);

    // 1.打开models.json  json文件-->QJsonObject对象
    const QDir d(dir);
    QFile f(d.filePath(QStringLiteral("models.json")));
    if (!f.open(QIODevice::ReadOnly))
    {
        if (error)
        {
            *error = QStringLiteral("无法打开 %1").arg(f.fileName());
        }
        return false;
    }
    const QJsonObject cfg = QJsonDocument::fromJson(f.readAll()).object();

    // 2. 解析缺陷信息
    m_classNames.clear();
    m_nameZh.clear();

    // 缺陷类型
    for(const QJsonValue &v : cfg.value(QStringLiteral("class_names")).toArray())
    {
        m_classNames << v.toString();
    }
    // 缺陷名称
    const QJsonObject zh = cfg.value(QStringLiteral("class_name_zh")).toObject();
    for(auto it = zh.constBegin(); it != zh.constEnd(); ++it)
    {
        m_nameZh.insert(it.key(), it.value().toString());
    }
    if(m_classNames.isEmpty())
    {
        if (error)
        {
            *error = QStringLiteral("models.json 缺少 class_names");
        }
        return false;
    }

    // 3.解析model信息
    const QJsonObject dlCfg = cfg.value(QStringLiteral("deep")).toObject();
    const QJsonObject rfCfg = cfg.value(QStringLiteral("rf")).toObject();

    m_impl->modelDir = dir;
    m_impl->rfFile          = jsonString(rfCfg, "file", QStringLiteral("rf.onnx"));
    m_impl->dlFile          = jsonString(dlCfg, "file", QStringLiteral("deep.onnx"));
    m_impl->dlInput         = jsonString(dlCfg, "input", QStringLiteral("ascan")).toStdString();
    m_impl->dlOutput        = jsonString(dlCfg, "output", QStringLiteral("logits")).toStdString();
    m_impl->rfInput         = jsonString(rfCfg, "input", QStringLiteral("features")).toStdString();
    m_impl->rfLabel         = jsonString(rfCfg, "output_label", QStringLiteral("label")).toStdString();
    m_impl->rfProb          = jsonString(rfCfg, "output_prob", QStringLiteral("probabilities")).toStdString();
    m_impl->nSignalFeatures = rfCfg.value(QStringLiteral("n_signal_features")).toInt(390);
    m_impl->nFeatures       = rfCfg.value(QStringLiteral("n_features")).toInt(409);
    m_impl->rfAccuracy      = rfCfg.value(QStringLiteral("accuracy")).toDouble(0.0);
    m_impl->dlAccuracy      = dlCfg.value(QStringLiteral("accuracy")).toDouble(0.0);

    // 4.解析元数据
    const QJsonObject metaCats = rfCfg.value(QStringLiteral("meta_categories")).toObject();
    m_impl->metaFields.clear();
    m_impl->metaCategories.clear();
    const QStringList fieldOrder{   QStringLiteral("fiber"), QStringLiteral("fiberGrade"),
                                    QStringLiteral("matrixGrade"), QStringLiteral("structure")};
    for(const QString &field : fieldOrder)
    {
        const QJsonArray arr = metaCats.value(field).toArray();
        QStringList cats;
        for(const QJsonValue &v : arr)
        {
            cats << v.toString();
        }
        m_impl->metaFields << field;
        m_impl->metaCategories << cats;
    }

    // 5. 懒加载model
    m_loaded = true;
    if (!this->setActiveModel(m_activeModelId, error)) // ***创建ORT会话
    {
        m_loaded = false;
        return false;
    }
    return true;
}

QList<ModelInfo> OnnxModels::availableModels() const
{
    // 目录中已存在的模型
    QList<ModelInfo> list;

    ModelInfo rf;
    rf.id = kModelRf;
    rf.nameZh = QStringLiteral("随机森林（RF）");
    rf.description = QStringLiteral("毫秒级；64帧AScan统计特征+元数据");
    rf.accuracy = m_impl ? m_impl->rfAccuracy : 0.0;
    list << rf;

    ModelInfo dl;
    dl.id = kModelDl;
    dl.nameZh = QStringLiteral("深度学习模型（CNN+LSTM+Transformer）");
    dl.description = QStringLiteral("精度更高；深度学习模型");
    dl.accuracy = m_impl ? m_impl->dlAccuracy : 0.0;
    list << dl;

    return list;
}

QString OnnxModels::activeModelName() const
{
    if (m_activeModelId == kModelDl)
    {
        return QStringLiteral("深度学习模型（CNN+LSTM+Transformer）");
    }
    return QStringLiteral("随机森林（RF）");
}

bool OnnxModels::isModelLoaded(const QString &id) const
{
    if (!m_impl)
        return false;

    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->sessions.find(id.toStdString()) != m_impl->sessions.end();
                // <std::string, std::unique_ptr<Ort::Session>> sessions;
                // sessions.find(key)：通过id，找到Session
                // 返回：在sessions{}中是否找到session{id}

}

// 对话框中切换模型A，懒加载
//      情况1：模型A已加载：1
//      情况2：模型A未加载：1--2.1--2.2
//
bool OnnxModels::setActiveModel(const QString &id, QString *error)
{
    // 只接受已有model_id
    if(id != kModelRf && id != kModelDl)
    {
        if(error)
        {
            *error = QStringLiteral("未知模型：%1，应选择rf或dl").arg(id);
        }
        return false;
    }

    // model未load
    if (!m_loaded)
    {
        if (error)
            *error = QStringLiteral("模型未加载");
        return false;
    }

    // ORT环境未建立
    if (!m_impl)
    {
        if (error)
            *error = QStringLiteral("ORT环境未建立");
        return false;
    }

    //*** 1.对话要求加载模型A，模型A已加载，sessions{}中有session{id}
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (m_impl->sessions.find(id.toStdString()) != m_impl->sessions.end())
        {
            m_activeModelId = id;
            return true;
        }
    }

    //*** 2.对话要求加载模型A，模型A从未加载过，第一次加载模型A
    const QString file = (id == kModelRf) ? m_impl->rfFile : m_impl->dlFile;
    const QString path = QDir(m_impl->modelDir).filePath(file);

    // 2.1 加载
    std::unique_ptr<Ort::Session> session;
    try
    {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(2);   // 推理线程
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef _WIN32
        // Windows的ORT路径参数是wchar_t*，支持中文路径
        session.reset(new Ort::Session(m_impl->env, path.toStdWString().c_str(), opts));    // 真正的加载
#else
        // Linux（Pi/Jetson）是 char*
        session.reset(new Ort::Session(m_impl->env, path.toStdString().c_str(), opts));
#endif
    }
    catch (const Ort::Exception &e)
    {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }

    // 2.2 放入缓存并切换，并发加载子线程
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);    // 持有锁，写sessions和m_activeModelId
        auto &slot = m_impl->sessions[id.toStdString()];    // 在sessions{}中插入占位槽<id_key, unique_ptr>
        if (!slot)                                          // 占位槽==空
            slot = std::move(session);                      // move
        m_activeModelId = id;                               // 切换id
    }
    return true;
}

// 子线程：用当前模型执行一次推理
PredictResult OnnxModels::predict(const QVector<qint16> &frames, int validLen, const MetaFields &meta) const
{
    PredictResult res;

    //
    if (!m_loaded || !m_impl)
    {
        res.error = QStringLiteral("模型未加载");
        return res;
    }
    if (frames.size() != AScanBuffer::Rows * AScanBuffer::Cols)
    {
        // 64帧*4000
        res.error = QStringLiteral("AScan窗口尺寸错误：%1，应为%2帧*%3采样点")
                        .arg(frames.size())
                        .arg(AScanBuffer::Rows)
                        .arg(AScanBuffer::Cols);
        return res;
    }
    if (validLen <= 0 || validLen > AScanBuffer::Cols)
    {
        // 采样点：250~4000
        res.error = QStringLiteral("采样点数非法：%1").arg(validLen);
        return res;
    }

    // 取当前模型的 id 与会话指针（持锁拷贝，之后不持锁推理，避免阻塞切换）；
    // 第一次切换会在 setActiveModel() 里同步加载，所以正常情况下这里一定有会话。

    // 1.取当前模型的id和session
    QString activeId;                   // 当前模型的id
    Ort::Session *session = nullptr;    // 当前模型的session
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        activeId = m_activeModelId;
        auto it = m_impl->sessions.find(activeId.toStdString());
        if (it != m_impl->sessions.end())
            session = it->second.get();
    }
    res.modelId = activeId;
    res.modelNameZh = (activeId == kModelDl)
            ? QStringLiteral("深度学习模型（CNN+LSTM+Transformer）")
            : QStringLiteral("随机森林（RF）");
    //res.modelNameZh = this->activeModelName();
    if (!session)
    {
        res.error = QStringLiteral("模型尚未加载：%1").arg(activeId);
        return res;
    }

    // 2.推理开始
    QElapsedTimer timer;
    timer.start();

    const int nClass = m_classNames.size();
    QVector<double> probs(nClass, 0.0);

    try
    {
        //*********** 随机森林 ************
        if (activeId == kModelRf)
        {
            // AScan信号的390维特征
            std::vector<float> feats;
            computeSignalFeatures(frames, validLen, feats);

            if (static_cast<int>(feats.size()) != m_impl->nSignalFeatures)
            {
                res.error = QStringLiteral("RF 信号特征维度错误：%1（应为%2）")
                                        .arg(feats.size())
                                        .arg(m_impl->nSignalFeatures);
                return res;
            }

            // 元数据特征19维
            auto metaValue = [&meta](const QString &field) -> QString
            {
                if (field == QLatin1String("fiber"))        return meta.fiber;
                if (field == QLatin1String("fiberGrade"))   return meta.fiberGrade;
                if (field == QLatin1String("matrixGrade"))  return meta.matrixGrade;
                if (field == QLatin1String("structure"))    return meta.structure;
                return QString();
            };
            for (int i = 0; i < m_impl->metaFields.size(); ++i)
            {
                const QStringList &cats = m_impl->metaCategories.at(i);
                const QString val = metaValue(m_impl->metaFields.at(i));
                int idx = cats.indexOf(val);
                if (idx < 0)
                    idx = cats.indexOf(QStringLiteral("unknown"));
                for (int c = 0; c < cats.size(); ++c)
                    feats.push_back(c == idx ? 1.0f : 0.0f);    // one-hot
            }

            // 409维
            if (static_cast<int>(feats.size()) != m_impl->nFeatures)
            {
                res.error = QStringLiteral("RF 特征维度错误：%1（应为 %2）")
                                .arg(feats.size())
                                .arg(m_impl->nFeatures);
                return res;
            }

            // ORT输入张量[1, 409]
            const std::array<int64_t, 2> shape{1, m_impl->nFeatures};
            Ort::Value tensor = Ort::Value::CreateTensor<float>(
                m_impl->memInfo, feats.data(), feats.size(), shape.data(), shape.size());
            const char *in[] = {m_impl->rfInput.c_str()};
            const char *out[] = {m_impl->rfLabel.c_str(), m_impl->rfProb.c_str()};  // label, 概率

            // ORT run
            auto outputs = session->Run(Ort::RunOptions{nullptr},
                                        in, &tensor, 1, out, 2);

            // 按缺陷类型顺序取概率
            const float *prob = outputs[1].GetTensorMutableData<float>();
            for (int i = 0; i < nClass; ++i)
                probs[i] = prob[i];
        }
        //*********** 深度学习模型 ************
        else
        {
            // 每帧前2000点
            const int rows = AScanBuffer::Rows;
            const int stride = AScanBuffer::Cols;
            const int deepCols = 2000;
            const int realCols = std::min(validLen, deepCols);
            const size_t count = static_cast<size_t>(rows) * deepCols;

            std::vector<float> input(count, 0.0f);
            double sum = 0.0, sumsq = 0.0;
            for (int r = 0; r < rows; ++r)
            {
                const qint16 *src = frames.constData() + r * stride;
                float *dst = input.data() + static_cast<size_t>(r) * deepCols;
                for (int c = 0; c < realCols; ++c)
                {
                    dst[c] = static_cast<float>(src[c]);
                    sum += dst[c];
                    sumsq += static_cast<double>(dst[c]) * dst[c];
                }
            }

            // 归一化
            const double mean = sum / count;
            const double stdv = std::sqrt(std::max(0.0, sumsq / count - mean * mean)) + 1e-8;
            for (float &v : input)
            {
                v = static_cast<float>((v - mean) / stdv);
            }

            // 构建输入张量[1, 64, 2000]
            const std::array<int64_t, 3> shape{1, rows, deepCols};
            Ort::Value tensor = Ort::Value::CreateTensor<float>(
                m_impl->memInfo, input.data(), count, shape.data(), shape.size());
            const char *in[] = {m_impl->dlInput.c_str()};
            const char *out[] = {m_impl->dlOutput.c_str()};

            // ORT run
            auto outputs = session->Run(Ort::RunOptions{nullptr},
                                        in, &tensor, 1, out, 1);

            // logits --> softmax
            const float *logits = outputs[0].GetTensorMutableData<float>();
            double maxLogit = logits[0];
            for (int i = 1; i < nClass; ++i)
                maxLogit = std::max(maxLogit, static_cast<double>(logits[i]));
            double sumExp = 0.0;
            for (int i = 0; i < nClass; ++i)
            {
                probs[i] = std::exp(logits[i] - maxLogit);
                sumExp += probs[i];
            }
            for (int i = 0; i < nClass; ++i)
            {
                probs[i] /= sumExp; // 缺陷分类概率
            }
        }
    }
    catch (const Ort::Exception &e)
    {
        res.error = QString::fromUtf8(e.what());
        return res;
    }

    int best = 0;
    for (int i = 1; i < nClass; ++i)
    {
        if (probs[i] > probs[best])
            best = i;
    }

    res.prediction.code = m_classNames.value(best);                 // Dl
    res.prediction.nameZh = m_nameZh.value(res.prediction.code);    // 分层
    res.prediction.confidence = probs.value(best);                  // 最大概率0~1
    res.prediction.probabilities = probs;                           // 全部5分类概率
    res.prediction.latencyMs = timer.elapsed();
    res.prediction.valid = true;
    res.latencyMs = res.prediction.latencyMs;
    res.valid = true;
    return res;
}
