#include "UltraController.h"

#include <QMetaObject>
#include <QThread>

UltraController::UltraController(QObject *parent)
    : QObject(parent)
{
    m_thread = new QThread;
    m_worker = new UltraWorker;
    m_worker->moveToThread(m_thread);

    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater); // 子线程退出时释放worker
    connect(m_thread, &QThread::finished, m_thread, &QThread::deleteLater); // 线程退出时释放Qthread

    m_thread->start();
}

UltraController::~UltraController()
{
    if(m_worker)
        m_worker->stop();   // bug #3: 置m_stopFlag并wakeAll，打破sampling()阻塞循环

    m_thread->quit();
    m_thread->wait();
    m_thread = nullptr;
    m_worker = nullptr;
}

// 必须用 QueuedConnection 派到 worker 线程：CinchDevice 的串口句柄是重叠
// I/O（CreateFile + OVERLAPPED），创建线程与使用线程不同时，CDC/CH340 驱动
// 会写不进 AT 指令（实测「打开设备成功」但一帧都收不到）。
// 直接 m_worker->launch() 会在调用者线程（主线程）执行，正是原来的坑。
void UltraController::launchDevice(uint16_t _vid, uint16_t _pid)
{
    QMetaObject::invokeMethod(m_worker, [this, _vid, _pid]() {
        m_worker->launch(_vid, _pid);
    }, Qt::QueuedConnection);
}

void UltraController::launchDevice(SettingsWindow::UltraSettings _settings)
{
    QMetaObject::invokeMethod(m_worker, [this, _settings]() {
        m_worker->launch(_settings);
    }, Qt::QueuedConnection);
}
