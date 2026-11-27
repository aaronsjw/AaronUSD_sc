#ifndef ONNXMODELS_H
#define ONNXMODELS_H

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>


// 模型信息
struct ModelInfo
{
    QString id;           // RF, DL
    QString nameZh;       // 随机森林（RF），深度模型（CNN+LSTM+Transformer）
    QString description;  // 精度/速度/输入说明
    double accuracy = 0.0;
};

// 模型推理输出：缺陷类型
struct ClassPrediction
{
    QString code;                   // Cp, Db, Dl, OK, Po
    QString nameZh;                 // 耦合不良, 脱粘, 分层, 好区, 孔隙
    double confidence = 0.0;        // 置信率
    QVector<double> probabilities;  // 缺陷类型概率
    qint64 latencyMs = 0;           // 模型耗时
    bool valid = false;             // 是否成功
};

// 元数据输入，19维度
struct MetaFields
{
    QString fiber;        // 纤维类型
    QString fiberGrade;   // 纤维牌号
    QString matrixGrade;  // 树脂牌号   // TODO: 暂时没有树脂类型，RF需要重新训练
    QString structure;    // 零件结构，Plate, BondPP, Taper
};

// 模型一次推理
struct PredictResult
{
    QString modelId;            // 当前模型：RF, DL
    QString modelNameZh;        // 模型名
    ClassPrediction prediction; // 当前模型的判断结果
    qint64 latencyMs = 0;       // 总耗时
    bool valid = false;         // 是否成功
    QString error;              // 失败原因
};


/*
 * ONNX Runtime推理封装
 */
class OnnxModels
{
public:
    OnnxModels();
    ~OnnxModels();
    OnnxModels(const OnnxModels &) = delete;
    OnnxModels &operator=(const OnnxModels &) = delete;

    bool load(const QString &dir, QString *error = nullptr);    // 懒加载model， ai_models/models.json元数据+deep.onnx+rf.onnx
    bool isLoaded() const { return m_loaded; }

    QList<ModelInfo> availableModels() const;                           // 返回模型列表
    QString activeModelId() const { return m_activeModelId; }           // 当前模型id
    QString activeModelName() const;                                    // 当前模型名字string
    bool setActiveModel(const QString &id, QString *error = nullptr);   // 切换模型，首次切换要加载
    bool isModelLoaded(const QString &id) const;                        // 模型未加载/加载中/已加载

    QStringList classNames() const { return m_classNames; }                             // 缺陷类别，Dl
    QString nameZh(const QString &code) const { return m_nameZh.value(code); }          // 缺陷类型名称
    static bool isOkClass(const QString &code) { return code == QLatin1String("OK"); }  // 是否好区

    // 使用当前模型，执行一次推理
    PredictResult predict(const QVector<qint16> &frames,    // 64帧
                          int validLen,                     // 实际采样点2000
                          const MetaFields &meta) const;    // 元数据

private:
    // 懒加载
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    QString m_activeModelId = QStringLiteral("dl");     // 默认RF，共享数据，需要加锁


    QStringList m_classNames;                           // 缺陷类别顺序，models.json
    QMap<QString, QString> m_nameZh;                    // 缺陷类别-缺陷名称
    bool m_loaded = false;


};

#endif // ONNXMODELS_H
