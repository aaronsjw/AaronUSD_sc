#ifndef ULTRACONTROLLER_H
#define ULTRACONTROLLER_H

#include <QObject>
#include <atomic>
#include <thread>
#include <QThread>
#include <QMutex>
#include <QWaitCondition>

#include "UltraWorker.h"
#include "settingswindow.h"


/*
 * 线程控制类
 *      线程新建/中止
 *      线程启动、暂停、恢复、停止
 *      mainwindow和ultrasonic之间的信号槽
 *      内含一个设备worker类，一个线程对应一个worker
 */
class UltraController : public QObject
{
    Q_OBJECT
public:
    explicit UltraController(QObject *parent = nullptr);
    ~UltraController() override;

    void launchDevice(uint16_t _vid, uint16_t _pid);
    void launchDevice(SettingsWindow::UltraSettings _settings);

public slots:
signals:


//***************************** 以下只与线程相关
public:
    QThread*         m_thread;
    UltraWorker*    m_worker;
};

#endif // ULTRACONTROLLER_H
