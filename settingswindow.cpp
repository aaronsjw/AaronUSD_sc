/****************************************************************************
**
** Copyright (C) 2012 Denis Shienkov <denis.shienkov@gmail.com>
** Copyright (C) 2012 Laszlo Papp <lpapp@kde.org>
** Contact: https://www.qt.io/licensing/
**
** This file is part of the QtSerialPort module of the Qt Toolkit.
**
** $QT_BEGIN_LICENSE:BSD$
** Commercial License Usage
** Licensees holding valid commercial Qt licenses may use this file in
** accordance with the commercial license agreement provided with the
** Software or, alternatively, in accordance with the terms contained in
** a written agreement between you and The Qt Company. For licensing terms
** and conditions see https://www.qt.io/terms-conditions. For further
** information use the contact form at https://www.qt.io/contact-us.
**
** BSD License Usage
** Alternatively, you may use this file under the terms of the BSD license
** as follows:
**
** "Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are
** met:
**   * Redistributions of source code must retain the above copyright
**     notice, this list of conditions and the following disclaimer.
**   * Redistributions in binary form must reproduce the above copyright
**     notice, this list of conditions and the following disclaimer in
**     the documentation and/or other materials provided with the
**     distribution.
**   * Neither the name of The Qt Company Ltd nor the names of its
**     contributors may be used to endorse or promote products derived
**     from this software without specific prior written permission.
**
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
** "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
** LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
** A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
** OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
** DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
** THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
** (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
** OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."
**
** $QT_END_LICENSE$
**
****************************************************************************/

#include "settingswindow.h"
#include "ui_settingswindow.h"
#include "cinchdevice.h"


#include <QIntValidator>
#include <QLineEdit>
#include <QSerialPortInfo>
#include <QDebug>
#include <QSettings>
#include <QTextCodec>
#include <QDir>//qsetting


static const char blankString[] = QT_TRANSLATE_NOOP("SettingsWindow", "N/A");

SettingsWindow::SettingsWindow(QWidget *parent) :
    QDialog(parent),
    m_ui(new Ui::SettingsWindow),
    m_intValidator(new QIntValidator(0, 4000000, this))
{
    m_ui->setupUi(this);
    this->setModal(true);
    this->setWindowTitle(QStringLiteral("配置设备参数"));

    m_ui->sampleFreqBox->setInsertPolicy(QComboBox::NoInsert);

    connect(m_ui->applyButton, &QPushButton::clicked, this, &SettingsWindow::apply);
    connect(m_ui->refreshButton, &QPushButton::clicked, this, &SettingsWindow::refresh);
    connect(m_ui->deviceComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &SettingsWindow::showDeviceInfo);

    // TODO: 注册热插拔，或者qt轮询监控usb设备

    //fillDeviceParameters();     // 右侧

    loadSettings();
    fillDevicesInfo();
    updateSettings();
}

SettingsWindow::~SettingsWindow()
{
    delete m_ui;
}

SettingsWindow::UltraSettings SettingsWindow::getUltraSettings() const
{
    return m_currentUltraSettings;
}

SettingsWindow::SerialSettings SettingsWindow::getSerialSettings()
{
    return m_currentSerialSettings;
}

// 显示选中串口的信息（原来显示 USB 的 VID/PID/Bus/Address）
void SettingsWindow::showDeviceInfo(int idx)
{
    if (idx == -1)
    {
        m_ui->nameLabel->setText(tr("Port: "));
        m_ui->vidLabel->setText(tr("Desc: "));
        m_ui->pidLabel->setText(tr("Mfr: "));
        m_ui->busLabel->setText(tr("Role: "));
        m_ui->portLabel->setText(tr("VID: "));
        m_ui->totalLabel->setText(tr("Total: "));
        return;
    }

    const QStringList list = m_ui->deviceComboBox->itemData(idx).toStringList();
    m_ui->nameLabel->setText(tr("Port: %1").arg(list.count() > 0 ? list.at(0) : tr(blankString)));
    m_ui->vidLabel->setText(tr("Desc: %1").arg(list.count() > 1 ? list.at(1) : tr(blankString)));
    m_ui->pidLabel->setText(tr("Mfr: %1").arg(list.count() > 2 ? list.at(2) : tr(blankString)));
    m_ui->busLabel->setText(tr("Role: %1").arg(list.count() > 3 ? list.at(3) : tr(blankString)));
    m_ui->portLabel->setText(tr("VID/PID: %1/%2")
                                 .arg(list.count() > 4 ? list.at(4) : tr(blankString),
                                      list.count() > 5 ? list.at(5) : tr(blankString)));
    m_ui->totalLabel->setText(tr("Total: %1").arg(m_ui->deviceComboBox->count()));
}

void SettingsWindow::apply()
{
    hide();
}

void SettingsWindow::refresh()
{
    loadSettings();
    fillDevicesInfo();
    updateSettings();
}

// 枚举串口：Cinch 设备是两条串口，一条指令端一条接收端，
// 按 USB VID/PID 自动判角色（CH340=指令端，STM32 CDC=接收端）。
int SettingsWindow::fillDevicesInfo()
{
    QString cmd, dat;
    CinchDevice::detectPorts(&cmd, &dat);

    m_ui->deviceComboBox->blockSignals(true);
    m_ui->deviceComboBox->clear();

    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &pi : ports)
    {
        QString role;
        if (!cmd.isEmpty() && pi.portName() == cmd)      role = QStringLiteral("[指令端]");
        else if (!dat.isEmpty() && pi.portName() == dat) role = QStringLiteral("[接收端]");

        QStringList list;
        list << pi.portName()
             << pi.description()
             << pi.manufacturer()
             << role
             << (pi.hasVendorIdentifier()
                     ? QStringLiteral("%1").arg(pi.vendorIdentifier(), 4, 16, QLatin1Char('0')).toUpper()
                     : QString())
             << (pi.hasProductIdentifier()
                     ? QStringLiteral("%1").arg(pi.productIdentifier(), 4, 16, QLatin1Char('0')).toUpper()
                     : QString());

        m_ui->deviceComboBox->addItem(
            QStringLiteral("%1  %2  %3").arg(pi.portName(), pi.description(), role).trimmed(),
            list);
    }
    m_ui->deviceComboBox->blockSignals(false);

    if (m_ui->deviceComboBox->count() > 0)
        showDeviceInfo(0);

    return ports.size();
}

// 右侧串口设备参数列表，与usb设备无关
void SettingsWindow::fillDeviceParameters()
{
    // 采样频率
    m_ui->sampleFreqBox->addItem(QStringLiteral("250MHz"), QSerialPort::Baud9600);
    m_ui->sampleFreqBox->addItem(QStringLiteral("125MHz"), QSerialPort::Baud19200);
    m_ui->sampleFreqBox->addItem(QStringLiteral("15MHz"), QSerialPort::Baud38400);
    m_ui->sampleFreqBox->addItem(QStringLiteral("976KHz"), QSerialPort::Baud115200);


    m_ui->dataBitsBox->addItem(QStringLiteral("5"), QSerialPort::Data5);
    m_ui->dataBitsBox->addItem(QStringLiteral("6"), QSerialPort::Data6);
    m_ui->dataBitsBox->addItem(QStringLiteral("7"), QSerialPort::Data7);
    m_ui->dataBitsBox->addItem(QStringLiteral("8"), QSerialPort::Data8);
    m_ui->dataBitsBox->setCurrentIndex(3);

    m_ui->parityBox->addItem(tr("None"), QSerialPort::NoParity);
    m_ui->parityBox->addItem(tr("Even"), QSerialPort::EvenParity);
    m_ui->parityBox->addItem(tr("Odd"), QSerialPort::OddParity);
    m_ui->parityBox->addItem(tr("Mark"), QSerialPort::MarkParity);
    m_ui->parityBox->addItem(tr("Space"), QSerialPort::SpaceParity);

    m_ui->stopBitsBox->addItem(QStringLiteral("1"), QSerialPort::OneStop);
#ifdef Q_OS_WIN
    m_ui->stopBitsBox->addItem(tr("1.5"), QSerialPort::OneAndHalfStop);
#endif
    m_ui->stopBitsBox->addItem(QStringLiteral("2"), QSerialPort::TwoStop);

    m_ui->flowControlBox->addItem(tr("None"), QSerialPort::NoFlowControl);
    m_ui->flowControlBox->addItem(tr("RTS/CTS"), QSerialPort::HardwareControl);
    m_ui->flowControlBox->addItem(tr("XON/XOFF"), QSerialPort::SoftwareControl);
}

void SettingsWindow::loadSettings()
{
    QSettings *settings = new QSettings(QCoreApplication::applicationDirPath()+"/config/settings.ini", QSettings::IniFormat);
//    QSettings *settings = new QSettings("E:/MyCode/QtCode/Aaron_BAK/AaronUSD_ai/settings.ini", QSettings::IniFormat); // FIXME: 应该放在哪里
    if(settings == nullptr)
    {
        qDebug()<< "No settings file.";
    }

    settings->setIniCodec(QTextCodec::codecForName("UTF8"));

    // 读 ini：键不存在 → 用 def；键存在但为空（KEY=）→ 也用 def
    auto sval = [settings](const char* key, const QString& def) {
        const QString s = settings->value(key, def).toString();
        return s.isEmpty() ? def : s;
    };

#if 0
    //作者信息
    qDebug() << "Current dir: " << QCoreApplication::applicationDirPath()+"/settings.ini";
    settings->beginGroup("MAIN");
    QString Company = settings->value("Company", "").toString();
    QString Author = settings->value("Author", "").toString();
    double VERSION = settings->value("VERSION", -1).toDouble();
    qDebug() << "Company=" << Company;
    qDebug() << "Author=" << Author;
    qDebug() << "VERSION=" << VERSION;
    settings->endGroup();
#endif

#if 0       // bug #18
    //超声设置
    settings->beginGroup("ULTRASONIC");
    this->m_currentUltraSettings.vid             = settings->value("USB_VENDOR_ID", -1).toString().toUInt(nullptr, 16);
    this->m_currentUltraSettings.pid             = settings->value("USB_PRODUCT_ID", -1).toString().toUInt(nullptr, 16);
    this->m_currentUltraSettings.extVoltage      = settings->value("EXCITATIONVOLTAGE", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.pulseWidth      = settings->value("PULSEWIDTH", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.pulseCnt        = settings->value("PULSECNT", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.pulseFreq       = settings->value("PULSEFREQ", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.sampleFreq      = settings->value("SAMPLEFREQ", -1).toString().toDouble();
    this->m_currentUltraSettings.samplePts       = settings->value("SAMPLEPTS", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.delayUs         = settings->value("DELAYUS", -1).toString().toDouble();
    this->m_currentUltraSettings.transducerType  = settings->value("TRANSDUCERTYPE", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.filter          = settings->value("FILTER", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.damp            = settings->value("DAMP", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.dB              = settings->value("DB", -1).toString().toDouble();
    this->m_currentUltraSettings.prz             = settings->value("PRZ", -1).toString().toUInt(nullptr, 10);
    this->m_currentUltraSettings.envelope        = settings->value("ENVELOPE", -1).toString().toUInt(nullptr, 16);
    this->m_currentUltraSettings.detector        = settings->value("DETECTOR", -1).toString().toUInt(nullptr, 16);
    this->m_currentUltraSettings.refreshRate     = settings->value("REFRESHRATE", -1).toString().toUInt(nullptr, 10);
    settings->endGroup();
#else
    //超声设置
    settings->beginGroup("ULTRASONIC");
    // 兜底值与 release/config/settings.ini 保持一致；修改时两处同步
    this->m_currentUltraSettings.vid             = sval("USB_VENDOR_ID", "1A86").toUInt(nullptr, 16);
    this->m_currentUltraSettings.pid             = sval("USB_PRODUCT_ID", "7523").toUInt(nullptr, 16);
    this->m_currentUltraSettings.extVoltage      = sval("EXCITATIONVOLTAGE", "100").toUInt(nullptr, 10);
    this->m_currentUltraSettings.pulseWidth      = sval("PULSEWIDTH", "200").toUInt(nullptr, 10);
    this->m_currentUltraSettings.pulseCnt        = sval("PULSECNT", "1").toUInt(nullptr, 10);
    this->m_currentUltraSettings.pulseFreq       = sval("PULSEFREQ", "2000").toUInt(nullptr, 10);
    this->m_currentUltraSettings.sampleFreq      = sval("SAMPLEFREQ", "25").toDouble();
    this->m_currentUltraSettings.samplePts       = sval("SAMPLEPTS", "2048").toUInt(nullptr, 10);
    this->m_currentUltraSettings.delayUs         = sval("DELAYUS", "12").toDouble();
    this->m_currentUltraSettings.transducerType  = sval("TRANSDUCERTYPE", "0").toUInt(nullptr, 10);
    this->m_currentUltraSettings.filter          = sval("FILTER", "0").toUInt(nullptr, 16);
    this->m_currentUltraSettings.damp            = sval("DAMP", "500").toUInt(nullptr, 10);
    this->m_currentUltraSettings.dB              = sval("DB", "14.0").toDouble();
    this->m_currentUltraSettings.prz             = sval("PRZ", "400").toUInt(nullptr, 10);
    this->m_currentUltraSettings.envelope        = sval("ENVELOPE", "0x00").toUInt(nullptr, 16);
    this->m_currentUltraSettings.detector        = sval("DETECTOR", "0x31").toUInt(nullptr, 16);
    this->m_currentUltraSettings.refreshRate     = sval("REFRESHRATE", "10").toUInt(nullptr, 10);
    // Cinch 设备的两个串口；留空则运行时按 VID/PID 自动识别
    this->m_currentUltraSettings.cmdPort         = sval("CMDPORT", "");
    this->m_currentUltraSettings.dataPort        = sval("DATAPORT", "");
    settings->endGroup();
#endif

    // 运动串口设置
    settings->beginGroup("SERIAL");
    this->m_currentSerialSettings.portName  = sval("PORTNAME", "USB-SERIAL CH340");
    this->m_currentSerialSettings.baudRate  = sval("BAUDRATE", "115200").toUInt(nullptr, 10);
    this->m_currentSerialSettings.xSpeed    = sval("XSPEED", "5").toUInt(nullptr, 10);
    this->m_currentSerialSettings.ySpeed    = sval("YSPEED", "5").toUInt(nullptr, 10);
    this->m_currentSerialSettings.zSpeed    = sval("ZSPEED", "0").toUInt(nullptr, 10);
    this->m_currentSerialSettings.xStep     = sval("XSTEP", "0.2").toFloat();
    this->m_currentSerialSettings.yStep     = sval("YSTEP", "0.2").toFloat();
    this->m_currentSerialSettings.zStep     = sval("ZSTEP", "0.0").toFloat();
    this->m_currentSerialSettings.xStart    = sval("XSTART", "0.0").toFloat();
    this->m_currentSerialSettings.xEnd      = sval("XEND", "0.0").toFloat();
    this->m_currentSerialSettings.yStart    = sval("YSTART", "0.0").toFloat();
    this->m_currentSerialSettings.yEnd      = sval("YEND", "0.0").toFloat();
    this->m_currentSerialSettings.zStart    = sval("ZSTART", "0.0").toFloat();
    this->m_currentSerialSettings.zEnd      = sval("ZEND", "0.0").toFloat();
    settings->endGroup();

    delete settings;
}

// 根据当前选择，更新成员变量m_currentUltraSettings
void SettingsWindow::updateSettings()
{
    // 端口角色由 VID/PID 自动判定；识别不到就用用户选中的那一项当指令端
    QString cmd, dat;
    CinchDevice::detectPorts(&cmd, &dat);

    const int idx = m_ui->deviceComboBox->currentIndex();
    if (idx >= 0)
    {
        const QStringList l = m_ui->deviceComboBox->itemData(idx).toStringList();
        const QString p = l.value(0);
        if (cmd.isEmpty() && !p.isEmpty())
            cmd = p;
        if (dat.isEmpty() && !p.isEmpty() && p != cmd)
            dat = p;
    }

    m_currentUltraSettings.cmdPort  = cmd;
    m_currentUltraSettings.dataPort = dat;
    m_currentUltraSettings.name = QStringLiteral("%1 / %2")
                                      .arg(cmd.isEmpty() ? QStringLiteral("-") : cmd,
                                           dat.isEmpty() ? QStringLiteral("-") : dat);

#if 0
    // 以下是串口
    m_currentSettings.baudRate = static_cast<QSerialPort::BaudRate>(
                m_ui->sampleFreqBox->itemData(m_ui->sampleFreqBox->currentIndex()).toInt());

    m_currentSettings.stringBaudRate = QString::number(m_currentSettings.baudRate);

    m_currentSettings.dataBits = static_cast<QSerialPort::DataBits>(
                m_ui->dataBitsBox->itemData(m_ui->dataBitsBox->currentIndex()).toInt());
    m_currentSettings.stringDataBits = m_ui->dataBitsBox->currentText();

    m_currentSettings.parity = static_cast<QSerialPort::Parity>(
                m_ui->parityBox->itemData(m_ui->parityBox->currentIndex()).toInt());
    m_currentSettings.stringParity = m_ui->parityBox->currentText();

    m_currentSettings.stopBits = static_cast<QSerialPort::StopBits>(
                m_ui->stopBitsBox->itemData(m_ui->stopBitsBox->currentIndex()).toInt());
    m_currentSettings.stringStopBits = m_ui->stopBitsBox->currentText();

    m_currentSettings.flowControl = static_cast<QSerialPort::FlowControl>(
                m_ui->flowControlBox->itemData(m_ui->flowControlBox->currentIndex()).toInt());
    m_currentSettings.stringFlowControl = m_ui->flowControlBox->currentText();

    m_currentSettings.localEchoEnabled = m_ui->localEchoCheckBox->isChecked();
#endif
}

