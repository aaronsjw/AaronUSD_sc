// specimendialog.h
#ifndef SPECIMENDIALOG_H
#define SPECIMENDIALOG_H

#include <QDialog>
#include <QListWidget>
#include <QComboBox>
#include <QLineEdit>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>

class SpecimenDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SpecimenDialog(const QString &dataDir, QWidget *parent = nullptr);

    QString selectedName() const;                // 用户选中的工件名称
    QJsonObject currentSpecimen() const;         // 当前工件的各字段值

    // 静态辅助：根据名称加载单个工件，若不存在返回空对象
    static QJsonObject loadSpecimenByName(const QString &dataDir, const QString &name);

private slots:
    void onSpecimenSelected(QListWidgetItem *item);
    void onSaveCurrent();
    void onSaveAsNew();
    void onDeleteSpecimen();
    void onAccept();

private:
    void _loadSpecimens();                          // 从 JSON 读取
    void _saveSpecimens();                          // 写回 JSON
    void _populateFields(const QJsonObject &spec);  // 填充右侧编辑区
    QJsonObject _collectFields() const;             // 从编辑区收集字段

    QString m_dataPath;
    QString m_lastUsedName;
    QJsonArray m_specimens;

    // 左侧列表
    QListWidget *m_list;

    // 右侧编辑控件
    QComboBox *m_comboFiber;
    QLineEdit *m_editFiberGrade;   // 增强体牌号
    QComboBox *m_comboMatrix;
    QLineEdit *m_editMatrixGrade;  // 基体牌号
    QComboBox *m_comboStructure;
    QComboBox *m_comboMethod;
    QComboBox *m_comboDefectType;
    QLineEdit *m_editCode;
};

#endif // SPECIMENDIALOG_H
