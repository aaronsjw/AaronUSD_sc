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

#ifndef SETTINGSWINDOW_H
#define SETTINGSWINDOW_H

#include <QDialog>
#include <QSerialPort>

QT_BEGIN_NAMESPACE

namespace Ui {
class SettingsWindow;
}

class QIntValidator;    // 验证

QT_END_NAMESPACE

class SettingsWindow : public QDialog
{
    Q_OBJECT

public:
    struct UltraSettings
    {
        uint16_t        pid;            // 已不用（保留字段，避免改动面过大）
        uint16_t        vid;            // 同上
        QString         name;
        // Cinch 设备是两条串口：指令端（CH340）+ 接收端（STM32 CDC）
        QString         cmdPort;        // 例 "COM13"
        QString         dataPort;       // 例 "COM12"
        uint8_t         extVoltage;
        unsigned int    pulseWidth;
        unsigned int    pulseCnt;
        unsigned int    pulseFreq;
        double          sampleFreq;      // 等效采样率 MHz：25 / 12.5 / 6.25
        unsigned int    samplePts;
        double          delayUs;
        unsigned int    transducerType;
        unsigned int    filter;
        unsigned int    damp;
        double          dB;
        unsigned int    prz;
        unsigned int    envelope;
        unsigned int    detector;
        unsigned int    refreshRate;
    };

    struct SerialSettings
    {
        QString         portName;
        unsigned int    baudRate;
        uint32_t        xSpeed;     // FIXME: 以前串口MoveSettings中设为uint32_t，先按串口来
        uint32_t        ySpeed;
        uint32_t        zSpeed;
        float           xStep;
        float           yStep;
        float           zStep;
        float           xStart;
        float           xEnd;
        float           yStart;
        float           yEnd;
        float           zStart;
        float           zEnd;
        bool            xSpeed_flag =false; // 是否已设置下位机
        bool            ySpeed_flag =false;
        bool            zSpeed_flag =false;
        bool            xStep_flag  =false;
        bool            yStep_flag  =false;
        bool            zStep_flag  =false;
        bool            xStart_flag =false;
        bool            xEnd_flag   =false;
        bool            yStart_flag =false;
        bool            yEnd_flag   =false;
        bool            zStart_flag =false;
        bool            zEnd_flag   =false;
    };

public:
    explicit SettingsWindow(QWidget *parent = nullptr);
    ~SettingsWindow();

    UltraSettings   getUltraSettings() const;  // getter
    SerialSettings  getSerialSettings();

private slots:
    void showDeviceInfo(int idx);
    void apply();
    void refresh();

private:
    void fillDeviceParameters();
    void fillPortsInfo();
    void loadSettings();
    void updateSettings();

private:
    void _fillPorts();          // 枚举串口，填入 deviceComboBox
    int fillDevicesInfo();      // 返回找到的串口数（名字沿用，内部改成串口）


public:
    Ui::SettingsWindow  *m_ui = nullptr;     // 对于一个对话框，要有ui、参数结构体、验证器
    QIntValidator       *m_intValidator = nullptr;
    UltraSettings       m_currentUltraSettings;
    SerialSettings      m_currentSerialSettings;
};

#endif // SETTINGSWINDOW_H
