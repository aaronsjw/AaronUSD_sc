#ifndef SERIALWORKER_H
#define SERIALWORKER_H

#include <QObject>
#include <QSerialPort>

#include "defines.h"


class SerialWorker : public QObject
{
    Q_OBJECT

public:
    typedef union
    {
        VERSION_PAYLOAD   VERSION_DATA;
        LOCATION_PAYLOAD  LOCATION_DATA;          // {index, time_us, x, y, z}
        ACK_PAYLOAD       ACK_DATA;               // 主机DO, MOVE命令时，需要等待从机完成动作后，ACK    // TODO
        CONFIG_PAYLOAD    CONFIG_DATA;            // {value, index} or {param1, param3}
        unsigned char payload[3000];
    }ParseUnion;

public:
    static SerialWorker* setWorkerInThread(QString portName, int baud);     // static ctr
    void startWorkerThread();           // bug #20 把启动推迟到调用方connect之后

public slots:
    void slot_openSerialPort();         // 主窗口点击“连接”时：子线程第一次start()，或已经start()
    void slot_closeSerialPort();        // 主窗口点击“断开”时：串口断开时
    void slot_readDate();               // 串口readyRead()时
    void sendCMD(uint16_t cmd_id,       // 子线程发送<CMD, param1~6>
                 float param1,
                 float param2,
                 uint32_t param3,
                 uint32_t param4,
                 int32_t param5,
                 int32_t param6);

signals:
    void signal_connectIsSuccess(bool ok, const QString &err);     // 主窗口“连接”==>串口连接后，m_worker发给成功与否===>MainWindow
    void deleteObjAndNewNext();             // 主窗口m_serialWorker->deleteObjAndNewNext()===>thread->quit()
                                            //                                           ===>worker->deletelater()

    /***通知主机：收到信息***/   // FIXME: 函数名应该是sendVersion_toHost()
    void signal_sendVersion(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);         // TODO:
    void signal_sendLocation(int32_t index, long long time_us, float x, float y, float z);  // m_worker接收到串口DATA帧，解析后，发送给MainWindow
    void signal_sendConfig(float, float, uint32_t, uint32_t, int32_t, int32_t);             // m_worker接收到一个配置后，发送给MainWindow

private:
    explicit SerialWorker(){};
    void _setPortName(QString str,int baud);
    void _send(uint8_t *p, unsigned count);     // 底层发送Bytes，字节，长度
    void _parseFSM(unsigned char data);         // 帧解析状态机，输入一个char推一下FSM
    void _data_extraction();

private:
    QSerialPort     *m_serial = nullptr;
    QThread         *m_thread = nullptr;
    QString         m_portName;
    int             m_baudRate = QSerialPort::Baud115200;

    // bug #19: 全局变量改为私有成员
    ParseStruct     m_parse = {};               // FSM状态 + 长度/CRC暂存
    ParseUnion      m_rxdata_union = {};        // 解析后的DATA
    uint32_t        m_crcAccum = 0xffffffff;    // 原_parseFSM()内的static变量

};





#endif // WORKERTHREAD_H
