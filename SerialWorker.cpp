#include "SerialWorker.h"
#include <QThread>
#include <QDebug>
#include <QMessageBox>
#include <QByteArray>
#include <chrono>
#include <thread>   //rpi


//***********************************************************************************
// 数据处理流程：
//  1.串口接收1Byte，解析1Byte                 char c;
//  2.根据状态机填写帧包，                      ParseStruct m_parse;
//  3.如果crc校验通过，data_extraction();      SerialWork::ParseUnion m_rxdata_union;
//  4.把DATA发送到MainWindow

// bug #19: 全局变量改为私有成员
//ParseStruct   m_parse;                   // 从网络上拿到的帧包
//SerialWorker::ParseUnion m_rxdata_union;  // 解析后得到的DATA
//uint32_t    location_head[2];           // index, time_us     bug #19
//float       location_data[3];           // (x,y,z)


SerialWorker *SerialWorker::setWorkerInThread(QString portName, int baud)
{
    QThread *thread = new QThread();        // FIXME: 内存泄露，thread，worker
    SerialWorker *worker = new SerialWorker();
    worker->m_thread = thread;              // 记下来，供startWorkerThread()用
    worker->moveToThread(thread);
    worker->_setPortName(portName, baud);

    // 子线程开始时：
    connect(thread, SIGNAL(started()), worker, SLOT(slot_openSerialPort()));

    // 子线程结束时：
    //      子线程收到来自MainWindow的信号
    connect(thread, SIGNAL(finished()), thread, SLOT(quit()));
    connect(thread, SIGNAL(finished()), thread, SLOT(deleteLater()));
    connect(worker, SIGNAL(deleteObjAndNewNext()), thread, SLOT(quit()));
    connect(worker, SIGNAL(deleteObjAndNewNext()), worker, SLOT(deleteLater()));

    // 主线程命令：子线程开始；子线程一开始就openSerial
//    thread->start();    // bug #20 fix X: 挪到调用方 connect 完之后，见 startWorkerThread()

    return worker;
}

void SerialWorker::startWorkerThread()
{
    if(m_thread != nullptr)
        m_thread->start();
}

//****************************************************** slots: 主窗口打开串口，主窗口关闭串口，串口硬件有数据，主窗口控件命令
void SerialWorker::slot_openSerialPort()
{
    qDebug() << __FUNCTION__ << __LINE__ << m_portName << " " << m_baudRate;

    m_serial = nullptr;
    if(m_portName.isEmpty())    // bug #20
    {
        qWarning() << QStringLiteral("串口名为空，取消打开串口");
        emit signal_connectIsSuccess(false, QStringLiteral("串口列表为空：请确认设备已插入，且 settings.ini 的 PORTNAME与该设备描述一致"));
        return;
    }

    // 1.建立串口对象
    m_serial = new QSerialPort(this);
    connect(m_serial, SIGNAL(readyRead()), this, SLOT(slot_readDate()));    // 当串口硬件有数据时，放成功里 TODO

    // 2.设置串口
    m_serial->setPortName(m_portName);
    m_serial->setBaudRate(m_baudRate);
    m_serial->setDataBits(QSerialPort::Data8);
    m_serial->setParity(QSerialPort::NoParity);
    m_serial->setStopBits(QSerialPort::OneStop);
    m_serial->setFlowControl(QSerialPort::NoFlowControl);

    // 3.打开串口，并发信号
    if (m_serial->open(QIODevice::ReadWrite))
    {
        emit signal_connectIsSuccess(true, QString());     // 通知MainWindow
        sendCMD(DO_CONNECT,0,0,0,0,0,0);
        sendCMD(GET_VERSION,0,0,0,0,0,0);
//        sendCMD(GET_ALL_CONFIGS,0,0,0,0,0,0);   // 上位机询问GET_ALL_CONFIGS，下位机依次GET_ONE_CONFIG
        sendCMD(GET_LOCATION,0,0,0,0,0,0);
    }
    else
    {
        emit signal_connectIsSuccess(false, m_serial->errorString());
    }
}

void SerialWorker::slot_closeSerialPort()
{
    qDebug() << "SerialWork::closeSerialPort()";

    if(m_serial != NULL)
    {
        if(m_serial->isOpen())
        {
            sendCMD(DO_DISCONNECT, 0, 0, 0, 0, 0, 0);   // TODO: 发给下位机后，应该等下位机ACK后再断开
            m_serial->waitForBytesWritten(500);         // bug #21: 等DO_DISCONNECT真正发出，代替盲等2s
//            std::this_thread::sleep_for(std::chrono::seconds(2));

            m_serial->readAll();
            m_serial->close();
            delete m_serial;
            m_serial = NULL;

        }
    }
}

void SerialWorker::slot_readDate()
{
    char c;
    uint32_t nbytes;

    nbytes = m_serial->bytesAvailable();
    for(uint32_t i = 0; i < nbytes; i++)
    {
        // 读一个char
        m_serial->getChar(&c);
        //qDebug() << QByteArray(1,c).toHex();

        // 处理一个char
        _parseFSM(c);
    }
}

void SerialWorker::sendCMD(uint16_t cmd_id, float param1, float param2, uint32_t param3, uint32_t param4, int32_t param5, int32_t param6)
{
    // 把cmd_id, param1~6，打包成一帧，主机发送
    struct CMD_STRUCT data_cmd_long;
    data_cmd_long.header1 = 0x55;
    data_cmd_long.header2 = 0xAA;
    data_cmd_long.id = cmd_id;
    data_cmd_long.length = sizeof(data_cmd_long) - 10;  // 10={帧头+cmd_id+length+crc32}

    data_cmd_long.param1 = param1;
    data_cmd_long.param2 = param2;
    data_cmd_long.param3 = param3;
    data_cmd_long.param4 = param4;
    data_cmd_long.param5 = param5;
    data_cmd_long.param6 = param6;

    int len = sizeof(data_cmd_long) - 4;    // 4={crc32}, 不含校验位
    uint32_t check_crc = 0xffffffff;
    data_cmd_long.check_crc = crc_crc32(check_crc, (uint8_t *)(&data_cmd_long), len);   // 一串时，符合网页

    // 串口发送Bytes
    this->_send((uint8_t *)(&data_cmd_long), sizeof(data_cmd_long));
}


//****************************************************** private:
void SerialWorker::_setPortName(QString str, int baud)
{
    m_portName = str;
    m_baudRate = baud;
}

void SerialWorker::_send(uint8_t *p, unsigned count)
{
    if(m_serial != NULL)
    {
        if(m_serial->isOpen())
        {
            // 串口发送数据
            if (m_serial->write((const char*)p, count) != count)  // 为什么出错要return呢？
            {
                return;
            }
            else
            {
                m_serial->flush();
            }
        }
    }
}

void SerialWorker::_parseFSM(unsigned char data)
{
//    // bug #19
//    static uint32_t m_crcAccum = 0xffffffff;   // 只初始化一次

    // 有限状态机FSM，来一个char推一下状态机
    switch(m_parse.state)
    {
    // 帧头
    case OSC_PARSE_STATE_WAIT_SYNC1:
        if(data == OSC_PARSE_STATE_SYNC1_ID)    // 0xAA
        {
            m_parse.state = OSC_PARSE_STATE_WAIT_SYNC2;
            m_crcAccum = 0xffffffff/*1*/;
            m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);
        }
        break;
    case OSC_PARSE_STATE_WAIT_SYNC2:
        if (data == OSC_PARSE_STATE_SYNC2_ID)   // 0x55
        {
            m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);
            m_parse.state = OSC_PARSE_STATE_WAIT_ID_L;
        }
        else
        {
            m_parse.state = OSC_PARSE_STATE_WAIT_SYNC1;
        }
        break;

    // CMD_ID
    case OSC_PARSE_STATE_WAIT_ID_L:
        m_parse.id_temp = data;
        m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);
        m_parse.state = OSC_PARSE_STATE_WAIT_ID_H;
        break;
    case OSC_PARSE_STATE_WAIT_ID_H:
        m_parse.id =data<<8 | m_parse.id_temp;
        m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);
        m_parse.state = OSC_PARSE_STATE_WAIT_LENGTH_L;
        break;

    // length
    case OSC_PARSE_STATE_WAIT_LENGTH_L:
        m_parse.length_temp = data;
        m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);
        m_parse.state = OSC_PARSE_STATE_WAIT_LENGTH_H;
        break;
    case OSC_PARSE_STATE_WAIT_LENGTH_H:
        m_parse.length =data<<8 | m_parse.length_temp;
        m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);

//        if (m_parse.length > 0 && m_parse.length<10000)   // TODO: 为什么时10000
        if (m_parse.length > 0 && m_parse.length <= sizeof(m_rxdata_union.payload))     // bug #5: 串口接收缓冲区溢出
        {
            m_parse.count = 0;
            m_parse.state = OSC_PARSE_STATE_PAYLOAD;
        }
        else
        {
            m_parse.state = OSC_PARSE_STATE_WAIT_SYNC1;
        }
        break;

    // payload
    case OSC_PARSE_STATE_PAYLOAD:
        *((char *)(m_rxdata_union.payload) + m_parse.count) = data;    // TODO: (char *)应该是(unsigned char*)
        m_crcAccum = crc32_tab[(m_crcAccum ^ data) & 0xff] ^ (m_crcAccum >> 8);
        if (++m_parse.count == m_parse.length)
            m_parse.state = OSC_PARSE_STATE_CHECK1;
        break;

    // crc32
    case OSC_PARSE_STATE_CHECK1:
        m_parse.check_temp1 = data;
        m_parse.state = OSC_PARSE_STATE_CHECK2;
        break;
    case OSC_PARSE_STATE_CHECK2:
        m_parse.check_temp2 = data;
        m_parse.state = OSC_PARSE_STATE_CHECK3;
        break;
    case OSC_PARSE_STATE_CHECK3:
        m_parse.check_temp3 = data;
        m_parse.state = OSC_PARSE_STATE_CHECK4;
        break;
    case OSC_PARSE_STATE_CHECK4:
        m_parse.check = (data<<24) |(m_parse.check_temp3<<16) |(m_parse.check_temp2<<8) |(m_parse.check_temp1); // 接收到的
        m_crcAccum = m_crcAccum ^ 0xFFFFFFFF;                                                                   // 本地计算得到

        // 通过校验，把payload转成data
        if (m_parse.check == m_crcAccum)
        {
           _data_extraction();
        }
        else
        {
            qDebug() << QStringLiteral("****CRC32校验失败****");
            qDebug() << QStringLiteral("本地计算：") << QString("%1").arg(m_crcAccum, 8,16,QLatin1Char('0'));
            qDebug() << QStringLiteral("接收到的：") << QString("%1").arg(m_parse.check, 8,16,QLatin1Char('0'));
        }
        m_parse.state = OSC_PARSE_STATE_WAIT_SYNC1;
        break;

    default:
        break;
    }
}

void SerialWorker::_data_extraction()
{
//    qDebug() << "[_data_extraction():校验成功] "
//             << "cmd_id=" << QString("%1").arg(m_parse.id, 8,16,QLatin1Char('0'))
//             << ", index=" << QString("%1").arg(m_rxdata_union.CONFIG_DATA.param3, 8,16,QLatin1Char('0'));

    // 串口input数据，通过校验后，根据id通知MainWindow
    switch (m_parse.id)
    {
    case GET_VERSION:
        qDebug() << "[***m_worker]接收到VERSION_PAYLOAD：";
        emit signal_sendVersion(m_rxdata_union.VERSION_DATA.software_ver,
                                m_rxdata_union.VERSION_DATA.hardware_ver,
                                m_rxdata_union.VERSION_DATA.board_ver,
                                m_rxdata_union.VERSION_DATA.sn[0],
                                m_rxdata_union.VERSION_DATA.sn[1],
                                m_rxdata_union.VERSION_DATA.sn[2]);
        break;
    case GET_LOCATION:
//        qDebug() << "[***m_worker]接收到位置信息：LOCATION_PAYLOAD";
//        qDebug() << m_rxdata_union.LOCATION_DATA.index
//                 << m_rxdata_union.LOCATION_DATA.time_us
//                 << m_rxdata_union.LOCATION_DATA.x
//                 << m_rxdata_union.LOCATION_DATA.y
//                 << m_rxdata_union.LOCATION_DATA.z;
        emit signal_sendLocation(m_rxdata_union.LOCATION_DATA.index,
                                 (long long)m_rxdata_union.LOCATION_DATA.time_us,
                                 m_rxdata_union.LOCATION_DATA.x,
                                 m_rxdata_union.LOCATION_DATA.y,
                                 m_rxdata_union.LOCATION_DATA.z);
        break;
    case GET_ONE_CONFIG:
        // 1.从机接收到，修改从机参数后
        // 2.从机回复
        // 3.主机串口接收到GET_ONE_CONFIG
        // 4.主机串口发signal_sendConfig===>通知MainWindow的slot_receiveConfig
        //
        qDebug() << QStringLiteral("[***m_worker]接收到配置信息：GET_ONE_CONFIG");
        emit signal_sendConfig(m_rxdata_union.CONFIG_DATA.param1,
                               m_rxdata_union.CONFIG_DATA.param2,
                               m_rxdata_union.CONFIG_DATA.param3,
                               m_rxdata_union.CONFIG_DATA.param4,
                               m_rxdata_union.CONFIG_DATA.param5,
                               m_rxdata_union.CONFIG_DATA.param6);
        break;
    default:
        qDebug() << "Error: Unkown cmd_id";
        break;
    }
}




