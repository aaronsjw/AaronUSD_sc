#include "specimenDialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFile>
#include <QJsonDocument>
#include <QMessageBox>
#include <QInputDialog>
#include <QDir>
#include <QPushButton>


SpecimenDialog::SpecimenDialog(const QString &dataDir, QWidget *parent) :
    QDialog(parent), m_dataPath(dataDir + "/specimens.json")
{
    // 确保 data 目录存在
    QDir().mkpath(dataDir);
    m_dataPath = dataDir + "/specimens.json";

    setWindowTitle(QStringLiteral("工件库信息管理"));
    setMinimumSize(600, 400);

    // ---------- 构建 UI ----------
    QHBoxLayout *mainLayout = new QHBoxLayout;

    // 左侧工件列表
    m_list = new QListWidget;
    mainLayout->addWidget(m_list, 1);

    // 右侧编辑区
    QVBoxLayout *editLayout = new QVBoxLayout;

    // 辅助函数：创建一行 label + widget
    auto addRow = [&](const QString &labelText, QWidget *widget)
    {
        QHBoxLayout *row = new QHBoxLayout;
        QLabel *label = new QLabel(labelText);
        label->setFixedWidth(80);          // 统一标签宽度，保持对齐
        row->addWidget(label);
        row->addWidget(widget);
        editLayout->addLayout(row);
    };

    // 增强体
#if 0
    m_comboFiber = new QComboBox;
    m_comboFiber->addItems({"CF", "GF", "BF", "AF", "CSiC", "NaN"});
    addRow(tr("增强体"), m_comboFiber);

    // 基体材料
    m_comboMatrix = new QComboBox;
    m_comboMatrix->addItems({"EP", "BMI", "PI", "TP", "SiC", "NaN"});
    addRow(tr("基体材料"), m_comboMatrix);
#else
    // ---------- 增强体 (下拉框 + 牌号) ----------
    QHBoxLayout *rowFiber = new QHBoxLayout;
    QLabel *labelFiber = new QLabel(tr("增强体"));
    labelFiber->setFixedWidth(80);
    rowFiber->addWidget(labelFiber);

    m_comboFiber = new QComboBox;
    m_comboFiber->addItems({"CF", "GF", "BF", "AF", "CSiC", "NaN"});
    rowFiber->addWidget(m_comboFiber);

    m_editFiberGrade = new QLineEdit;
    m_editFiberGrade->setPlaceholderText(tr("牌号，如 QW280"));
    rowFiber->addWidget(m_editFiberGrade);

    editLayout->addLayout(rowFiber);

    // ---------- 基体材料 (下拉框 + 牌号) ----------
    QHBoxLayout *rowMatrix = new QHBoxLayout;
    QLabel *labelMatrix = new QLabel(tr("基体材料"));
    labelMatrix->setFixedWidth(80);
    rowMatrix->addWidget(labelMatrix);

    m_comboMatrix = new QComboBox;
    m_comboMatrix->addItems({"EP", "BMI", "PI", "TP", "SiC", "NaN"});
    rowMatrix->addWidget(m_comboMatrix);

    m_editMatrixGrade = new QLineEdit;
    m_editMatrixGrade->setPlaceholderText(tr("牌号，如 1316"));
    rowMatrix->addWidget(m_editMatrixGrade);

    editLayout->addLayout(rowMatrix);
#endif

    // 结构/工艺
    m_comboStructure = new QComboBox;
    m_comboStructure->addItems({"Plate", "Taper", "RZone", "BondPP", "BondSC", "Hybrid", "NaN"});
    addRow(tr("结构/工艺"), m_comboStructure);

    // 检测方法
    m_comboMethod = new QComboBox;
    m_comboMethod->addItems({"WRUT", "WPUT", "DBUT", "PAUT", "AUT", "LUT", "NaN"});
    addRow(tr("检测方法"), m_comboMethod);

    // 缺陷类型
    m_comboDefectType = new QComboBox;
    m_comboDefectType->addItems({"OK", "Dl", "Db", "Po", "Vo", "In", "Fb", "Rs", "Uc", "NaN"});
    addRow(tr("缺陷类型"), m_comboDefectType);

    // 型号编号
    m_editCode = new QLineEdit("Z109");
    addRow(tr("型号编号"), m_editCode);

    // 操作按钮
    QPushButton *btnSave = new QPushButton(QStringLiteral("保存当前工件"));
    QPushButton *btnNew = new QPushButton(QStringLiteral("另存为新工件"));
    QPushButton *btnDelete = new QPushButton(QStringLiteral("删除当前工件"));
    QHBoxLayout *buttonLayout = new QHBoxLayout;
    buttonLayout->addWidget(btnSave);
    buttonLayout->addWidget(btnNew);
    buttonLayout->addWidget(btnDelete);
    buttonLayout->addStretch();
    editLayout->addLayout(buttonLayout);

    mainLayout->addLayout(editLayout, 2);

    // 底部确定/取消
    QHBoxLayout *bottomLayout = new QHBoxLayout;
    QPushButton *btnOK = new QPushButton(QStringLiteral("确定"));
    QPushButton *btnCancel = new QPushButton(QStringLiteral("取消"));
    bottomLayout->addStretch();
    bottomLayout->addWidget(btnOK);
    bottomLayout->addWidget(btnCancel);

    QVBoxLayout *outerLayout = new QVBoxLayout;
    outerLayout->addLayout(mainLayout);
    outerLayout->addLayout(bottomLayout);
    setLayout(outerLayout);

    // ---------- 信号连接 ----------
    connect(m_list, &QListWidget::currentItemChanged,
            this, &SpecimenDialog::onSpecimenSelected);
    connect(btnSave, &QPushButton::clicked, this, &SpecimenDialog::onSaveCurrent);
    connect(btnNew, &QPushButton::clicked, this, &SpecimenDialog::onSaveAsNew);
    connect(btnDelete, &QPushButton::clicked, this, &SpecimenDialog::onDeleteSpecimen);
    connect(btnOK, &QPushButton::clicked, this, &SpecimenDialog::onAccept);
    connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);

    // ---------- 加载数据 ----------
    _loadSpecimens();
}

void SpecimenDialog::_loadSpecimens()
{
    QFile file(m_dataPath);
    if (!file.open(QIODevice::ReadOnly)) {
        // 文件不存在或不可读，初始化空结构
        m_lastUsedName.clear();
        m_specimens = QJsonArray();
        m_list->clear();
        return;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        m_lastUsedName.clear();
        m_specimens = QJsonArray();
        m_list->clear();
        return;
    }

    QJsonObject root = doc.object();
    m_lastUsedName = root.value("lastUsed").toString();
    m_specimens = root.value("specimens").toArray();

    // 填充列表
    m_list->clear();
    for (int i = 0; i < m_specimens.size(); ++i) {
        QJsonObject obj = m_specimens[i].toObject();
        QString name = obj.value("name").toString();
        if (!name.isEmpty()) {
            m_list->addItem(name);
        }
    }

    // 选中上次使用的工件
    if (!m_lastUsedName.isEmpty()) {
        QList<QListWidgetItem *> items = m_list->findItems(m_lastUsedName, Qt::MatchExactly);
        if (!items.isEmpty()) {
            m_list->setCurrentItem(items.first());
        }
    }
    // 如果没有选中任何项，且有列表项，默认选中第一个
    if (!m_list->currentItem() && m_list->count() > 0) {
        m_list->setCurrentRow(0);
    }
}

void SpecimenDialog::_saveSpecimens()
{
    QJsonObject root;
    root["lastUsed"] = m_lastUsedName;
    root["specimens"] = m_specimens;

    QFile file(m_dataPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        file.close();
    }
}

void SpecimenDialog::_populateFields(const QJsonObject &spec)
{
    // 使用 value("key", default) 保证安全
    m_comboFiber->setCurrentText(spec.value("fiber").toString("CF"));
    m_editFiberGrade->setText(spec.value("fiberGrade").toString());   // 新增
    m_comboMatrix->setCurrentText(spec.value("matrix").toString("EP"));
    m_editMatrixGrade->setText(spec.value("matrixGrade").toString()); // 新增
    m_comboStructure->setCurrentText(spec.value("structure").toString("Plate"));
    m_comboMethod->setCurrentText(spec.value("method").toString("WRUT"));
    m_comboDefectType->setCurrentText(spec.value("defectType").toString("Dl"));
    m_editCode->setText(spec.value("code").toString("Z109"));
}

QJsonObject SpecimenDialog::_collectFields() const
{
    QJsonObject spec;
    spec["fiber"] = m_comboFiber->currentText();
    spec["fiberGrade"] = m_editFiberGrade->text();   // 新增
    spec["matrix"] = m_comboMatrix->currentText();
    spec["matrixGrade"] = m_editMatrixGrade->text(); // 新增
    spec["structure"] = m_comboStructure->currentText();
    spec["method"] = m_comboMethod->currentText();
    spec["defectType"] = m_comboDefectType->currentText();
    spec["code"] = m_editCode->text();
    return spec;
}

void SpecimenDialog::onSpecimenSelected(QListWidgetItem *item)
{
    if (!item) return;
    QString name = item->text();
    for (int i = 0; i < m_specimens.size(); ++i) {
        QJsonObject obj = m_specimens[i].toObject();
        if (obj.value("name").toString() == name) {
            _populateFields(obj);
            break;
        }
    }
}

void SpecimenDialog::onSaveCurrent()
{
    QListWidgetItem *item = m_list->currentItem();
    if (!item) return;

    QString oldName = item->text();
    QJsonObject updated = _collectFields();
    updated["name"] = oldName;   // 名称保持不变

    // 查找并更新原对象
    for (int i = 0; i < m_specimens.size(); ++i) {
        QJsonObject obj = m_specimens[i].toObject();
        if (obj.value("name").toString() == oldName) {
            m_specimens[i] = updated;
            break;
        }
    }
    _saveSpecimens();
}

void SpecimenDialog::onSaveAsNew()
{
    bool ok;
    QString newName = QInputDialog::getText(this, QStringLiteral("新建工件"),
                                            QStringLiteral("工件名称:"), QLineEdit::Normal, "", &ok);
    if (!ok || newName.isEmpty()) return;

    // 检查重名
    for (int i = 0; i < m_specimens.size(); ++i) {
        if (m_specimens[i].toObject().value("name").toString() == newName) {
            QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("工件名称已存在，请重新输入。"));
            return;
        }
    }

    QJsonObject spec = _collectFields();
    spec["name"] = newName;
    m_specimens.append(spec);
    m_list->addItem(newName);
    m_list->setCurrentRow(m_list->count() - 1); // 选中新项
    _saveSpecimens();
}

void SpecimenDialog::onDeleteSpecimen()
{
    QListWidgetItem *item = m_list->currentItem();
    if (!item) return;

    QString name = item->text();
    QMessageBox::StandardButton ret = QMessageBox::question(
        this, QStringLiteral("确认删除"),
        QStringLiteral("确定要删除工件 \"%1\" 吗？").arg(name),
        QMessageBox::Yes | QMessageBox::No);

    if (ret != QMessageBox::Yes) return;

    // 从数组中移除
    for (int i = 0; i < m_specimens.size(); ++i) {
        if (m_specimens[i].toObject().value("name").toString() == name) {
            m_specimens.removeAt(i);
            break;
        }
    }

    // 从列表中移除
    delete m_list->takeItem(m_list->row(item));

    // 如果删除的是 lastUsed，则清空 lastUsed
    if (m_lastUsedName == name) {
        m_lastUsedName.clear();
    }

    _saveSpecimens();
}

void SpecimenDialog::onAccept()
{
    if (m_list->currentItem()) {
        m_lastUsedName = m_list->currentItem()->text();
    } else {
        m_lastUsedName.clear();
    }
    _saveSpecimens();
    accept();
}

QString SpecimenDialog::selectedName() const
{
    return m_list->currentItem() ? m_list->currentItem()->text() : QString();
}

QJsonObject SpecimenDialog::currentSpecimen() const
{
    return _collectFields();
}

QJsonObject SpecimenDialog::loadSpecimenByName(const QString &dataDir, const QString &name)
{
    QString path = dataDir + "/specimens.json";
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QJsonObject();

    QByteArray data = file.readAll();
    file.close();

    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return QJsonObject();

    QJsonObject root = doc.object();
    QJsonArray specs = root["specimens"].toArray();
    for (int i = 0; i < specs.size(); ++i) {
        QJsonObject obj = specs[i].toObject();
        if (obj.value("name").toString() == name) {
            return obj;
        }
    }
    return QJsonObject();
}
