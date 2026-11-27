#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "doubleslider.h"
#include "helpwindow.h"
#include "qvtkwidget.h"
#include "settingswindow.h"
#include "cinchdevice.h"        // 采集层：Cinch 双串口（替代原 AaronUSB/UltraSonic）
#include "wavegate.h"
#include "SerialWorker.h"       // 串口线程
#include "UltraController.h"
#include "scan3dwidget.h"
#include "scanShowWidget.h"
#include "largecurvature.h"     // 大曲率模块
#include "audiocapture.h"
#include "specimenDialog.h"     // 工件信息窗口
#include "porositywizard.h"     // 孔隙率评估向导
#include "aichat.h"             // AiChat聊天

#include <iostream>
#include <QtAlgorithms>
#include <QtCore/qmath.h>
#include <QSerialPortInfo>
#include <QSerialPort>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabBar>
#include <QScreen>
#include <QSignalBlocker>
#include <QScroller>
#include <QGuiApplication>
#include <stdint.h>
#include <cstring>              // memcpy
#include <chrono>
#include <algorithm>
#include <QSettings>
#include <QtConcurrent>

#if 1
#include <QBrush>
#include <QColor>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QTextCursor>
#endif

#if 1//HDF5
#include <H5Cpp.h>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>
#include <string>
#include <vector>
#endif


#if 1//测试pdf
#include <QtPrintSupport/QPrinter>
#include <QtPrintSupport/QtPrintSupport>
#include <QDesktopServices>
#endif


static const char blankString[] = QT_TRANSLATE_NOOP("MainWindow", "N/A");

// 小屏适配：压缩页面内所有布局的边距/间距，让控件排布更紧凑
static void compressLayoutTree(QLayout *layout)
{
    if (!layout)
        return;

    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(4);

    for (int i = 0; i < layout->count(); ++i)
    {
        if (QLayoutItem *item = layout->itemAt(i))
            compressLayoutTree(item->layout());
    }
}

// 小屏适配：只含定宽控件的水平行（如"设起点/设终点/回起点/回终点"），
// 在行尾补一个弹性空白，避免剩余宽度被均摊成控件之间的大间隙
static void leftAlignFixedRows(QLayout *layout)
{
    if (!layout)
        return;

    if (QHBoxLayout *h = qobject_cast<QHBoxLayout *>(layout))
    {
        bool allFixed = h->count() > 1;
        bool hasSpacer = false;
        for (int i = 0; i < h->count() && allFixed; ++i)
        {
            QLayoutItem *item = h->itemAt(i);
            if (!item || item->spacerItem())
            {
                hasSpacer = hasSpacer || (item && item->spacerItem());
                allFixed = false;
                continue;
            }
            if (item->layout() || !item->widget())
            {
                allFixed = false;
                continue;
            }
            QWidget *w = item->widget();
            const bool fixedW = w->sizePolicy().horizontalPolicy() == QSizePolicy::Fixed
                             || w->minimumWidth() == w->maximumWidth();
            if (!fixedW)
                allFixed = false;
        }
        if (allFixed && !hasSpacer)
            h->addStretch(1);
    }

    for (int i = 0; i < layout->count(); ++i)
    {
        if (QLayoutItem *item = layout->itemAt(i))
            leftAlignFixedRows(item->layout());
    }
}

// 小屏适配：把 QTabWidget 的每个页面包进无边框 QScrollArea，
// 使页面的最小尺寸不再传播给主窗口，超出时改为滚动而不是裁切。
// 同时为触摸屏启用手指拖动滚动。返回各页面测得的最大最小宽度。
static int wrapTabPagesInScrollAreas(QTabWidget *tabs)
{
    if (!tabs)
        return 0;

    QSignalBlocker blocker(tabs);           // 重排期间不要触发 currentChanged
    const int current = tabs->currentIndex();
    int maxPageMinWidth = 0;

    // 倒序遍历，逐个按原索引重新插入，保证选项卡顺序/索引不变
    for (int i = tabs->count() - 1; i >= 0; --i)
    {
        QWidget *page = tabs->widget(i);
        if (!page || qobject_cast<QScrollArea *>(page))
            continue;

        const QString title = tabs->tabText(i);
        const QIcon   icon  = tabs->tabIcon(i);
        const QString tip   = tabs->tabToolTip(i);
        const bool    on    = tabs->isTabEnabled(i);

        compressLayoutTree(page->layout());     // 先压缩再测量，得到真实最小宽度

        const QSize pageMin = page->minimumSizeHint();
        if (pageMin.isValid())
            maxPageMinWidth = qMax(maxPageMinWidth, pageMin.width());

        tabs->removeTab(i);                 // 注意：removeTab 不会删除页面

        QScrollArea *scroll = new QScrollArea(tabs);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->setWidget(page);            // reparent，页面所有权转给滚动区
        page->setAutoFillBackground(true);  // 保持选项卡页背景色
        leftAlignFixedRows(page->layout()); // 定宽按钮行左对齐，避免中间大空隙

        if (pageMin.isValid())
            page->setMinimumSize(pageMin);

        QScroller::grabGesture(scroll->viewport(), QScroller::TouchGesture);

        tabs->insertTab(i, scroll, title);
        tabs->setTabIcon(i, icon);
        tabs->setTabToolTip(i, tip);
        tabs->setTabEnabled(i, on);
    }

    tabs->setCurrentIndex(current);
    return maxPageMinWidth;
}


MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      ui(new Ui::MainWindow),
      m_helpWindow(new HelpWindow),
      m_settingsWindow(new SettingsWindow),
      m_scan3dWidget(new Scan3DWidget),
      //    m_scanShowWidget(new ScanShowWidget(parent)),
      m_scanShowWidget(new ScanShowWidget(this)),     // bug #14
      m_serial(new QSerialPort(this)),
      m_vtkWidget(new QVtkwidget(this)),
      m_largeCurvature(new LargeCurvature),
      line_colors{
          QColor (0, 255, 0),
          QColor ("#fb4934"),
          QColor ("#b8bb26"),
          QColor ("#fabd2f"),
          QColor ("#83a598"),
          QColor ("#d3869b"),
          QColor ("#8ec07c"),
          QColor ("#fe8019"),
          QColor ("#cc241d"),
          QColor ("#98971a"),
          QColor ("#d79921"),
          QColor ("#458588"),
          QColor ("#b16286"),
          QColor ("#689d6a"),
          QColor ("#d65d0e"),
          },
      gui_colors {
          /* Monochromatic for axes and ui */
          QColor (48,  47,  47,  255), /**<  0: qdark ui dark/background color */
          QColor (80,  80,  80,  255), /**<  1: qdark ui medium/grid color */
          QColor (170, 170, 170, 255), /**<  2: qdark ui light/text color */
          QColor (48,  47,  47,  200)  /**<  3: qdark ui dark/background color w/transparency */
          }
{
    ui->setupUi(this);

    createUI();
    setupPlot();
    setupVtkWidget();

    this->_setupAudioCapture();     // 初始化语音识别模块
    this->_setupSpeciments();
    this->_setupPorosity();         // 初始化孔隙率材料库
    this->_setupAiService();        // 初始化AI模块，ONNX模块
    this->_setupAiChat();           // 初始化AiChat

    // 绘制节拍改由「帧到达」驱动（见 newSamplePointsSlot 尾部的节流逻辑），
    // 这里不再启动定时器：定时器和 queued 信号事件抢同一个主线程队列，
    // 实测会把显示压到 1.6fps（详见 mainwindow.h 的说明）。
    m_renderTimer = new QTimer(this);
    m_renderTimer->setInterval(m_renderIntervalMs);
    connect(m_renderTimer, &QTimer::timeout, this, &MainWindow::onRenderTick);
    // m_renderTimer->start();
}

MainWindow::~MainWindow()
{
    if(isPlotting)
    {
        this->on_actionStop_triggered();
        this->on_actionClose_triggered();
    }

    if(m_controller != nullptr)
        this->on_actionClose_triggered();

    if(m_serialConnected)
        this->on_pushBtn_serialConnect_clicked(true);   // FIXME: 断开有所谓吗？

    this->_stopManyRecording();         // 确保停止记录

    delete m_helpWindow;
    delete m_settingsWindow;
    delete m_scan3dWidget;
    //    delete m_scanShowWidget;
    delete m_serial;
    delete m_vtkWidget;
    delete m_largeCurvature;


    delete ui;
}


//************** 界面模块
#pragma region 界面模块 {

void MainWindow::closeEvent(QCloseEvent *event)
{
    if(m_aiTimer)
    {
        m_aiTimer->stop();  // 关推理1s计时器
    }

    if (m_audioCapture)
    {
        // 1. 断开所有与 m_audioCapture 相关的信号连接，防止停止时触发槽函数
        disconnect(m_audioCapture, nullptr, this, nullptr);

        // 彻底停止音频设备并释放资源（避免异常退出）
        delete m_audioCapture;
        m_audioCapture = nullptr;
    }
    event->accept();
}

void MainWindow::setAppSize(int wMargin, int hMargin)
{
    int number = QApplication::desktop()->screenNumber(this);
    if(number<0)
        number = 0;
    QRect deskRect = QGuiApplication::screens().at(number)->geometry();

    // 标题栏高度
    int     titleBarH = style()->pixelMetric(QStyle::PM_TitleBarHeight);
    int statusBarH = this->statusBar()->rect().height();
    qDebug() << "状态栏： " << statusBarH;
    setGeometry(wMargin, titleBarH+hMargin,
                deskRect.width()-wMargin*2,
                deskRect.height()-titleBarH-statusBarH-hMargin*2);
    setFixedSize(deskRect.width()-wMargin*2,
                 deskRect.height()-titleBarH-statusBarH-hMargin*2);
}

void MainWindow::createUI()
{
    // ---- 小屏自适应：屏幕高度低于设计高度(904)时启用紧凑模式 ----
    // 高分辨率电脑上不进入此分支，界面保持原样。
    QScreen *scr = QGuiApplication::primaryScreen();
    const QSize avail = scr ? scr->availableGeometry().size() : QSize();
    const bool compact = qEnvironmentVariableIsSet("AARON_COMPACT_UI")
                      || (scr && avail.height() < 904);

    if (compact)
    {
        const int pageW  = wrapTabPagesInScrollAreas(ui->tabWiget_Control);
        int stripW = ui->tabWiget_Control->tabBar()->sizeHint().width();
        if (stripW <= 0 || stripW > 200)        // 测量异常时退回经验值
            stripW = 40;

        const int sbW = ui->tabWiget_Control->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
        const int maxW = scr ? qMin(avail.width() / 2, 480) : 480;
        const int minW = qMin(300, maxW);
        const int panelW = qBound(minW, pageW + stripW + sbW + 4, maxW);

        ui->tabWiget_Control->setMaximumWidth(panelW);
        ui->tabWiget_Control->setMinimumWidth(panelW);

        qDebug() << "compact UI:" << avail << "pageW=" << pageW
                 << "stripW=" << stripW << "sbW=" << sbW << "panelW=" << panelW;
    }
    // ------------------------------------------------------------

    ui->statusBar->showMessage(QStringLiteral("超声3D检测与智能评估系统"));

    // 工具栏
    ui->actionStart->setEnabled(false);
    ui->actionResume->setEnabled(false);
    ui->actionPause->setEnabled(false);
    ui->actionStop->setEnabled(false);

    //**********************************
    // "Sample"选项卡
    // 采样频率：Cinch 的 FPGA 时钟只有 50/100/200 MHz 三档，
    // 波形数据是 ÷8 抽取后的等效采样率，所以界面直接显示等效值。
    ui->comboFreq->blockSignals(true);
    ui->comboFreq->addItem("25MHz");        // FPGA 200M ÷ 8
    ui->comboFreq->addItem("12.5MHz");      // FPGA 100M ÷ 8
    ui->comboFreq->addItem("6.25MHz");      // FPGA  50M ÷ 8
    ui->comboFreq->setCurrentIndex(-1);
    ui->comboFreq->blockSignals(false);

    // 采样点：设备侧是「数据长度码 × 1024」，码 1~16
    ui->comboBoxSamplePts->blockSignals(true);
    ui->comboBoxSamplePts->addItem("1024");
    ui->comboBoxSamplePts->addItem("2048");
    ui->comboBoxSamplePts->addItem("3072");
    ui->comboBoxSamplePts->addItem("4096");
    ui->comboBoxSamplePts->addItem("7168");
    ui->comboBoxSamplePts->setCurrentIndex(-1);
    ui->comboBoxSamplePts->blockSignals(false);

    // 阻尼
    ui->comboDamp->blockSignals(true);
    ui->comboDamp->addItem(QStringLiteral("500Ω"));
    ui->comboDamp->addItem(QStringLiteral("150Ω"));
    ui->comboDamp->addItem(QStringLiteral("75Ω"));
    ui->comboDamp->addItem(QStringLiteral("50Ω"));
    ui->comboDamp->setCurrentIndex(-1);
    ui->comboDamp->blockSignals(false);

    // 包络
    ui->comboEnvelope->blockSignals(true);
    ui->comboEnvelope->addItem(QStringLiteral("关闭"));
    ui->comboEnvelope->addItem(QStringLiteral("开启"));
    ui->comboEnvelope->setCurrentIndex(-1);
    ui->comboEnvelope->blockSignals(false);

    // 激励电压
    ui->spinBoxExtVoltage->setValue(0);

    // 延迟
    ui->doubleSpinBoxDelay->setValue(0);

    // 探头类型
    ui->comboTransducerType->blockSignals(true);
    ui->comboTransducerType->addItem(QStringLiteral("单晶探头"));
    ui->comboTransducerType->addItem(QStringLiteral("双晶探头"));
    ui->comboTransducerType->addItem(QStringLiteral("收发探头"));
    ui->comboTransducerType->setCurrentIndex(-1);
    ui->comboTransducerType->blockSignals(false);

    // 滤波
    ui->comboFilter->blockSignals(true);
    ui->comboFilter->addItem(QStringLiteral("全通"));
    ui->comboFilter->addItem(QStringLiteral("滤波"));
    ui->comboFilter->blockSignals(false);

    // 检波方式
    ui->comboDetector->blockSignals(true);
    ui->comboDetector->addItem(QStringLiteral("全波"));
    ui->comboDetector->addItem(QStringLiteral("负波"));
    ui->comboDetector->addItem(QStringLiteral("正波"));
    ui->comboDetector->addItem(QStringLiteral("检波"));
    ui->comboDetector->setCurrentIndex(-1);
    ui->comboDetector->blockSignals(false);

    // “超声”选项卡******************************************************
    ui->checkBox_Twave->setChecked(false);  // 全波闸门
    // FIXME: 补充另外几个闸门状态

    //**********************************
    // "3D"选项卡


    // "运动"选项卡******************************************************
    // 串口名称
    _fillPortsInfo(ui->comboBox_serialPort);

    // 波特率
    ui->comboBox_serialBaud->blockSignals(true);
    ui->comboBox_serialBaud->addItem(QStringLiteral("9600"), QSerialPort::Baud9600);
    ui->comboBox_serialBaud->addItem(QStringLiteral("19200"), QSerialPort::Baud19200);
    ui->comboBox_serialBaud->addItem(QStringLiteral("38400"), QSerialPort::Baud38400);
    ui->comboBox_serialBaud->addItem(QStringLiteral("115200"), QSerialPort::Baud115200);
    ui->comboBox_serialBaud->setCurrentText(QStringLiteral("115200"));
    ui->comboBox_serialBaud->blockSignals(false);

    // 扫查速度
    ui->lineEdit_xRel->setPlaceholderText("xRel");
    ui->lineEdit_yRel->setPlaceholderText("yRel");
    ui->lineEdit_zRel->setPlaceholderText("zRel");
    ui->lineEdit_xAbs->setPlaceholderText("xAbs");
    ui->lineEdit_yAbs->setPlaceholderText("yAbs");
    ui->lineEdit_zAbs->setPlaceholderText("zAbs");

    QDoubleValidator* intval = new QDoubleValidator(-999.0,999.0,2,this);
    intval->setNotation(QDoubleValidator::StandardNotation);
    ui->lineEdit_xRel->setValidator(intval);
    ui->lineEdit_yRel->setValidator(intval);
    ui->lineEdit_zRel->setValidator(intval);
    ui->lineEdit_xAbs->setValidator(intval);
    ui->lineEdit_yAbs->setValidator(intval);
    ui->lineEdit_zAbs->setValidator(intval);

    // 是否显示扫查过程
    connect(m_scan3dWidget, &Scan3DWidget::signal_hidden, this, [=](){ui->checkBox_scanShow->setCheckState(Qt::Unchecked);});
    connect(m_scanShowWidget, &ScanShowWidget::signal_hidden, this,
            [=](){ ui->checkBox_vtkScanShow->setCheckState(Qt::Unchecked); });


    // 总tabwidget******************************************************
    // 设置当前Tab
    ui->tabWiget_Control->setCurrentIndex(0);

    // 使能
    _enableUltrasonicUI(false);
    _enableSerialUI(false);
    _enableVtkUI(false);

    this->_setRecordingTimer();
}

void MainWindow::setupPlot()
{
    ui->plot->clearItems();

    // background
    ui->plot->setBackground (gui_colors[0]);

    // higher performance
    ui->plot->setNotAntialiasedElements (QCP::aeAll);
    QFont font;
    font.setStyleStrategy (QFont::NoAntialias);
    ui->plot->xAxis->setTickLabelFont(font);
    ui->plot->yAxis->setTickLabelFont(font);
    ui->plot->legend->setFont (font);

    // chA波形
    ui->plot->addGraph();
    QPen redDotPen;
    redDotPen.setColor(line_colors[0]);
    redDotPen.setWidthF(1);
    ui->plot->graph(0)->setPen(redDotPen);
    ui->plot->graph(0)->setName("ChA");

    // chB波形
    ui->plot->addGraph();
    QPen greenDotPen;
    greenDotPen.setColor(line_colors[1]);
    greenDotPen.setWidthF(1);
    ui->plot->graph(1)->setPen(greenDotPen);
    ui->plot->graph(1)->setName("ChB");

    // xAxis
    ui->plot->xAxis->grid()->setPen (QPen(gui_colors[2], 1, Qt::DotLine));
    ui->plot->xAxis->grid()->setSubGridPen (QPen(gui_colors[1], 1, Qt::DotLine));
    ui->plot->xAxis->grid()->setSubGridVisible (true);
    ui->plot->xAxis->setBasePen (QPen (gui_colors[2]));
    ui->plot->xAxis->setTickPen (QPen (gui_colors[2]));
    ui->plot->xAxis->setSubTickPen (QPen (gui_colors[2]));
    ui->plot->xAxis->setTickLabelColor (gui_colors[2]);
    ui->plot->xAxis->setTickLabelFont (font);
    ui->plot->xAxis->setLabelFont(font);
    ui->plot->xAxis->setLabelColor(gui_colors[2]);
    ui->plot->xAxis->setTicks(true);
    const double        xRange_us = m_settingsWindow->getUltraSettings().samplePts / m_settingsWindow->getUltraSettings().sampleFreq;
    ui->plot->xAxis->setRange(0.0, xRange_us);
    ui->plot->xAxis->ticker()->setTickCount(10);

    // xAxis2
    ui->plot->xAxis2->setVisible(true);
    ui->plot->xAxis2->setTickLabels(false);
    ui->plot->xAxis2->grid()->setPen (QPen(gui_colors[2], 1, Qt::DotLine));
    ui->plot->xAxis2->grid()->setSubGridPen (QPen(gui_colors[1], 1, Qt::DotLine));
    ui->plot->xAxis2->grid()->setSubGridVisible (true);
    ui->plot->xAxis2->setBasePen (QPen (gui_colors[2]));
    ui->plot->xAxis2->setTickPen (QPen (gui_colors[2]));
    ui->plot->xAxis2->setSubTickPen (QPen (gui_colors[2]));
    ui->plot->xAxis2->setTickLabelColor (gui_colors[2]);

    // yAxis
    ui->plot->yAxis->setVisible(true);
    ui->plot->yAxis->setTickLabels(true);
    ui->plot->yAxis->setTicks(true);
    ui->plot->yAxis->setSubTicks(true);
    ui->plot->yAxis->grid()->setPen (QPen(gui_colors[2], 1, Qt::DotLine));
    ui->plot->yAxis->grid()->setSubGridPen(QPen(gui_colors[2], 1, Qt::DotLine));
    ui->plot->yAxis->grid()->setSubGridVisible(false);
    ui->plot->yAxis->setBasePen (QPen (gui_colors[2]));
    ui->plot->yAxis->setTickPen (QPen (gui_colors[2]));
    ui->plot->yAxis->setSubTickPen (QPen (gui_colors[2]));
    ui->plot->yAxis->setTickLabelColor (gui_colors[2]);
    ui->plot->yAxis->setTickLabelFont (font);
    ui->plot->yAxis->setLabelFont(font);
    ui->plot->yAxis->setLabelColor(gui_colors[2]);

    // yAxis tick label
    QVector<double>     yticks;
    QVector<QString>    ylabels;
    ui->plot->yAxis->setRange(-2048.0, +2048.0);    // FIXME: 这里设置是12位采样范围，虽然写的是double
    for(int i=0; i<11; i++)
    {
        yticks << -2048.0 + 2048.0/5*i;
        ylabels << QString::number(-100 + 20*i);
    }
    QSharedPointer<QCPAxisTickerText> yTextTicker(new QCPAxisTickerText);
    yTextTicker->addTicks(yticks, ylabels);
    yTextTicker->setSubTickCount(5);
    ui->plot->yAxis->setTicker(yTextTicker);

    // yAxis2
    ui->plot->yAxis2->setVisible(true);
    ui->plot->yAxis2->setTickLabels(false);
    ui->plot->yAxis2->setTicks(true);
    ui->plot->yAxis2->setSubTicks(true);
    ui->plot->yAxis2->grid()->setPen (QPen(gui_colors[2], 1, Qt::DotLine));
    ui->plot->yAxis2->grid()->setSubGridPen (QPen(gui_colors[2], 1, Qt::DotLine));
    ui->plot->yAxis2->grid()->setSubGridVisible (true);
    ui->plot->yAxis2->setBasePen (QPen (gui_colors[2]));
    ui->plot->yAxis2->setTickPen (QPen (gui_colors[2]));
    ui->plot->yAxis2->setSubTickPen (QPen (gui_colors[2]));
    ui->plot->yAxis2->setTicker(yTextTicker);

    // UI dray and zoom xAxis only.
    ui->plot->setInteraction (QCP::iRangeDrag, true);
    ui->plot->setInteraction (QCP::iSelectPlottables, true);
    ui->plot->setInteraction (QCP::iSelectLegend, true);
    ui->plot->axisRect()->setRangeDrag(Qt::Orientations()); // 禁止坐标轴拖动，闸门可拖动
    ui->plot->axisRect()->setRangeZoom (Qt::Horizontal);
    connect(ui->plot->xAxis, SIGNAL(rangeChanged(QCPRange)), ui->plot->xAxis2, SLOT(setRange(QCPRange)));
    connect(ui->plot->yAxis, SIGNAL(rangeChanged(QCPRange)), ui->plot->yAxis2, SLOT(setRange(QCPRange)));

    // 鼠标水平拖动 → 改变延迟
    connect(ui->plot, &QCustomPlot::mousePress, this, &MainWindow::onPlotMousePress);
    connect(ui->plot, &QCustomPlot::mouseMove, this, &MainWindow::onPlotMouseMove);
    connect(ui->plot, &QCustomPlot::mouseRelease, this, &MainWindow::onPlotMouseRelease);


    /* Legend */
    QFont legendFont;
    legendFont.setPointSize (9);
    ui->plot->legend->setVisible (false);
    ui->plot->legend->setTextColor(gui_colors[2]);
    ui->plot->legend->setFont (legendFont);
    ui->plot->legend->setBrush (gui_colors[3]);
    ui->plot->legend->setBorderPen (gui_colors[2]);
    ui->plot->axisRect()->insetLayout()->setInsetAlignment (0, Qt::AlignTop|Qt::AlignRight);

    /* 孔隙率实时显示 —— 钉在轴矩形右上角（= 原图例位置），缩放/平移跟随 */
    m_porosityText = new QCPItemText(ui->plot);
    m_porosityText->setLayer(QStringLiteral("overlay"));
    m_porosityText->position->setType(QCPItemPosition::ptAxisRectRatio);
    m_porosityText->setPositionAlignment(Qt::AlignTop | Qt::AlignRight);
    m_porosityText->position->setCoords(1.0, 0.0);
    m_porosityText->setTextAlignment(Qt::AlignRight);
    m_porosityText->setPadding(QMargins(0, 0, 0, 0));          // 无底就不需要边距
    m_porosityText->setBrush(Qt::NoBrush);                     // 全透明（不要底）
    m_porosityText->setColor(line_colors[0]);                  // 与波形同色 = QColor(0,255,0) 纯绿
    QFont poroFont = legendFont;
    poroFont.setPointSize(legendFont.pointSize() * 4);         // 字号 ×4（9 → 36）
    m_porosityText->setFont(poroFont);
    m_porosityText->setVisible(false);

    //关闭抗锯齿以及设置拖动的时候不启用抗锯齿
    ui->plot->graph()->setAntialiased(false);   // FIXME: 空指针？
    ui->plot->setNoAntialiasingOnDrag(true);

    // 全波闸门
    m_Twave = new WaveGate(ui->plot);
    m_Twave->setPen(QPen(Qt::red));
    m_Twave->setVisible(false);
    m_Twave->setHead(QCPLineEnding::esBar);
    m_Twave->setTail(QCPLineEnding::esBar);
    m_Twave->start->setCoords(xRange_us/4, 500);
    m_Twave->end->setCoords(xRange_us/2, 500);

    // 界波闸门
    m_Fwave = new WaveGate(ui->plot);
    m_Fwave->setPen(QPen(Qt::cyan));
    m_Fwave->setVisible(false);
    m_Fwave->setHead(QCPLineEnding::esBar);
    m_Fwave->setTail(QCPLineEnding::esBar);
    m_Fwave->start->setCoords(xRange_us/4, 200);
    m_Fwave->end->setCoords(xRange_us/2, 200);

    // 层波闸门
    m_Iwave = new WaveGate(ui->plot);
    m_Iwave->setPen(QPen(Qt::blue));
    m_Iwave->setVisible(false);
    m_Iwave->setHead(QCPLineEnding::esBar);
    m_Iwave->setTail(QCPLineEnding::esBar);
    m_Iwave->start->setCoords(xRange_us/4, 100);
    m_Iwave->end->setCoords(xRange_us/2, 100);

    // 底波闸门
    m_Bwave = new WaveGate(ui->plot);
    m_Bwave->setPen(QPen(Qt::yellow));
    m_Bwave->setVisible(false);
    m_Bwave->setHead(QCPLineEnding::esBar);
    m_Bwave->setTail(QCPLineEnding::esBar);
    m_Bwave->start->setCoords(xRange_us/4, 300);
    m_Bwave->end->setCoords(xRange_us/2, 300);

    // 全波闸门的跟踪点
    m_TwaveTracer = new QCPItemTracer(ui->plot); // FIXME:
    m_TwaveTracer->setParent(ui->plot);
    m_TwaveTracer->setPen(QColor(255,255,255));
    m_TwaveTracer->setBrush(QBrush(QColor(255,0,0),Qt::SolidPattern));
    m_TwaveTracer->setStyle(QCPItemTracer::tsCircle);
    m_TwaveTracer->setSize(10);
    m_TwaveTracer->setVisible(false);
    m_TwaveTracer->setLayer("overlay");
}

void MainWindow::onPlotMousePress(QMouseEvent *event)
{
    if(!isOpened || !m_controller)  return;                         // 设备未打开
    if(event->button() != Qt::LeftButton)   return;                 // 鼠标左键
    if(!ui->plot->axisRect()->rect().contains(event->pos())) return;    // 只在绘图区
    if(_hitAnyWaveGate(event->pos())) return;                           // 点在闸门上

    m_delayDragging = true;
    m_dragLastX     = event->pos().x();
    m_dragTotalPx   = 0;
    m_dragDelayUs   = ui->doubleSpinBoxDelay->value();     // 从当前延迟出发
    m_dragTimer.start();
}

void MainWindow::onPlotMouseMove(QMouseEvent *event)
{
    if(!m_delayDragging) return;
    if(!(event->buttons() & Qt::LeftButton)) return;

    // 像素位移 → 时间位移（µs），自动适配坐标轴宽度
    const double xNow  = ui->plot->xAxis->pixelToCoord(event->pos().x());
    const double xLast = ui->plot->xAxis->pixelToCoord(m_dragLastX);
    const double dxUs  = xNow - xLast;

    const int dxPx = event->pos().x() - m_dragLastX;
    m_dragLastX    = event->pos().x();
    m_dragTotalPx += dxPx;

    // 抓取波形：鼠标右移 ⇒ 波形右移 ⇒ 采样窗口左移 ⇒ 延迟减小。
    // 若想反向（右移=延迟增大），把 -= 改成 +=。
    m_dragDelayUs = qBound(0.0, m_dragDelayUs - dxUs, 800.0);

    // 限流：约20 Hz下发；USB慢就改成 100
    if(qAbs(m_dragTotalPx) >= 3 && m_dragTimer.elapsed() >= 50)
    {
        m_dragTimer.restart();
        this->_applyDelayDrag();
    }
}

void MainWindow::onPlotMouseRelease(QMouseEvent *event)
{
    if(!m_delayDragging) return;
    if(event->button() != Qt::LeftButton) return;

    m_delayDragging = false;

    if(qAbs(m_dragTotalPx) < 3)     // 视为单击，不改延迟
        return;

    this->_applyDelayDrag();          // 提交最终值
}

void MainWindow::setupVtkWidget()
{
    ui->verticalLayout_qcp->addWidget(m_vtkWidget, 1);
    m_vtkWidget->setVisible(false);
}

void MainWindow::_setUltrasonicUI() const
{
    ui->spinBoxExtVoltage->blockSignals(true);
    ui->spinBoxPulseWidth->blockSignals(true);
    ui->spinBoxPulseFreq->blockSignals(true);
    ui->spinBoxPulseCnt->blockSignals(true);
    ui->comboFreq->blockSignals(true);
    ui->comboBoxSamplePts->blockSignals(true);
    ui->doubleSpinBoxDelay->blockSignals(true);
    ui->comboTransducerType->blockSignals(true);
    ui->comboFilter->blockSignals(true);
    ui->comboDamp->blockSignals(true);
    ui->label_dB->blockSignals(true);
    ui->spinBoxPRZ->blockSignals(true);
    ui->comboEnvelope->blockSignals(true);
    ui->comboDetector->blockSignals(true);
    ui->sliderRefresh->blockSignals(true);

    ui->spinBoxExtVoltage->setValue(m_settingsWindow->getUltraSettings().extVoltage);
    ui->spinBoxPulseWidth->setValue(m_settingsWindow->getUltraSettings().pulseWidth);
    ui->spinBoxPulseFreq->setValue(m_settingsWindow->getUltraSettings().pulseFreq);
    ui->spinBoxPulseCnt->setValue(m_settingsWindow->getUltraSettings().pulseCnt);
    const double sf = m_settingsWindow->getUltraSettings().sampleFreq;
    if(sf >= 20.0)                          ui->comboFreq->setCurrentIndex(0);   // 25 MHz
    else if(sf >= 9.0)                      ui->comboFreq->setCurrentIndex(1);   // 12.5 MHz
    else if(sf >  0.0)                      ui->comboFreq->setCurrentIndex(2);   // 6.25 MHz
    const unsigned int sp = m_settingsWindow->getUltraSettings().samplePts;
    if(1024 == sp)                          ui->comboBoxSamplePts->setCurrentIndex(0);
    else if(2048 == sp)                     ui->comboBoxSamplePts->setCurrentIndex(1);
    else if(3072 == sp)                     ui->comboBoxSamplePts->setCurrentIndex(2);
    else if(4096 == sp)                     ui->comboBoxSamplePts->setCurrentIndex(3);
    else                                    ui->comboBoxSamplePts->setCurrentIndex(4);   // 7168
    ui->doubleSpinBoxDelay->setValue(m_settingsWindow->getUltraSettings().delayUs);
    if(m_settingsWindow->getUltraSettings().transducerType == 0x00)     ui->comboTransducerType->setCurrentIndex(0);
    if(m_settingsWindow->getUltraSettings().transducerType == 0x01)     ui->comboTransducerType->setCurrentIndex(1);
    if(m_settingsWindow->getUltraSettings().transducerType == 0x02)     ui->comboTransducerType->setCurrentIndex(2);
    if(0x00 == m_settingsWindow->getUltraSettings().filter)     ui->comboFilter->setCurrentIndex(0);
    if(0xff == m_settingsWindow->getUltraSettings().filter)     ui->comboFilter->setCurrentIndex(1);
    if(500 == m_settingsWindow->getUltraSettings().damp)        ui->comboDamp->setCurrentIndex(0);
    if(150 == m_settingsWindow->getUltraSettings().damp)        ui->comboDamp->setCurrentIndex(1);
    if(75 == m_settingsWindow->getUltraSettings().damp)         ui->comboDamp->setCurrentIndex(2);
    if(50 == m_settingsWindow->getUltraSettings().damp)         ui->comboDamp->setCurrentIndex(3);
    ui->label_dB->setText(QString::number(m_settingsWindow->getUltraSettings().dB) + " dB");
    ui->spinBoxPRZ->setValue(m_settingsWindow->getUltraSettings().prz);
    if(0x00 == m_settingsWindow->getUltraSettings().envelope)   ui->comboEnvelope->setCurrentIndex(0);
    if(0xff == m_settingsWindow->getUltraSettings().envelope)   ui->comboEnvelope->setCurrentIndex(1);
    if(0x00 == m_settingsWindow->getUltraSettings().detector)   ui->comboDetector->setCurrentIndex(0);
    if(0x11 == m_settingsWindow->getUltraSettings().detector)   ui->comboDetector->setCurrentIndex(1);
    if(0x21 == m_settingsWindow->getUltraSettings().detector)   ui->comboDetector->setCurrentIndex(2);
    if(0x31 == m_settingsWindow->getUltraSettings().detector)   ui->comboDetector->setCurrentIndex(3);
    ui->sliderRefresh->setValue(m_settingsWindow->getUltraSettings().refreshRate);

    ui->spinBoxExtVoltage->blockSignals(false);
    ui->spinBoxPulseWidth->blockSignals(false);
    ui->spinBoxPulseFreq->blockSignals(false);
    ui->spinBoxPulseCnt->blockSignals(false);
    ui->comboFreq->blockSignals(false);
    ui->comboBoxSamplePts->blockSignals(false);
    ui->doubleSpinBoxDelay->blockSignals(false);
    ui->comboTransducerType->blockSignals(false);
    ui->comboFilter->blockSignals(false);
    ui->comboDamp->blockSignals(false);
    ui->label_dB->blockSignals(false);
    ui->spinBoxPRZ->blockSignals(false);
    ui->comboEnvelope->blockSignals(false);
    ui->comboDetector->blockSignals(false);
    ui->sliderRefresh->blockSignals(false);
}

void MainWindow::_setSerialUI() const
{
    ui->spinBox_xSpeed->blockSignals(true);
    ui->spinBox_ySpeed->blockSignals(true);
    ui->spinBox_zSpeed->blockSignals(true);
    ui->dSpinBox_xStep->blockSignals(true);
    ui->dSpinBox_yStep->blockSignals(true);
    ui->dSpinBox_zStep->blockSignals(true);
    ui->spinBox_xSpeed->setValue(m_settingsWindow->getSerialSettings().xSpeed);
    ui->spinBox_ySpeed->setValue(m_settingsWindow->getSerialSettings().ySpeed);
    ui->spinBox_zSpeed->setValue(m_settingsWindow->getSerialSettings().zSpeed);
    ui->dSpinBox_xStep->setValue(m_settingsWindow->getSerialSettings().xStep);
    ui->dSpinBox_yStep->setValue(m_settingsWindow->getSerialSettings().yStep);
    ui->dSpinBox_zStep->setValue(m_settingsWindow->getSerialSettings().zStep);
    ui->spinBox_xSpeed->blockSignals(false);
    ui->spinBox_ySpeed->blockSignals(false);
    ui->spinBox_zSpeed->blockSignals(false);
    ui->dSpinBox_xStep->blockSignals(false);
    ui->dSpinBox_yStep->blockSignals(false);
    ui->dSpinBox_zStep->blockSignals(false);
}

void MainWindow::_enableUltrasonicUI(bool able) const
{
    // pushbutton
    QList<QAbstractButton *> btnList = ui->tab_sample->findChildren<QAbstractButton *>();
    foreach(auto *btn, btnList)
    {
        btn->blockSignals(true);
        btn->setEnabled(able);
        btn->blockSignals(false);
    }
    // spinbox
    QList<QAbstractSpinBox *> spinboxList = ui->tab_sample->findChildren<QAbstractSpinBox *>();
    foreach(auto *spinbox, spinboxList)
    {
        spinbox->blockSignals(true);
        spinbox->setEnabled(able);
        spinbox->blockSignals(false);
    }
    // combo
    QList<QComboBox *> comboList = ui->tab_sample->findChildren<QComboBox *>();
    foreach(auto *combo, comboList)
    {
        combo->blockSignals(true);
        combo->setEnabled(able);
        combo->blockSignals(false);
    }
    // 刷新率slider
    QList<QAbstractSlider *> sliderList = ui->tab_sample->findChildren<QAbstractSlider *>();
    foreach(auto *slider, sliderList)
    {
        slider->blockSignals(true);
        slider->setEnabled(able);
        slider->blockSignals(false);
    }
    // gate
    if(able)
    {
        ui->checkBox_gateTracking->setEnabled(ui->checkBox_Twave->isChecked());
    }

    // FIXME(调试期): 孔隙率向导按钮常开，不随设备开关。
    //   正式发布前删掉本行，让它回到上面的统一管控。
    ui->pushButton_poroWizard->setEnabled(true);
}

void MainWindow::_enableVtkUI(bool able) const
{
    // pushbutton
    QList<QAbstractButton *> btnList = ui->tab_vtk->findChildren<QAbstractButton *>();
    foreach(auto *btn, btnList)
    {
        if(btn->objectName() == "pBtn_openVtkFile") continue;
        if(btn->objectName() == "pushButton_testQt") continue;
        if(btn->objectName() == "pBtn_saveVtkFile") continue;

        btn->blockSignals(true);
        btn->setEnabled(able);
        btn->blockSignals(false);
    }
    // slider
    QList<QSlider *> sliderList = ui->tab_vtk->findChildren<QSlider *>();
    foreach(auto *slider, sliderList)
    {
        slider->blockSignals(true);
        slider->setEnabled(able);
        slider->setValue(0);
        slider->blockSignals(false);
    }
    // checkbox
    QList<QCheckBox *> checkBoxList = ui->tab_vtk->findChildren<QCheckBox *>();
    foreach(auto *checkBox, checkBoxList)
    {
        // 可以根据需要过滤特定复选框，例如排除某些不受影响的
        // if (checkBox->objectName() == "someSpecialCheckBox") continue;

        checkBox->blockSignals(true);
        checkBox->setChecked(false);
        checkBox->setEnabled(able);   // 同时控制启用状态
        checkBox->blockSignals(false);
    }
}

void MainWindow::_enableSerialUI(bool _able) const
{
    // pushbutton
    QList<QAbstractButton *> btnList = ui->tab_movecontrol->findChildren<QAbstractButton *>();
    foreach(auto *btn, btnList)
    {
        if(btn->objectName() == "pushBtn_serialConnect")    continue;
        if(btn->objectName() == "pushBtn_scanStart")        continue;
        if(btn->objectName() == "pushBtn_scanPause")        continue;
        if(btn->objectName() == "checkBox_scanShow")        continue;
        if(btn->objectName() == "checkBox_vtkScanShow")     continue;

        btn->blockSignals(true);
        btn->setEnabled(_able);
        btn->blockSignals(false);
    }

    // spinbox
    QList<QAbstractSpinBox *> spinboxList = ui->tab_movecontrol->findChildren<QAbstractSpinBox *>();
    foreach(auto *spinbox, spinboxList)
    {
        spinbox->blockSignals(true);
        spinbox->setEnabled(_able);
        spinbox->blockSignals(false);
    }

    // lineEdit
    QList<QLineEdit *> lineEditList = ui->tab_movecontrol->findChildren<QLineEdit *>();
    foreach(auto *lineEdit, lineEditList)
    {
        lineEdit->blockSignals(true);
        lineEdit->setEnabled(_able);
        lineEdit->blockSignals(false);
    }
}

void MainWindow::_fillPortsInfo(QComboBox* combox)
{
    combox->clear();
    QString description;
    QString manufacturer;
    QString serialNumber;
    QString sericalCOM;

    // 遍历可用串口
    const auto infos = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &info : infos)
    {
        QStringList list;
        description = info.description();
        manufacturer = info.manufacturer();
        serialNumber = info.serialNumber();

        if(description != m_settingsWindow->getSerialSettings().portName
                && description != "Virtual Serial Port 7 (Eltima Software)")
        {
            continue;
        }

        if(description == m_settingsWindow->getSerialSettings().portName)
        {
            sericalCOM = info.portName();
        }

        list << info.portName()
             << (!description.isEmpty() ? description : blankString)
             << (!manufacturer.isEmpty() ? manufacturer : blankString)
             << (!serialNumber.isEmpty() ? serialNumber : blankString)
             << info.systemLocation()
             << (info.vendorIdentifier() ? QString::number(info.vendorIdentifier(), 16) : blankString)
             << (info.productIdentifier() ? QString::number(info.productIdentifier(), 16) : blankString);

        combox->addItem(list.first(), list);
    }

    combox->setCurrentIndex(combox->findText(sericalCOM));
}

void MainWindow::_displayData(const int16_t *pts, unsigned int length)
{
    if(!m_controller || !m_controller->m_worker || !m_controller->m_worker->m_ultrasonic)
        return;

    QElapsedTimer _pt;          // 分段耗时探针
    _pt.start();

    const double sampleFreq_MHz = m_controller->m_worker->m_ultrasonic->getSampleFreq();
    const double samplePeriod_us = 1.0f / sampleFreq_MHz;   // 采样频率对应采样周期

    // 1.采样点类型转换，int16_t转double
    QVector<double> x(length);      // x坐标  // TODO: 变成成员变量会快吗？
    QVector<double> data(length);   // 通道A
    for(uint i = 0; i< length; i++)
    {
        x[i] = i*samplePeriod_us;
        data[i] = static_cast<double>(pts[i]);
    }
    m_profVec += quint64(_pt.nsecsElapsed());  _pt.restart();

    // 2.replot
    ui->plot->graph(0)->data()->clear();
    ui->plot->graph(0)->setData(x, data);
    m_profSet += quint64(_pt.nsecsElapsed());  _pt.restart();

    // 延迟变化待生效：本帧数据到达时，闸门与波形一起移动
    if(m_pendingGateShiftUs != 0.0)
    {
        const double dx = m_pendingGateShiftUs;
        m_pendingGateShiftUs = 0.0;
        this->_shiftVisibleGates(dx);
    }
    this->_refreshWaveGate(x, length, samplePeriod_us);
    m_profGate += quint64(_pt.nsecsElapsed());  _pt.restart();


    // 3.孔隙率实时显示, MUT-1公式
    if(ui->checkBox_porosity->isChecked())
    {
        const int di = _poroDefaultIndex();
        double AF = 0.0;    // 界波包络峰值（参与计算）
        double AB = 0.0;    // 底波包络峰值（参与计算）
        double AFraw = 0.0; // 界波原始峰值（仅限幅判断）
        double ABraw = 0.0; // 底波原始峰值（仅限幅判断）
        double att = 0.0;   // 相对衰减
        bool ok = false;

        if(di >= 0)
        {
            AF = _gatePeak(x, data, m_Fwave);           // 界波包络峰
            AB = _gatePeak(x, data, m_Bwave);           // 底波包络峰

            // 原始峰值：只用于超量程判断，不参与孔隙率计算
            auto rawGatePeak = [&](WaveGate* gate) -> double
            {
                if(!gate) return 0.0;

                double lo = gate->start->key();
                double hi = gate->end->key();
                if(lo > hi) std::swap(lo, hi);

                double best = 0.0;
                for(int i = 0; i < x.size(); ++i)
                {
                    if(x[i] < lo || x[i] > hi) continue;
                    best = qMax(best, qAbs(data[i]));
                }
                return best;
            };

            // 调用原始峰值，供超量程判断
            AFraw = rawGatePeak(m_Fwave);
            ABraw = rawGatePeak(m_Bwave);

            if(AF > 0.0 && AB > 0.0)                    // 只要闸门里有回波就算；限幅只标注
            {
                const PoroMaterial& mat = m_poroMaterials.at(di);   // 当前材料体系
                att = mat.attFromFormula(AF, AB);
                const double vc = mat.porosityFromFormula(AF, AB);
                m_poroSmooth = m_poroSmooth * 0.5 + vc * 0.5;       // EMA 平滑
                ok = true;
            }
            else
            {
                m_poroSmooth = 0.0;                     // 无回波/限幅 ⇒ 复位
            }
        }
        this->_updatePorosityDisplay(att, AFraw, ABraw, ok);
    }
    else if(m_porosityText)
    {
        m_porosityText->setVisible(false);
    }

    // 同步重绘。实测单次只要 4ms（见 plotBench），比排队更可控：
    // 之前用 rpQueuedReplot 会把重绘排进事件循环，与 30Hz 定时器抢同一个
    // 队列，实测定时器被拖到 46.7ms、显示只剩 1.6fps。同步画完即返回，
    // 节奏由 onRenderTick 的定时器唯一决定。
    ui->plot->replot();
    m_profReplot += quint64(_pt.nsecsElapsed());
    ++m_profN;

    // 4.记录CScan
    // CScan: newLocation到来时，记录
    //      点击开始扫查，新建m_binFile，然后发Msg
    //      slave发结束扫查后，save
    if(m_newLocation_flag && m_binFile)
    {
        // FIXME: 应该在这里更新动态扫查点，而不是在slot中
        //        // 显示动态扫查点
        //        m_scan3dWidget->refreshSelectPt(index,
        //                            m_currentMoveSettings.xStart,
        //                            m_currentMoveSettings.xEnd,
        //                            m_currentMoveSettings.xStep);


        if(ui->checkBox_Twave->isChecked())
        {
            // 设闸门，闸门内存储
            m_binOut << m_index << m_time_us << (float)m_x << (float)m_y << (float)m_z;

            // bug #6: 闸门key(us)，采样点下标：先保证start<=end，再双端钳位到[0, length]
#if 0
            unsigned int startIndex = m_Twave->start->key() / samplePeriod_us;
            unsigned int endIndex = m_Twave->end->key() / samplePeriod_us;
            unsigned int sizeIndex = endIndex - startIndex;
#else
            double startKey = m_Twave->start->key();
            double endKey   = m_Twave->end->key();
            if(startKey > endKey)
            {
                double tmp = startKey;
                startKey = endKey;
                endKey = tmp;
            }
            const double lenD = static_cast<double>(length);
            int startIndex  = static_cast<int>(qBound(0.0, startKey / samplePeriod_us, lenD));
            int endIndex    = static_cast<int>(qBound(0.0, endKey / samplePeriod_us, lenD));
            unsigned int sizeIndex = static_cast<unsigned int>(endIndex - startIndex);
#endif



#if 1
            // 2026年4月23日修改前：存入size+QVector<double>，要压缩数据，好像不用再存size了
            m_binOut << quint32(sizeIndex);
            for(int i = startIndex; i < endIndex; i++)
            {
                m_binOut << data[i];
            }
            m_newLocation_flag = false;
#else
            // 修改后：(1)double->float, (2)qCompress, (3)存入quint32+data
            //      会不会因为压缩而降低显示帧率？
            //      未验证
            // 1. 提取闸门内数据并转为float
            QVector<float> waveformFloat(sizeIndex);
            for (unsigned int i = 0; i < sizeIndex; ++i)
            {
                waveformFloat[i] = static_cast<float>(data[startIndex + i]);
            }

            // 2. 转换为QByteArray并压缩
            QByteArray rawData(reinterpret_cast<const char*>(waveformFloat.constData()),
                               waveformFloat.size() * sizeof(float));
            QByteArray compressedData = qCompress(rawData, 9);

            // 3. 写入压缩数据大小及压缩块
            m_binOut << static_cast<quint32>(compressedData.size());
            m_binOut.writeRawData(compressedData.constData(), compressedData.size());

            m_newLocation_flag = false;
#endif
        }
        else
        {
            // 没设闸门，全波存储
            // int32_t+longlong+float+float+float+QVector<double>
            m_binOut << m_index << m_time_us << (float)m_x << (float)m_y << (float)m_z;     // FIXME: 写入的时候没存size

#if 1
            // 2026年4月23日修改前：存入size+QVector<double>，要压缩数据
            m_binOut << data;               // ★ 写入QVector<double>
#else
            // 1. 转为float
            QVector<float> waveformFloat(data.size());
            for (int i = 0; i < data.size(); ++i)
            {
                waveformFloat[i] = static_cast<float>(data[i]);
            }
            // 2. 压缩
            QByteArray rawData(reinterpret_cast<const char*>(waveformFloat.constData()),
                               waveformFloat.size() * sizeof(float));
            QByteArray compressedData = qCompress(rawData, 9);
            // 3. 写入大小和压缩数据
            m_binOut << static_cast<quint32>(compressedData.size());
            m_binOut.writeRawData(compressedData.constData(), compressedData.size());
#endif
            m_newLocation_flag = false;
        }
    }
}

void MainWindow::_refreshWaveGate(const QVector<double> &x, const unsigned int length, const double samplePeriod_us) const
{
    if(ui->checkBox_Twave->isChecked())
    {
        if(ui->checkBox_gateTracking->isChecked())
        {
            if(m_Twave->start->key() <=x[length-1] && m_Twave->end->key() >= 0)
            {
                QCPRange inRange;
                inRange.lower = m_Twave->start->key() < x[0] ? x[0] : m_Twave->start->key();
                inRange.upper = m_Twave->end->key() > x[length-1] ? x[length-1] : m_Twave->end->key();

                bool foundRange = false;
                QCPRange keyRange;
                QCPRange valRange = ui->plot->graph(0)->data()->valueRange(foundRange, keyRange, QCP::sdBoth, inRange);
                (void)valRange;
                if(foundRange ==  true)
                {
                    m_TwaveTracer->setGraph(ui->plot->graph(0));
                    m_TwaveTracer->setGraphKey(inRange.lower + samplePeriod_us*keyRange.upper);

                    double newAnchor = inRange.lower + samplePeriod_us*keyRange.upper;// max对应的key
                    double delta = newAnchor - m_Twave->anchor();
                    m_Twave->start->setCoords(m_Twave->start->coords() + QPointF(delta, 0));
                    m_Twave->end->setCoords(m_Twave->end->coords() + QPointF(delta, 0));
                    m_Twave->setAnchor(newAnchor);
                }
            }
        }
        else
        {
            if(m_Twave->start->key() <=x[length-1] && m_Twave->end->key() >= 0)
            {
                QCPRange inRange;
                inRange.lower = m_Twave->start->key() < x[0] ? x[0] : m_Twave->start->key();
                inRange.upper = m_Twave->end->key() > x[length-1] ? x[length-1] : m_Twave->end->key();

                bool foundRange = false;
                QCPRange keyRange;
                QCPRange valRange = ui->plot->graph(0)->data()->valueRange(foundRange, keyRange, QCP::sdBoth, inRange);
                (void)valRange;
                if(foundRange ==  true)
                {
                    m_Twave->setAnchor(inRange.lower + samplePeriod_us*keyRange.upper);
                }
            }
        }
    }
}

void MainWindow::_refreshstatusBar() const
{
    // 状态栏同时给出两个帧率，便于判断瓶颈在设备还是在界面：
    //   采集 = 设备每秒推上来、并被界面取走的帧数（受 AT+TW 与点数限制）
    //   显示 = 实际画到屏幕的帧数（受重绘耗时与 30Hz 节拍限制）
    static double  lastKey  = 0.0;
    static quint64 lastCap  = 0;
    static quint64 lastDraw = 0;

    const double  now  = QCPAxisTickerDateTime::dateTimeToKey(QDateTime::currentDateTime());
    const quint64 cap  = m_dbgFrames;
    const quint64 draw = m_drawFrames;

    if(now - lastKey > 0.5)                       // 0.5s 刷新一次
    {
        const double dt = (lastKey > 0.0) ? (now - lastKey) : 0.5;
        ui->statusBar->showMessage(
            QString("%1 采集 fps / %2 显示 fps，%3 点%4")
                .arg(double(cap  - lastCap ) / dt, 0, 'f', 0)
                .arg(double(draw - lastDraw) / dt, 0, 'f', 0)
                .arg(ui->plot->graph(0)->data()->size())
                .arg(m_isRecording ? (" [" + m_binFile->fileName() + "] 记录中...") : "")
            , 0);
        lastKey  = now;
        lastCap  = cap;
        lastDraw = draw;
    }
}

void MainWindow::_applyDelayDrag()
{
    // 1. 记录下发前的值
    const double before = ui->doubleSpinBoxDelay->value();

    // 2. 写控件 → 触发 valueChanged → setDelayUs() 写硬件
    ui->doubleSpinBoxDelay->setValue(qBound(0.0, m_dragDelayUs, 800.0));

    // 3. 取实际生效值（setValue 会按 decimals 四舍五入）
    const double applied = ui->doubleSpinBoxDelay->value();
    const double dDelay  = applied - before;

    // 4. 延迟已下发到硬件；闸门位移先挂起，
    //    等下一帧数据到达时和波形一起移动（避免闸门领先波形）
    if(dDelay != 0.0)
      m_pendingGateShiftUs += -dDelay;
}

bool MainWindow::_hitAnyWaveGate(const QPoint &pos) const
{
    const QPointF p(pos);
    const double tol = ui->plot->selectionTolerance();  // 默认8px

    auto hit = [&p, tol](WaveGate* g) -> bool
    {
        if(!g || !g->visible()) return false;
        const double d = g->selectTest(p, false);       // 到闸门线段的像素距离
        return d >= 0.0 && d < tol;
    };

    return hit(m_Twave) || hit(m_Fwave) || hit(m_Iwave) || hit(m_Bwave);
}

void MainWindow::_shiftVisibleGates(double dxUs)
{
    if(dxUs == 0.0) return;

    auto shift = [dxUs](WaveGate* g)
    {
        if(!g) return;
        g->start->setCoords(g->start->coords() + QPointF(dxUs, 0.0));
        g->end  ->setCoords(g->end  ->coords() + QPointF(dxUs, 0.0));
    };

    // 只移动当前显示的闸门
    if(ui->checkBox_Fwave->isChecked()) shift(m_Fwave);   // 界波
    if(ui->checkBox_Iwave->isChecked()) shift(m_Iwave);   // 层波
    if(ui->checkBox_Bwave->isChecked()) shift(m_Bwave);   // 底波
}

#pragma endregion }


//************************** 超声设备slots: 打开成功、打开失败、关闭槽、采样数据到槽
#pragma region 超声设备模块 {

void MainWindow::onDeviceOpenSuccess()
{
    _enableUltrasonicUI(true);
    _setUltrasonicUI();

    ui->actionOpen->setEnabled(false);
    ui->actionClose->setEnabled(true);
    ui->actionStart->setEnabled(true);
    ui->actionPause->setEnabled(false);
    ui->actionResume->setEnabled(false);
    ui->actionStop->setEnabled(false);

    isOpened = true;
    const auto s = m_settingsWindow->getUltraSettings();
    ui->statusBar->showMessage(QStringLiteral("设备打开成功!  指令端 %1，接收端 %2")
                               .arg(s.cmdPort.isEmpty() ? QStringLiteral("-") : s.cmdPort,
                                    s.dataPort.isEmpty() ? QStringLiteral("-") : s.dataPort));
}

void MainWindow::onDeviceOpenFail()
{
    qDebug() << QStringLiteral("打开设备失败");
#if 0//调试
    ui->statusBar->showMessage(QStringLiteral("设备打开失败!  ")
                               +QString("PID: 0x%1, VID: 0x%2")
                               .arg(m_oscController->m_osc->m_PID&0xffff, 4, 16, QLatin1Char('0'))
                               .arg(m_oscController->m_osc->m_VID&0xffff, 4, 16, QLatin1Char('0')));
#endif
}

void MainWindow::onDeviceClosed()
{
    qDebug() << QStringLiteral("关闭设备，槽");

    if(isOpened)
    {
        // 1.
        _enableUltrasonicUI(false);
        ui->checkBox_Twave->setChecked(false);
        ui->checkBox_Fwave->setChecked(false);
        ui->checkBox_Iwave->setChecked(false);
        ui->checkBox_Bwave->setChecked(false);

        // 孔隙率显示复位
        ui->checkBox_porosity->setChecked(false);   // 触发槽：隐藏孔隙率文本
        m_poroSmooth   = 0.0;                       // EMA 值清零
        m_poroClipLatch = false;                    // 超量程锁存复位
        if(m_porosityText)
        {
            m_porosityText->setText(QString());     // 清掉旧数值
            m_porosityText->setVisible(false);      // 保险：确保隐藏
            m_porosityText->setColor(line_colors[0]);// 恢复绿色
        }

        // 2. flags
        isOpened = false;
        ui->statusBar->showMessage(QStringLiteral("设备关闭！"));
        ui->actionOpen->setEnabled(true);
        ui->actionClose->setEnabled(false);
        ui->actionStart->setEnabled(false);
        ui->actionPause->setEnabled(false);
        ui->actionResume->setEnabled(false);
        ui->actionStop->setEnabled(false);

        // 3.plotting
        isPlotting = false;
    }
    else
    {
    }
}

void MainWindow::onDeviceLost()
{
    qWarning() << QStringLiteral("USB 设备掉线，停止采样");
    isPlotting = false;
    this->_resetAiWindow(QStringLiteral("设备掉线"));

    ui->actionOpen->setEnabled(false);
    ui->actionClose->setEnabled(true);      // 允许用户点"关闭设备"收尾
    ui->actionStart->setEnabled(false);     // 设备已掉，不能再点开始
    ui->actionPause->setEnabled(false);
    ui->actionResume->setEnabled(false);
    ui->actionStop->setEnabled(false);
    ui->btnSaveImg->setEnabled(false);
    ui->btnSaveOne->setEnabled(false);

    _enableUltrasonicUI(false);             // 锁住Sample页，避免继续发参数

    ui->statusBar->showMessage(QStringLiteral("USB 设备连接丢失，已停止采样，请检查连接后重新打开设备。"));
    QMessageBox::warning(this, QStringLiteral("设备掉线"),
                         QStringLiteral("USB 设备连接丢失，采样已停止。\n"
                                        "请检查 USB 连接后，关闭设备并重新打开。"));
}

void MainWindow::newSamplePointsSlot(const int16_t *pts, unsigned int length)
{
    // 设备已关闭 / controller 不存在
    if(!m_controller || !m_controller->m_worker)
        return;

    // 挡住旧worker的队列帧
    if(QObject::sender() != m_controller->m_worker)
        return;

    if(!pts || length == 0)
        return;

    QElapsedTimer _st;
    _st.start();

    //------------------------------------------------------------------
    // 这里只搬运，不绘制。
    //
    // 原实现在这里直接调 _displayData（含 QCustomPlot 重绘 + 闸门刷新 +
    // 孔隙率双遍历），并且用 m_rwLock 与 worker 的 pollFrame 互斥。
    // 结果：一帧画 250ms，采集线程就得等 250ms，界面只剩 3~4 帧，
    // 设备侧 40fps 全被这层锁吃掉。
    //
    // 现在只 memcpy（2048 点 = 4KB，微秒级）就返回，绘制交给
    // m_renderTimer 按 30Hz 取最新帧；采集线程永远不被界面拖住。
    //------------------------------------------------------------------
    // 拷一份到本线程缓冲：pts 指向 worker 的轮转槽，queued 投递后可能已被下一帧覆盖
    m_frameBuf.resize(int(length));
    std::memcpy(m_frameBuf.data(), pts, length * sizeof(int16_t));
    m_frameLen = int(length);

    // 帧仍交给 AI 的 64 帧滑动窗口
    m_ascanBuffer.append(reinterpret_cast<const qint16 *>(pts), length);

    // --autostart 自检探针
    ++m_dbgFrames;
    m_dbgLastLen = int(length);
    {
        int pk = 0;
        for(unsigned int i = 0; i < length; ++i) {
            const int a = qAbs(int(pts[i]));
            if(a > pk) pk = a;
        }
        m_dbgLastPeak = pk;
    }

    m_slotNs += quint64(_st.nsecsElapsed());

    // --autostart 探针：slot 到达间隔（判断帧是均匀到达还是成簇到达）
    if(m_slotClock.isValid())
    {
        const qint64 gap = m_slotClock.elapsed();
        m_slotGapSum += gap;
        ++m_slotGapN;
        if(gap > m_slotGapMax) m_slotGapMax = gap;
    }
    m_slotClock.restart();

    //------------------------------------------------------------------
    // 节流绘制：帧到达本身就是节拍，不再另设定时器。
    // 距上次绘制不足 m_renderIntervalMs 就直接丢帧返回，界面永远显示最新数据。
    //------------------------------------------------------------------
    if(!isPlotting)
        return;

    if(m_drawClock.isValid())
    {
        const qint64 dt = m_drawClock.elapsed();
        if(dt < m_renderIntervalMs)
        {
            ++m_throttled;
            return;
        }
        m_drawSpanSum += dt;
    }
    m_drawClock.restart();

    ++m_drawFrames;
    ++m_lastSeq;
    {
        QElapsedTimer _dt;
        _dt.start();
        this->_displayData(m_frameBuf.constData(), unsigned(m_frameBuf.size()));
        _refreshstatusBar();
        const qint64 cost = _dt.elapsed();
        m_drawCostSum += cost;
        if(cost > m_drawCostMax) m_drawCostMax = cost;
    }
}

//------------------------------------------------------------------------------
// 绘制基准：同步 replot N 次，返回平均单次耗时（ms）
//------------------------------------------------------------------------------
qint64 MainWindow::plotBench(int times)
{
    if (times < 1) times = 1;
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < times; ++i)
        ui->plot->replot(QCustomPlot::rpImmediateRefresh);   // 立即重绘并 repaint
    return t.elapsed() / times;
}

//------------------------------------------------------------------------------
// 自检：采集线程已产出的帧序号（不需要再加锁，只读一次 quint64）
//------------------------------------------------------------------------------
quint64 MainWindow::workerSeq() const
{
    if(!m_controller || !m_controller->m_worker)
        return 0;
    return m_controller->m_worker->latestSeq();
}

qint64 MainWindow::workerGapAvg() const
{
    if(!m_controller || !m_controller->m_worker)
        return 0;
    return m_controller->m_worker->emitGapAvg();
}

qint64 MainWindow::workerGapMax() const
{
    if(!m_controller || !m_controller->m_worker)
        return 0;
    return m_controller->m_worker->emitGapMax();
}

//------------------------------------------------------------------------------
// 渲染节拍：按固定频率把「最新一帧」画到屏幕上
//
// 采集是事件驱动的（帧一到就 emit），绘制是节拍驱动的（30Hz）。
// 中间帧直接丢弃 —— 屏幕上看不出差别，但采集线程再也不会被拖慢。
//------------------------------------------------------------------------------
void MainWindow::onRenderTick()
{
    ++m_tickCount;
    {
        static QElapsedTimer _tt;
        if(!_tt.isValid()) _tt.start();
        m_tickSpanMs = _tt.elapsed();
    }
    if(!isPlotting)          { ++m_skipNotPlot; return; }
    if(!m_controller || !m_controller->m_worker) return;

    // 主动拉取最新帧：不依赖信号投递顺序，每个节拍都能确定拿到当前数据。
    // 序号没变 = 采集线程还没出新帧，这一拍跳过（不重复画同一帧）。
    quint64 seq = 0;
    if(!m_controller->m_worker->fetchLatestFrame(m_frameBuf, &seq) || seq == m_lastSeq) {
        ++m_skipNoFrame;
        return;
    }
    m_lastSeq = seq;

    ++m_drawFrames;
    this->_displayData(m_frameBuf.constData(), unsigned(m_frameBuf.size()));
    _refreshstatusBar();
}

#pragma endregion }


//************************** 工具栏槽：启动、关闭；开始采样、暂停、恢复、停止；全屏、帮助、设置
#pragma region 工具栏模块 {

void MainWindow::autostartForTest()
{
    qDebug() << QStringLiteral("[autostart] 打开设备");
    on_actionOpen_triggered();

    // 等设备打开 & worker 起来之后再开始采集
    QTimer::singleShot(1500, this, [this]() {
        qDebug() << QStringLiteral("[autostart] 开始采集");
        on_actionStart_triggered();
    });
}

void MainWindow::on_actionOpen_triggered()
{
    qDebug() << QStringLiteral("点击打开设备");

    // FIXME:打开设备-断开usb后，name里还有，应该有热插拔事件
    // Cinch 设备不看 vid/pid，只看两条串口是否配置/可自动识别
    if(m_settingsWindow->m_currentUltraSettings.cmdPort.isEmpty() &&
       m_settingsWindow->m_currentUltraSettings.dataPort.isEmpty())
    {
        // 界面上没选也没识别到，运行时再兜一次自动识别
        QString cmd, dat;
        if(CinchDevice::detectPorts(&cmd, &dat))
        {
            m_settingsWindow->m_currentUltraSettings.cmdPort  = cmd;
            m_settingsWindow->m_currentUltraSettings.dataPort = dat;
        }
        else
        {
            ui->statusBar->showMessage(QStringLiteral("未找到采集串口！")
                                       + QStringLiteral("请插好设备后到「设置」里刷新。"));
            return;
        }
    }


    // 防止重复创建 controller（旧线程/旧信号还在）
    if(m_controller)
    {
        qWarning() << "已有设备控制器，请先关闭设备";
        return;
    }
    // 新建一个线程，内含一个worker
    m_controller = new UltraController;

    connect(m_controller->m_worker, &UltraWorker::workerLaunchSuccess, this, &MainWindow::onDeviceOpenSuccess);
    connect(m_controller->m_worker, &UltraWorker::workerLaunchFailed, this, &MainWindow::onDeviceOpenFail);
    disconnect(m_controller->m_worker, &UltraWorker::workerShutdownSuccess, this, &MainWindow::onDeviceClosed);
    connect(this, &MainWindow::startSamplingSignal, m_controller->m_worker, &UltraWorker::start);
    connect(m_controller->m_worker, &UltraWorker::newSamplePoints, this, &MainWindow::newSamplePointsSlot);
    connect(m_controller->m_worker, &UltraWorker::workerDeviceLost, this, &MainWindow::onDeviceLost);   // 接触不良

    // 只有在launch时，才启动usb设备
    m_controller->launchDevice(m_settingsWindow->m_currentUltraSettings);
    //    m_controller->launchDevice(m_settingsWindow->m_currentSettings.vid, m_settingsWindow->m_currentSettings.pid);
}

void MainWindow::on_actionClose_triggered()
{
    this->_resetAiWindow(QStringLiteral("设备已关闭"));

    // bug #22
    if(!m_controller || !m_controller->m_worker)
        return;

    ui->actionClose->setEnabled(false);
    m_controller->m_worker->stop();

    // 清屏
    ui->plot->graph(0)->data()->clear();
    ui->plot->graph(1)->data()->clear();
    ui->plot->replot();

    disconnect(m_controller->m_worker, &UltraWorker::workerLaunchSuccess, this, &MainWindow::onDeviceOpenSuccess);
    disconnect(m_controller->m_worker, &UltraWorker::workerLaunchFailed, this, &MainWindow::onDeviceOpenFail);
    connect(m_controller->m_worker, &UltraWorker::workerShutdownSuccess, this, &MainWindow::onDeviceClosed);

    disconnect(this, &MainWindow::startSamplingSignal, m_controller->m_worker, &UltraWorker::start);
    disconnect(m_controller->m_worker, &UltraWorker::newSamplePoints, this, &MainWindow::newSamplePointsSlot);
    disconnect(m_controller->m_worker, &UltraWorker::workerDeviceLost, this, &MainWindow::onDeviceLost);

    delete m_controller;
    m_controller = nullptr;
}

void MainWindow::on_actionStart_triggered()
{
    qDebug() << QStringLiteral("点击开始采样start sampling") << QThread::currentThread();

    isPlotting = true;
    emit startSamplingSignal();
    //    m_controller->m_worker->start();    // 如果不发信号，直接worker->start()，是在同一线程运行
    this->_resetAiWindow(QStringLiteral("开始采集"));

    ui->actionOpen->setEnabled(false);
    ui->actionClose->setEnabled(false);
    ui->actionStart->setEnabled(false);
    ui->actionPause->setEnabled(true);
    ui->actionResume->setEnabled(false);
    ui->actionStop->setEnabled(true);
    ui->btnSaveImg->setEnabled(true);
    ui->btnSaveOne->setEnabled(true);
    //    ui->checkBox_recording->setEnabled(true);
}

void MainWindow::on_actionPause_triggered()
{
    isPlotting = false;
    m_controller->m_worker->pause();
    this->_refreshAiLabel(QStringLiteral("已暂停"));
//    this->_resetAiWindow(QStringLiteral("已暂停……"));

    ui->actionOpen->setEnabled(false);
    ui->actionClose->setEnabled(false);
    ui->actionStart->setEnabled(false);
    ui->actionPause->setEnabled(false);
    ui->actionResume->setEnabled(true);
    ui->actionStop->setEnabled(true);
}

void MainWindow::on_actionResume_triggered()
{
    isPlotting = true;
    m_controller->m_worker->resume();
    this->_refreshAiLabel(QStringLiteral("采集中"));
//    this->_resetAiWindow(QStringLiteral("采集中……"));

    ui->actionOpen->setEnabled(false);
    ui->actionClose->setEnabled(false);
    ui->actionStart->setEnabled(false);
    ui->actionPause->setEnabled(true);
    ui->actionResume->setEnabled(false);
    ui->actionStop->setEnabled(true);
}

void MainWindow::on_actionStop_triggered()
{
    isPlotting = false;
    m_controller->m_worker->stop();
    //    ui->plot->clearGraphs();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    this->_resetAiWindow(QStringLiteral("已停止"));

    ui->actionOpen->setEnabled(false);
    ui->actionClose->setEnabled(true);
    ui->actionStart->setEnabled(true);
    ui->actionPause->setEnabled(false);
    ui->actionResume->setEnabled(false);
    ui->actionStop->setEnabled(false);
    ui->btnSaveImg->setEnabled(false);
    ui->btnSaveOne->setEnabled(false);
    //    ui->checkBox_recording->setEnabled(false);
}

void MainWindow::on_actionFullScreen_triggered(bool checked)
{
    ui->tabWiget_Control->setVisible(!checked);
}

void MainWindow::on_actionHelp_triggered()
{
    m_helpWindow->show();
}

void MainWindow::on_actionSettings_triggered()
{
    m_settingsWindow->show();
}

// 选项卡切换
void MainWindow::on_tabWiget_Control_currentChanged(int index)
{
    if(index == 0)/* "超声"选项卡*/
    {
        ui->plot->setVisible(true);
        m_vtkWidget->setVisible(false);
    }
    else if(index == 1)/*Move*/
    {
        ui->plot->setVisible(true);
        m_vtkWidget->setVisible(false);
    }
    else if(index == 2)/* "AiNDT"选项卡 */
    {
//        if(isPlotting)
//        {
//            this->on_actionPause_triggered();
//        }
        if (isPlotting || (ui && ui->actionStop->isEnabled()))
            this->on_actionStop_triggered();

        if (m_aiLoad)
            this->_refreshAiLabel(QStringLiteral("AiNDT已就绪"));

        ui->plot->setVisible(true);
        m_vtkWidget->setVisible(false);

    }
    else if(index == 3)/*vtk选项卡*/
    {
        if(isPlotting)
        {
            this->on_actionPause_triggered();
        }
        ui->plot->setVisible(false);
        m_vtkWidget->setVisible(true);
    }
    else if(index == 4)/*Test选项卡*/
    {
        if(isPlotting)
        {
            this->on_actionPause_triggered();
        }
        ui->plot->setVisible(true);
        m_vtkWidget->setVisible(false);
    }
}

#pragma endregion }


//**************************** 槽：“超声”选项卡
#pragma region 选项卡-Sample {

void MainWindow::on_comboFreq_currentTextChanged(const QString &arg1)
{
    if(!m_controller || !m_controller->m_worker ||!m_controller->m_worker->m_ultrasonic)
        return;

    double newFreq = 0.0;
    {
        QString t = arg1;
        t.remove(QStringLiteral("MHz"));
        newFreq = t.trimmed().toDouble();
    }
    if(newFreq <= 0.0) return;

    // 获取采样频率
    const double oldFreq = m_controller->m_worker->m_ultrasonic->getSampleFreq();
    if(qAbs(oldFreq - newFreq) < 1e-9) return;

    // 获取采样点
    const unsigned int pts = m_controller->m_worker->m_ultrasonic->getSamplePts();
    if(pts == 0 || oldFreq == 0) return;

    // 旧/新时间窗口
    const double oldWindow = double(pts) / double(oldFreq);
    const double newWindow = double(pts) / double(newFreq);
    const double oldDelay = ui->doubleSpinBoxDelay->value();

    // 保持窗口中心对应的绝对时间不变
    const double newDelay = qBound(0.0,
                                   oldDelay + (oldWindow - newWindow) / 2.0,
                                   800.0);

    // 1) 先改采样频率（延迟换算 goal = us * sampleFreq 依赖新频率）
    m_controller->m_worker->m_ultrasonic->setSampleFreq(newFreq);

    // 2) 调整延迟，保持波形仍在窗口内
    if(qAbs(newDelay - oldDelay) > 1e-6)
        ui->doubleSpinBoxDelay->setValue(newDelay);   // 触发 setDelayUs

    // 3) 闸门随波形同步平移
    //    波形相对时刻 = t_abs - delay
    //    delay 变化 ΔD ⇒ 波形移动 -ΔD ⇒ 闸门也移动 -ΔD
    const double dx = oldDelay - newDelay;
    if(qAbs(dx) > 1e-6)
    {
        auto shiftGate = [dx](WaveGate* g)
        {
            if(!g) return;
            g->start->setCoords(g->start->coords() + QPointF(dx, 0.0));
            g->end  ->setCoords(g->end  ->coords() + QPointF(dx, 0.0));
        };

        // 四个闸门都移，避免隐藏闸门以后重新勾选时位置错掉
        shiftGate(m_Twave);
        shiftGate(m_Fwave);
        shiftGate(m_Iwave);
        shiftGate(m_Bwave);
    }

    // 4) X 轴恢复为新的完整采样窗口
    this->on_btnReset_clicked();
}

void MainWindow::on_spinBoxExtVoltage_valueChanged(int vol)
{
    m_controller->m_worker->m_ultrasonic->setExcitationVoltage(vol);
}

void MainWindow::on_doubleSpinBoxDelay_valueChanged(double arg1)
{
    m_controller->m_worker->m_ultrasonic->setDelayUs(arg1);
    //    this->_resetXAxis();
    this->_resetAiWindow(QStringLiteral("延迟已调整，重新累积64帧AScan"));
}

void MainWindow::on_sliderRefresh_valueChanged(int value)
{
    m_controller->m_worker->m_ultrasonic->setRefreshRate(value);
}

void MainWindow::on_spinBoxPRZ_valueChanged(int arg1)
{
    m_controller->m_worker->m_ultrasonic->setPRZ(arg1);
}

void MainWindow::on_spinBoxPulseCnt_valueChanged(int _cnt)
{
    m_controller->m_worker->m_ultrasonic->setPulseCnt(_cnt);
}

void MainWindow::on_spinBoxPulseWidth_valueChanged(int _ns)
{
    m_controller->m_worker->m_ultrasonic->setPulseWidth(_ns);
}

void MainWindow::on_spinBoxPulseFreq_valueChanged(int _ns)
{
    m_controller->m_worker->m_ultrasonic->setPulseFreq(_ns);
}

void MainWindow::on_comboDamp_currentTextChanged(const QString &arg1)
{
    if(!arg1.compare(QStringLiteral("500Ω")))
    {
        m_controller->m_worker->m_ultrasonic->setDamp(500);
    }
    else if(!arg1.compare(QStringLiteral("150Ω")))
    {
        m_controller->m_worker->m_ultrasonic->setDamp(150);
    }
    else if(!arg1.compare(QStringLiteral("75Ω")))
    {
        m_controller->m_worker->m_ultrasonic->setDamp(75);
    }
    else if(!arg1.compare(QStringLiteral("50Ω")))
    {
        m_controller->m_worker->m_ultrasonic->setDamp(50);
    }
}

void MainWindow::on_comboEnvelope_currentTextChanged(const QString &arg1)
{
    if(!arg1.compare(QStringLiteral("关闭")))
    {
        m_controller->m_worker->m_ultrasonic->setEnvelope(0x00);
    }
    else if(!arg1.compare(QStringLiteral("开启")))
    {
        m_controller->m_worker->m_ultrasonic->setEnvelope(0xff);
    }
}

void MainWindow::on_comboBoxSamplePts_currentTextChanged(const QString &arg1)
{
    if(!m_controller || !m_controller->m_worker ||
            !m_controller->m_worker->m_ultrasonic)
        return;

    // 设备侧点数 = 数据长度码 × 1024，界面只给这几档
    unsigned int newPts = arg1.trimmed().toUInt();
    if(newPts == 0) return;

    const unsigned int oldPts =
            m_controller->m_worker->m_ultrasonic->getSamplePts();
    if(oldPts == newPts) return;

    const double freq =
            m_controller->m_worker->m_ultrasonic->getSampleFreq();
    if(freq <= 0.0) return;

    // 旧/新时间窗口
    const double oldWindow = double(oldPts) / double(freq);
    const double newWindow = double(newPts) / double(freq);

    const double oldDelay = ui->doubleSpinBoxDelay->value();

    // 保持窗口中心对应的绝对时间不变
    const double newDelay = qBound(0.0,
                                   oldDelay + (oldWindow - newWindow) / 2.0,
                                   800.0);

    // 1) 先改采样点数
    m_controller->m_worker->m_ultrasonic->setSamplePts(newPts);

    // 2) 调整延迟，保持波形仍在窗口内
    if(qAbs(newDelay - oldDelay) > 1e-6)
        ui->doubleSpinBoxDelay->setValue(newDelay);   // 触发 setDelayUs

    // 3) 闸门随波形同步平移
    //    波形相对时刻 = t_abs - delay
    //    delay 变化 ΔD ⇒ 波形移动 -ΔD ⇒ 闸门也移动 -ΔD
    const double dx = oldDelay - newDelay;
    if(qAbs(dx) > 1e-6)
    {
        auto shiftGate = [dx](WaveGate* g)
        {
            if(!g) return;
            g->start->setCoords(g->start->coords() + QPointF(dx, 0.0));
            g->end  ->setCoords(g->end  ->coords() + QPointF(dx, 0.0));
        };

        // 四个闸门都移，避免隐藏闸门以后重新勾选时位置错掉
        shiftGate(m_Twave);
        shiftGate(m_Fwave);
        shiftGate(m_Iwave);
        shiftGate(m_Bwave);
    }

    // 4) X 轴恢复为新的完整采样窗口
    this->on_btnReset_clicked();
}

void MainWindow::on_comboDetector_currentTextChanged(const QString &arg1)
{
    if(!arg1.compare(QStringLiteral("全波")))
    {
        m_controller->m_worker->m_ultrasonic->setDetector(0x00);
    }
    else if(!arg1.compare(QStringLiteral("负波")))
    {
        m_controller->m_worker->m_ultrasonic->setDetector(0x11);
    }
    else if(!arg1.compare(QStringLiteral("正波")))
    {
        m_controller->m_worker->m_ultrasonic->setDetector(0x21);
    }
    else if(!arg1.compare(QStringLiteral("检波")))
    {
        m_controller->m_worker->m_ultrasonic->setDetector(0x31);
    }
}

void MainWindow::on_comboTransducerType_currentTextChanged(const QString &arg1)//FIXME:
{
    if(!arg1.compare(QStringLiteral("单晶探头")))
    {
        m_controller->m_worker->m_ultrasonic->setTransducerType(0x00);
    }
    else if(!arg1.compare(QStringLiteral("双晶探头")))
    {
        m_controller->m_worker->m_ultrasonic->setTransducerType(0x01);
    }
    else if(!arg1.compare(QStringLiteral("收发探头")))
    {
        m_controller->m_worker->m_ultrasonic->setTransducerType(0x02);
    }
}

void MainWindow::on_comboFilter_currentTextChanged(const QString &arg1)// TODO: 没写滤波器
{
    if(!arg1.compare(QStringLiteral("全通")))
    {
        m_controller->m_worker->m_ultrasonic->setFilter(0x00);
    }
    else if(!arg1.compare(QStringLiteral("滤波")))
    {
        m_controller->m_worker->m_ultrasonic->setFilter(0xFF);
    }
}

//**************************** 槽：“超声”选项卡
void MainWindow::on_btnLeft_clicked()
{
    ui->plot->xAxis->moveRange(0.1);
}

void MainWindow::on_btnRight_clicked()
{
    ui->plot->xAxis->moveRange(-0.1);
}

void MainWindow::on_btnLLeft_clicked()
{
    ui->plot->xAxis->moveRange(0.5);
}

void MainWindow::on_btnRRight_clicked()
{
    ui->plot->xAxis->moveRange(-0.5);
}

void MainWindow::on_btnExtend_clicked()
{
    ui->plot->xAxis->scaleRange(1/1.1);
}

void MainWindow::on_btnCompress_clicked()
{
    const unsigned int  samplePts = m_controller->m_worker->m_ultrasonic->getSamplePts();
    const double        sampleFreq = m_controller->m_worker->m_ultrasonic->getSampleFreq();
    const double        xRange_us =  double(samplePts)/double(sampleFreq);
    double goal = (ui->plot->xAxis->range().upper - ui->plot->xAxis->range().lower) * 1.1;
    if(xRange_us < goal)
        return;
    ui->plot->xAxis->scaleRange(1.1);   // FIXME: 先×1.1，再除1.1不能回到起点
}

void MainWindow::on_btndBAdd_clicked()
{
    double dB = m_controller->m_worker->m_ultrasonic->getDB();
    dB += 1.0;
    m_controller->m_worker->m_ultrasonic->setDB(dB);
    ui->label_dB->setText(QString::number(dB) + " dB");
    this->_resetAiWindow(QStringLiteral("增益已调整，重新累积64帧AScan"));
}

void MainWindow::on_btndBSub_clicked()
{
    double dB = m_controller->m_worker->m_ultrasonic->getDB();
    dB -= 1.0;
    m_controller->m_worker->m_ultrasonic->setDB(dB);
    ui->label_dB->setText(QString::number(dB) + " dB");
    this->_resetAiWindow(QStringLiteral("增益已调整，重新累积64帧AScan"));
}

void MainWindow::on_btnReset_clicked()
{
    QVector<double>     xticks;
    QVector<QString>    xlabels;
    const unsigned int  samplePts = m_controller->m_worker->m_ultrasonic->getSamplePts();
    const double        sampleFreq = m_controller->m_worker->m_ultrasonic->getSampleFreq();
    const double        xRange_us =  double(samplePts)/double(sampleFreq);

    double left = 0.0;
    double right = xRange_us;
    ui->plot->xAxis->setRange(left, right);

    for(int i=0; i<6; i++)
    {
        xticks << left + (right-left)/5*i;
        xlabels << QString::number(left + (right-left)/5*i, 'f', 2)+QString("us");
    }
    QSharedPointer<QCPAxisTickerText> xTextTicker(new QCPAxisTickerText);
    xTextTicker->addTicks(xticks, xlabels);
    ui->plot->xAxis->setTicker(xTextTicker);
    ui->plot->replot();
}

void MainWindow::on_checkBox_Twave_stateChanged(int isChecked)
{
    if(!isChecked)
    {
        ui->checkBox_gateTracking->setChecked(false);
        ui->checkBox_gateTracking->setEnabled(false);
    }
    else
    {
        ui->checkBox_gateTracking->setEnabled(true);
    }

    m_Twave->setVisible(isChecked);
    m_Twave->layer()->replot();
}

void MainWindow::on_checkBox_Fwave_stateChanged(int isChecked)
{
    m_Fwave->setVisible(isChecked);
    m_Fwave->layer()->replot();
}

void MainWindow::on_checkBox_Iwave_stateChanged(int isChecked)
{
    m_Iwave->setVisible(isChecked);
    m_Iwave->layer()->replot();
}

void MainWindow::on_checkBox_Bwave_stateChanged(int isChecked)
{
    m_Bwave->setVisible(isChecked);
    m_Bwave->layer()->replot();
}

void MainWindow::on_checkBox_gateTracking_stateChanged(int isChecked)
{
    // 开启门跟踪时，不能改变门
    m_TwaveTracer->setVisible(isChecked);
    m_Twave->m_isFixed = isChecked;
}


#pragma endregion }


//*********************** 串口slots：连接成功，接收到串口线程发来的version, location, config
#pragma region 串口通信模块 {

void MainWindow::slot_serialConnectIsOk(bool isOK, const QString &err)
{
    qDebug() << QStringLiteral("串口已经打开：") << isOK;
    if(isOK)
    {
        m_serialConnected = true;
        ui->pushBtn_serialConnect->setText(QStringLiteral("断开"));
        ui->pushBtn_serialConnect->setIcon(QPixmap(":/serial_port_plotter/icons/connect.png"));

        _setSerialUI();
        _enableSerialUI(true);
    }
    else if(isOK == false)
    {
#if 0
        m_serialConnected = false;
        QMessageBox::critical(this, QStringLiteral("串口连接失败"), m_serial->errorString());
        ui->pushBtn_serialConnect->setText(QStringLiteral("连接"));
        ui->pushBtn_serialConnect->setIcon(QPixmap(":/serial_port_plotter/icons/disconnect.png"));
        _enableSerialUI(false);
#else   // bug #20
        m_serialConnected = false;
        QMessageBox::critical(this, QStringLiteral("串口连接失败"),
                              err.isEmpty() ? QStringLiteral("未知原因") : err);
        ui->pushBtn_serialConnect->setText(QStringLiteral("连接"));
        ui->pushBtn_serialConnect->setIcon(QPixmap(":/serial_port_plotter/icons/disconnect.png"));
        _enableSerialUI(false);
#endif
    }

    ui->pushBtn_serialConnect->setEnabled(true);
}

void MainWindow::slot_receiveVersion(uint32_t software_ver, uint32_t hardware_ver, uint32_t board_ver, uint32_t sn1, uint32_t sn2, uint32_t sn3)
{
    qDebug() << "MainWindow接收到VERSION_PAYLOAD：";
    qDebug() << "software_ver\t" << software_ver;
    qDebug() << "hardware_ver\t" << hardware_ver;
    qDebug() << "board_ver\t" << board_ver;
    qDebug() << "sn[0]\t" << sn1;
    qDebug() << "sn[1]\t" << sn2;
    qDebug() << "sn[2]\t" << sn3;
}

void MainWindow::slot_receiveLocation(int32_t index, long long time_us, float x, float y, float z)
{
    qDebug() << QStringLiteral("MainWindow接收到位置信息：LOCATION_PAYLOAD");
    qDebug() << "index=" << index << ", time_us=" << time_us
             << ", x=" << x << ", y=" << y  << ", z=" << z;

    QString ss = "(" + QString::number(x, 'f', 2) + ","
            + QString::number(y, 'f', 2) + ","
            + QString::number(z, 'f', 2) + ")";
    ui->label_coord->setText(ss);


    if(index >= 0)/*正在扫查*/
    {
        // 槽接收到newLocation，更新成员变量，flag=true
        if(!m_newLocation_flag)
        {
            m_index = index;
            m_time_us = time_us;
            m_x = x;
            m_y = y;
            m_z = z;
            m_newLocation_flag = true;
        }

        // 显示动态扫查点
        m_scan3dWidget->refreshSelectPt(index,
                                        m_currentMoveSettings.xStart,
                                        m_currentMoveSettings.xEnd,
                                        m_currentMoveSettings.xStep);

    }
    else if(index == -2)/*扫查完毕*/
    {
        ui->pushBtn_scanStart->setText(QStringLiteral("开始扫查"));
        ui->pushBtn_scanStart->setChecked(false);
        this->_enableSerialUI(true);
        this->_closeCScanFile(false);
    }
    else /*index == -1: 中止扫查*/
    {
        ui->pushBtn_scanStart->setText(QStringLiteral("开始扫查"));
        ui->pushBtn_scanStart->setChecked(false);
        this->_enableSerialUI(true);
        this->_closeCScanFile(true);
    }
}

void MainWindow::slot_receiveConfig(float param1, float param2, uint32_t param3, uint32_t param4, int32_t param5, int32_t param6)
{
    // MainWindow::slot: 串口接收到one_config
    //      m_worker串口接收到一个配置--->MainWindow更新

    //    qDebug() << "[***MainWindow]接收配置信息：CONFIG_PAYLOAD："
    //             << param1 << "\t" << param2 << "\t"
    //             << param3 << "\t" << param4 << "\t"
    //             << param5 << "\t" << param6;

    Q_UNUSED(param2);
    Q_UNUSED(param4);
    Q_UNUSED(param6);

    switch (param3)
    {
    case CONFIG_X_SPEED:
        m_currentMoveSettings.xSpeed_flag = true;
        m_currentMoveSettings.xSpeed = param5;
        qDebug() << QStringLiteral("x轴速度=") << param5;
        ui->spinBox_xSpeed->setValue(m_currentMoveSettings.xSpeed);
        break;
    case CONFIG_Y_SPEED:
        m_currentMoveSettings.ySpeed_flag = true;
        m_currentMoveSettings.ySpeed = param5;
        qDebug() << QStringLiteral("y轴速度=") << param5;
        ui->spinBox_ySpeed->setValue(m_currentMoveSettings.ySpeed);
        break;
    case CONFIG_Z_SPEED:
        m_currentMoveSettings.zSpeed_flag = true;
        m_currentMoveSettings.zSpeed = param5;
        qDebug() << QStringLiteral("z轴速度=") << param5;
        ui->spinBox_zSpeed->setValue(m_currentMoveSettings.zSpeed);
        break;
    case CONFIG_X_STEP:
        m_currentMoveSettings.xStep_flag = true;
        m_currentMoveSettings.xStep = param1;
        qDebug() << "x轴步进=" << param1;
        ui->dSpinBox_xStep->setValue(m_currentMoveSettings.xStep);
        break;
    case CONFIG_Y_STEP:
        m_currentMoveSettings.yStep_flag = true;
        m_currentMoveSettings.yStep = param1;
        qDebug() << QStringLiteral("y轴步进=") << param1;
        ui->dSpinBox_yStep->setValue(m_currentMoveSettings.yStep);
        break;
    case CONFIG_Z_STEP:
        m_currentMoveSettings.zStep_flag = true;
        m_currentMoveSettings.zStep = param1;
        qDebug() << "z轴步进=" << param1;
        ui->dSpinBox_zStep->setValue(m_currentMoveSettings.zStep);
        break;
    case CONFIG_X_START:
        m_currentMoveSettings.xStart_flag = true;
        m_currentMoveSettings.xStart = param1;
        qDebug() << QStringLiteral("x起点=") << param1;   // TODO: 下位机有反馈，但是我没写
        break;
    case CONFIG_X_END:
        m_currentMoveSettings.xEnd_flag = true;
        m_currentMoveSettings.xEnd = param1;
        qDebug() << QStringLiteral("x终点=") << param1;
        break;
    case CONFIG_Y_START:
        m_currentMoveSettings.yStart_flag = true;
        m_currentMoveSettings.yStart = param1;
        qDebug() << QStringLiteral("y起点=") << param1;
        break;
    case CONFIG_Y_END:
        m_currentMoveSettings.yEnd_flag = true;
        m_currentMoveSettings.yEnd = param1;
        qDebug() << "y终点=" << param1;
        break;
    case CONFIG_Z_START:
        m_currentMoveSettings.zStart_flag = true;
        m_currentMoveSettings.zStart = param1;
        qDebug() << QStringLiteral("z起点=") << param1;
        break;
    case CONFIG_Z_END:
        m_currentMoveSettings.zEnd_flag = true;
        m_currentMoveSettings.zEnd = param1;
        qDebug() << QStringLiteral("z终点=") << param1;
        break;
    default:
        qDebug() << "Unknown config index!";
        break;
    }
}

#pragma endregion }


//************************ Move选项卡
#pragma region 选项卡-Move {

// 连接/断开按钮串口
void MainWindow::on_pushBtn_serialConnect_clicked(bool checked)
{
    Q_UNUSED(checked);
    ui->pushBtn_serialConnect->setEnabled(false);   // 为防止连续点击，在slot中再打开

    if(m_serialConnected == false)//打开串口
    {
        const QString _portName = ui->comboBox_serialPort->currentText();
        if(_portName.isEmpty())
        {
            QMessageBox::warning(this, QStringLiteral("串口连接失败"),
                                 QStringLiteral("串口列表为空：请确认设备已插入，且 settings.ini 的 PORTNAME与该设备描述一致"));
            ui->pushBtn_serialConnect->setEnabled(true);   // :1626 刚 disable 过，这里恢复
            return;
        }

        // 二次开启，十分重要！！！
        if(m_serialWorker != NULL)
        {
            qDebug()<<QStringLiteral("串口子线程已建立，且串口未打开");
#if 0// FIXME: 直接发不行吗
            emit signal_deleteObjAndNewNext();
            connect(this, SIGNAL(signal_deleteObjAndNewNext()), m_serialWorker, SIGNAL(deleteObjAndNewNext()));   // 信号连信号
#else
            emit m_serialWorker->deleteObjAndNewNext();
#endif
            m_serialWorker->deleteLater();
            m_serialWorker = NULL;
        }

        // 新串口&&新线程
        //        QString _portName = ui->comboBox_serialPort->currentText();
        int _baudRate = ui->comboBox_serialBaud->currentText().toInt();
        m_serialWorker = SerialWorker::setWorkerInThread(_portName, _baudRate);

        // m_worker::串口打开成功===>MainWindow
        //        connect(m_serialWorker,SIGNAL(signal_connectIsSuccess(bool)), this,SLOT(slot_serialConnectIsOk(bool)));   // bug #20
        connect(m_serialWorker, &SerialWorker::signal_connectIsSuccess, this, &MainWindow::slot_serialConnectIsOk);

        // m_worker::接收到数据payload===>MainWindow
        connect(m_serialWorker,SIGNAL(signal_sendVersion(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t)),
                this,SLOT(slot_receiveVersion(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t)));
        connect(m_serialWorker,SIGNAL(signal_sendLocation(int32_t, long long, float, float, float)),
                this,SLOT(slot_receiveLocation(int32_t, long long, float, float, float)));
        connect(m_serialWorker,SIGNAL(signal_sendConfig(float, float, uint32_t, uint32_t, int32_t, int32_t)),
                this,SLOT(slot_receiveConfig(float, float, uint32_t, uint32_t, int32_t, int32_t)));


        // MainWindow::关闭串口===>m_worker串口线程
        connect(this,SIGNAL(signal_closePort()), m_serialWorker,SLOT(slot_closeSerialPort()));
        // MainWindow::发送CMD==>让m_worker发送CMD
        connect(this,SIGNAL(signal_sendCMD(uint16_t,float,float,uint32_t,uint32_t,int32_t,int32_t)),
                m_serialWorker,SLOT(sendCMD(uint16_t,float,float,uint32_t,uint32_t,int32_t,int32_t)));

        // 所有信号连接已就位，启动worker线程
        m_serialWorker->startWorkerThread();
    }
    else if(m_serialConnected == true)//断开串口
    {
        if(m_serialWorker != NULL)
        {
            emit signal_closePort();
            disconnect(this,SIGNAL(signal_closePort()), m_serialWorker,SLOT(slot_closeSerialPort()));
        }
        m_serialConnected = false;
        ui->pushBtn_serialConnect->setText(QStringLiteral("连接"));
        ui->pushBtn_serialConnect->setIcon(QPixmap(":/serial_port_plotter/icons/disconnect.png"));
        ui->pushBtn_serialConnect->setEnabled(true);
        _enableSerialUI(false);
    }
}

// 开始/中止扫查
void MainWindow::on_pushBtn_scanStart_clicked(bool checked)
{
    qDebug() << QStringLiteral("开始扫查/中止扫查按钮") << checked;

    if(!m_controller)
    {
        QMessageBox::critical(this, tr("Warning"), QStringLiteral("超声采集模块未开启！"));
        ui->pushBtn_scanStart->setChecked(false);
        return;
    }

    QString msg;
    msg.append(QString("[x]: %1mm->%2mm, step=%3mm\n").arg(m_currentMoveSettings.xStart).arg(m_currentMoveSettings.xEnd).arg(m_currentMoveSettings.xStep));
    msg.append(QString("[y]: %1mm->%2mm, step=%3mm\n").arg(m_currentMoveSettings.yStart).arg(m_currentMoveSettings.yEnd).arg(m_currentMoveSettings.yStep));
    msg.append(QString("[z]: %1mm->%2mm, step=%3mm\n").arg(m_currentMoveSettings.zStart).arg(m_currentMoveSettings.zEnd).arg(m_currentMoveSettings.zStep));
    //    if(!m_currentMoveSettings.xEnd_flag)
    //    {
    //        QRegExp valueRegExp(QString("(%1)").arg("x"));
    //        valueRegExp.setCaseSensitivity(Qt::CaseInsensitive);
    //        msg = msg.replace(valueRegExp, "<font style='font-size:16px; background-color:white; color:red;'>\\1</font>");
    //    }
    QMessageBox::StandardButton rb = QMessageBox::question(NULL, QStringLiteral("请确认扫查参数"), msg,
                                                           QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if(rb == QMessageBox::No)
    {
        return;
    }

    if(checked)/*点击开始扫查*/
    {
        this->_enableSerialUI(false);

        // 1. 新建C扫描的binFile
        m_binFile = new QFile("CScan_"+QDateTime::currentDateTime().toString("yyyyMMd_HHmmss")+".dat"); // FIXME: 内存泄露
        if(!m_binFile)  return;
        if (!m_binFile->open(QIODevice::WriteOnly)) return;

        m_newLocation_flag = false;     // bug #23: 清理开串口/上一轮残留的location标记

        // 2. 写入信息头info, 目前是60Bytes=uint4*3+float4*9+uint*2+double4
        m_binOut.setDevice(m_binFile);
        m_binOut.setFloatingPointPrecision(QDataStream::SinglePrecision);    // float/double由此控制，4Bytes, 没有压缩的必要了
        m_binOut << m_currentMoveSettings.xSpeed;
        m_binOut << m_currentMoveSettings.ySpeed;
        m_binOut << m_currentMoveSettings.zSpeed;
        m_binOut << m_currentMoveSettings.xStep ;
        m_binOut << m_currentMoveSettings.yStep ;
        m_binOut << m_currentMoveSettings.zStep ;
        m_binOut << m_currentMoveSettings.xStart;
        m_binOut << m_currentMoveSettings.xEnd  ;
        m_binOut << m_currentMoveSettings.yStart;
        m_binOut << m_currentMoveSettings.yEnd  ;
        m_binOut << m_currentMoveSettings.zStart;
        m_binOut << m_currentMoveSettings.zEnd  ;
        m_binOut << m_controller->m_worker->m_ultrasonic->getSamplePts();    // 采样点：2000
        m_binOut << m_controller->m_worker->m_ultrasonic->getSampleFreq();   // 采样频率：80MHz
        m_binOut << m_controller->m_worker->m_ultrasonic->getDB();           // dB

        // 3.给下位机发消息
        emit signal_sendCMD(DO_SCAN_START,0,0,0,0,0,0);
        ui->pushBtn_scanStart->setText(QStringLiteral("中止扫查"));
    }
    else/*中止扫查abort*/
    {
        emit signal_sendCMD(DO_SCAN_ABORT,0,0,0,0,0,0);
        ui->pushBtn_scanStart->setText(QStringLiteral("开始扫查"));
        this->_enableSerialUI(true);
        this->_closeCScanFile(true);    // bug #23: 不等从机回-1，点中止就删
    }
}

// 暂停/恢复扫查
void MainWindow::on_pushBtn_scanPause_clicked(bool checked)
{
    qDebug() << QStringLiteral("暂停扫查/回复扫查按钮: ") << checked;
    if(checked)
    {
        ui->pushBtn_scanPause->setText(QStringLiteral("恢复扫查"));
        emit signal_sendCMD(DO_PAUSE,0,0,0,0,0,0);
    }
    else
    {
        ui->pushBtn_scanPause->setText(QStringLiteral("暂停扫查"));
        emit signal_sendCMD(DO_RESUME,0,0,0,0,0,0);
    }
}

// x移动
void MainWindow::on_pushButton_xPos_clicked()
{
    qDebug() << QStringLiteral("x正向移动");
    emit signal_sendCMD(MOVE_POS,0,0,1,0,0,0);  // 1=x轴
}

void MainWindow::on_pushButton_xNeg_clicked()
{
    qDebug() << QStringLiteral("x负向移动");
    emit signal_sendCMD(MOVE_NEG,0,0,1,0,0,0);
}

void MainWindow::on_pushButton_xStart_clicked()
{
    qDebug() << QStringLiteral("x移动到扫查起点");
    emit signal_sendCMD(MOVE_TO_START,0,0,1,0,0,0);
}

void MainWindow::on_pushButton_xEnd_clicked()
{
    qDebug() << QStringLiteral("x移动到扫查终点");
    emit signal_sendCMD(MOVE_TO_END,0,0,1,0,0,0);
}

// y移动
void MainWindow::on_pushButton_yPos_clicked()
{
    qDebug() << QStringLiteral("y正向移动");
    emit signal_sendCMD(MOVE_POS,0,0,2,0,0,0);  // 2=y轴
}

void MainWindow::on_pushButton_yNeg_clicked()
{
    qDebug() << QStringLiteral("y负向移动");
    emit signal_sendCMD(MOVE_NEG,0,0,2,0,0,0);
}

void MainWindow::on_pushButton_yStart_clicked()
{
    qDebug() << QStringLiteral("y移动到扫查起点");
    emit signal_sendCMD(MOVE_TO_START,0,0,2,0,0,0);
}

void MainWindow::on_pushButton_yEnd_clicked()
{
    qDebug() << QStringLiteral("y移动到扫查终点");
    emit signal_sendCMD(MOVE_TO_END,0,0,2,0,0,0);
}

// z移动
void MainWindow::on_pushButton_zPos_clicked()
{
    qDebug() << QStringLiteral("z正向移动");
    emit signal_sendCMD(MOVE_POS,0,0,3,0,0,0);  // 3=z轴
}

void MainWindow::on_pushButton_zNeg_clicked()
{
    qDebug() << QStringLiteral("z负向移动");
    emit signal_sendCMD(MOVE_NEG,0,0,3,0,0,0);
}

void MainWindow::on_pushButton_zStart_clicked()
{
    qDebug() << QStringLiteral("z移动到扫查起点");
    emit signal_sendCMD(MOVE_TO_START,0,0,3,0,0,0);
}

void MainWindow::on_pushButton_zEnd_clicked()
{
    qDebug() << QStringLiteral("z移动到扫查终点");
    emit signal_sendCMD(MOVE_TO_END,0,0,3,0,0,0);
}

// 暂停移动
void MainWindow::on_pushButton_moveCancel_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("取消按钮");
        emit signal_sendCMD(MOVE_CANCEL,0,0,0,0,0,0);
    }
}

// 设置当前位置为坐标原点
void MainWindow::on_pushButton_setHome_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为坐标原点，默认上电位置为原点");
        emit signal_sendCMD(SET_HOME,0,0,0,0,0,0);
    }
}

// 相对移动(x,y,z)
void MainWindow::on_pushButton_moveRel_clicked()
{
    qDebug() << QStringLiteral("相对移动(x,y,z)");

    bool ok;
    float x = ui->lineEdit_xRel->text().toFloat(&ok);
    if(ok)
        emit signal_sendCMD(MOVE_RELATIVE,x,0,1,0,0,0);
    double y = ui->lineEdit_yRel->text().toFloat(&ok);
    if(ok)
        emit signal_sendCMD(MOVE_RELATIVE,y,0,2,0,0,0);
    double z = ui->lineEdit_zRel->text().toFloat(&ok);
    if(ok)
        emit signal_sendCMD(MOVE_RELATIVE,z,0,3,0,0,0);
}

// 绝对移动至(x,y,z)
void MainWindow::on_pushButton_moveAbs_clicked()
{
    qDebug() << QStringLiteral("绝对移动(x,y,z)");

    bool ok;
    float x = ui->lineEdit_xAbs->text().toFloat(&ok);
    if(ok)
        emit signal_sendCMD(MOVE_ABSOLUTE,x,0,1,0,0,0);
    float y = ui->lineEdit_yAbs->text().toFloat(&ok);
    if(ok)
        emit signal_sendCMD(MOVE_ABSOLUTE,y,0,2,0,0,0);
    float z = ui->lineEdit_zAbs->text().toFloat(&ok);
    if(ok)
        emit signal_sendCMD(MOVE_ABSOLUTE,z,0,3,0,0,0);
}


//********************************************************** 运动配置控件
// 配置扫查速度
void MainWindow::on_spinBox_xSpeed_valueChanged(int arg1)
{
    if(m_serialConnected) // FIXME: 扫查中，不允许改变，扫查过程中应该disable,&isScanning
    {
        qDebug() << QStringLiteral("x扫查速度spinBox改变") << arg1;
        //        m_settingsWindow->m_currentSerialSettings.xSpeed = (uint32_t)arg1;
        m_currentMoveSettings.xSpeed = arg1;
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_X_SPEED,0,m_currentMoveSettings.xSpeed,0);
    }
}

void MainWindow::on_spinBox_ySpeed_valueChanged(int arg1)
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("y扫查速度spinBox改变") << arg1;
        m_currentMoveSettings.ySpeed = arg1;
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Y_SPEED,0,m_currentMoveSettings.ySpeed,0);
    }
}

void MainWindow::on_spinBox_zSpeed_valueChanged(int arg1)
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("z扫查速度spinBox改变") << arg1;
        m_currentMoveSettings.zSpeed = arg1;
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Z_SPEED,0,m_currentMoveSettings.zSpeed,0);
    }
}

// 配置扫查步进
void MainWindow::on_dSpinBox_xStep_valueChanged(double arg1)
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("x扫查步进doubleSpinBox改变") << arg1;
        m_currentMoveSettings.xStep = (float)arg1;
        emit signal_sendCMD(SET_CONFIG, m_currentMoveSettings.xStep,0,CONFIG_X_STEP,0,0,0);
    }
}

void MainWindow::on_dSpinBox_yStep_valueChanged(double arg1)
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("y扫查步进doubleSpinBox改变") << arg1;
        m_currentMoveSettings.yStep = (float)arg1;
        emit signal_sendCMD(SET_CONFIG, m_currentMoveSettings.yStep,0,CONFIG_Y_STEP,0,0,0);
    }
}

void MainWindow::on_dSpinBox_zStep_valueChanged(double arg1)
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("z扫查步进doubleSpinBox改变") << arg1;
        m_currentMoveSettings.zStep = (float)arg1;
        emit signal_sendCMD(SET_CONFIG, m_currentMoveSettings.zStep,0,CONFIG_Z_STEP,0,0,0);
    }
}

// 设置扫查起点和终点
void MainWindow::on_pushButton_set_xStart_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为x起点");
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_X_START,0,0,0);
    }
}

void MainWindow::on_pushButton_set_xEnd_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为x终点");
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_X_END,0,0,0);
    }
}

void MainWindow::on_pushButton_set_yStart_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为y起点");
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Y_START,0,0,0);
    }
}

void MainWindow::on_pushButton_set_yEnd_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为y终点");
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Y_END,0,0,0);
    }
}

void MainWindow::on_pushButton_set_zStart_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为z起点");
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Z_START,0,0,0);
    }
}

void MainWindow::on_pushButton_set_zEnd_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("设置当前位置为z终点");
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Z_END,0,0,0);
    }
}

// 更新下位机的部分参数：扫查速度和扫查步进
void MainWindow::on_pushButton_updateSettings_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << QStringLiteral("更新下位机所有参数");

        int xSpeed = ui->spinBox_xSpeed->value();
        int ySpeed = ui->spinBox_ySpeed->value();
        int zSpeed = ui->spinBox_zSpeed->value();
        float xStep = ui->dSpinBox_xStep->value();
        float yStep = ui->dSpinBox_yStep->value();
        float zStep = ui->dSpinBox_zStep->value();

        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_X_SPEED,0,xSpeed,0);
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Y_SPEED,0,ySpeed,0);
        emit signal_sendCMD(SET_CONFIG, 0,0,CONFIG_Z_SPEED,0,zSpeed,0);
        emit signal_sendCMD(SET_CONFIG, xStep,0,CONFIG_X_STEP,0,0,0);
        emit signal_sendCMD(SET_CONFIG, yStep,0,CONFIG_Y_STEP,0,0,0);
        emit signal_sendCMD(SET_CONFIG, zStep,0,CONFIG_Z_STEP,0,0,0);
    }
}

// 询问下位机所有参数
void MainWindow::on_pushButton_requireSettings_clicked()
{
    if(m_serialConnected)
    {
        qDebug() << "询问下位机所有参数";
        emit signal_sendCMD(GET_ALL_CONFIGS, 0,0,0,0,0,0);
    }
}

// 显示扫查窗口
void MainWindow::on_checkBox_scanShow_stateChanged(int state)
{
    if(state == Qt::Checked)
    {
        emit signal_sendCMD(GET_ALL_CONFIGS, 0,0,0,0,0,0);

        m_scan3dWidget->m_xSpeedLabel->setText(QStringLiteral("x轴扫查速度: %1mm/s")
                                               .arg(m_currentMoveSettings.xSpeed_flag ? QString::number(m_currentMoveSettings.xSpeed) : tr(blankString)));
        m_scan3dWidget->m_ySpeedLabel->setText(QStringLiteral("y轴扫查速度: %1mm/s")
                                               .arg(m_currentMoveSettings.ySpeed_flag ? QString::number(m_currentMoveSettings.ySpeed) : tr(blankString)));
        m_scan3dWidget->m_zSpeedLabel->setText(QStringLiteral("z轴扫查速度: %1mm/s")
                                               .arg(m_currentMoveSettings.zSpeed_flag ? QString::number(m_currentMoveSettings.zSpeed) : tr(blankString)));
        m_scan3dWidget->m_xStepLabel->setText(QStringLiteral("x轴步进: %1mm")
                                              .arg(m_currentMoveSettings.xStep_flag ? QString::number(m_currentMoveSettings.xStep, 'f', 3) : tr(blankString)));
        m_scan3dWidget->m_yStepLabel->setText(QStringLiteral("y轴步进: %1mm")
                                              .arg(m_currentMoveSettings.yStep_flag ? QString::number(m_currentMoveSettings.yStep, 'f', 3) : tr(blankString)));
        m_scan3dWidget->m_zStepLabel->setText(QStringLiteral("z轴步进: %1mm")
                                              .arg(m_currentMoveSettings.zStep_flag ? QString::number(m_currentMoveSettings.zStep, 'f', 3) : tr(blankString)));
        m_scan3dWidget->m_xPosLabel->setText(QStringLiteral("x轴扫查起止: %1mm->%2mm")
                                             .arg(m_currentMoveSettings.xStart_flag ? QString::number(m_currentMoveSettings.xStart, 'f', 3) : tr(blankString))
                                             .arg(m_currentMoveSettings.xEnd_flag ? QString::number(m_currentMoveSettings.xEnd, 'f', 3) : tr(blankString)));
        m_scan3dWidget->m_yPosLabel->setText(QStringLiteral("y轴扫查起止: %1mm->%2mm")
                                             .arg(m_currentMoveSettings.yStart_flag ? QString::number(m_currentMoveSettings.yStart, 'f', 3) : tr(blankString))
                                             .arg(m_currentMoveSettings.yEnd_flag ? QString::number(m_currentMoveSettings.yEnd, 'f', 3) : tr(blankString)));
        m_scan3dWidget->m_zPosLabel->setText(QStringLiteral("z轴扫查起止: %1mm->%2mm")
                                             .arg(m_currentMoveSettings.zStart_flag ? QString::number(m_currentMoveSettings.zStart, 'f', 3) : tr(blankString))
                                             .arg(m_currentMoveSettings.zEnd_flag ? QString::number(m_currentMoveSettings.zEnd, 'f', 3) : tr(blankString)));


        // 根据扫描起止，发信号，确定m_scan3dWidget的扫描范围
        if(m_currentMoveSettings.xStart != m_currentMoveSettings.xEnd
                && m_currentMoveSettings.yStart != m_currentMoveSettings.yEnd)
        {
            m_scan3dWidget->makeScanGrid(m_currentMoveSettings.xStart,
                                         m_currentMoveSettings.xEnd,
                                         m_currentMoveSettings.xStep,
                                         m_currentMoveSettings.yStart,
                                         m_currentMoveSettings.yEnd,
                                         m_currentMoveSettings.yStep,
                                         0.0f, 0.0f, 0.1f
                                         /*m_currentMoveSettings.zStart,
                                                                      m_currentMoveSettings.zEnd,
                                                                      m_currentMoveSettings.zStep*/);
        }

        m_scan3dWidget->show();
        m_scan3dWidget->activateWindow();
    }
    else if(state == Qt::Unchecked)
    {
        qDebug() << "Unchecked";
        m_scan3dWidget->hide();
    }
}

// 显示vtk扫查窗口
void MainWindow::on_checkBox_vtkScanShow_stateChanged(int arg1)
{
    if(arg1 == Qt::Checked)
    {
        //        emit signal_sendCMD(GET_ALL_CONFIGS, 0,0,0,0,0,0);
        //        wait for echo

#if 0
        if(m_currentMoveSettings.xStart != m_currentMoveSettings.xEnd
                && m_currentMoveSettings.yStart != m_currentMoveSettings.yEnd)

#else
        m_currentMoveSettings.xStart = 0.0;
        m_currentMoveSettings.xEnd =   1.0;
        m_currentMoveSettings.xStep=   0.1;
        m_currentMoveSettings.yStart = 0.0;
        m_currentMoveSettings.yEnd= 2.0;
        m_currentMoveSettings.yStep= 0.5;
#endif
        {
            m_scanShowWidget->makeScanActors(m_currentMoveSettings.xStart,
                                             m_currentMoveSettings.xEnd,
                                             m_currentMoveSettings.xStep,
                                             m_currentMoveSettings.yStart,
                                             m_currentMoveSettings.yEnd,
                                             m_currentMoveSettings.yStep,
                                             0.0f, 0.0f, 0.1f
                                             /*m_currentMoveSettings.zStart,
                                                                          m_currentMoveSettings.zEnd,
                                                                          m_currentMoveSettings.zStep*/);
        }

        m_scanShowWidget->show();
        m_scanShowWidget->activateWindow();
    }
    else
    {
        m_scanShowWidget->hide();
    }
}


void MainWindow::_closeCScanFile(bool aborted)
{
    const bool pending = m_newLocation_flag;
    m_newLocation_flag = false;

    if(!m_binFile)
        return;

    if(!aborted && pending)      // bug #23: 正常完毕时若有挂起的 location，最后一条可能丢
        qWarning() << QStringLiteral("关闭CScan.dat时仍有未写入的location，最后一条可能丢失");

    const QString name = m_binFile->fileName();
    m_binFile->close();
    delete m_binFile;
    m_binFile = nullptr;

    // bug #23: 中止扫查 → 丢弃这份不完整的 CScan.dat
    if(aborted)
    {
        if(!QFile::remove(name))
            qWarning() << QStringLiteral("中止：删除CScan.dat失败：") << name;
    }
}



#pragma endregion }


//************************ VTK选项卡
#pragma region 选项卡-vtk {

void MainWindow::on_pBtn_openVtkFile_clicked()
{
    const QString fileName = QFileDialog::getOpenFileName(this);
    if (!fileName.isEmpty())
        m_vtkWidget->openFile(fileName);

    _enableVtkUI(m_vtkWidget->isLoad());
}




// TODO: 这个是新加的画pdf表，未来不放在这里
// 绘制表格
//  y:表单的Y坐标
//  horzBorder:水平外边距,写0表示没有边距
//  row,column:行数和列数
//  unitHeight:单元高度
//  font:字体大小
//  list:要写入的单元数据
static void pdfDrawForm(QPainter* paint,int y,int horzBorder,int row,int column,int unitHeight, const QFont &font, const QStringList& list)
{
    paint->setFont(font);
    paint->setPen(QPen(QBrush(QColor(0,0,0)),1));

    int Width = paint->viewport().width()-horzBorder*2;
    double unitWidth = 1.0 * Width/column;

    for(int i=0;i<row;i++)
    {
        int x= horzBorder;
        for(int j=0;j<column;j++)
        {
            paint->drawText(QRectF(x,y, unitWidth, unitHeight), Qt::AlignCenter,list[i*column+j]);
            paint->drawRect(QRectF(x,y, unitWidth, unitHeight));
            x+=unitWidth;
        }
        y += unitHeight;
    }
}

// 绘制一行表格，colL:colR=1:3
static void pdfDrawRow(QPainter* paint,int y,int horzBorder,int colL,int colR,int unitHeight, const QFont &font, const QStringList& list)
{
    paint->setFont(font);
    paint->setPen(QPen(QBrush(QColor(0,0,0)),2));

    const int Width = paint->viewport().width()-horzBorder*2;
    int leftWidth = Width / (colL+colR)*colL;
    int rightWidth = Width / (colL+colR)*colR;

    int x = horzBorder;
    paint->drawText(QRect(x, y, leftWidth, unitHeight), Qt::AlignCenter, list[0]);
    paint->drawRect(QRect(x, y, leftWidth, unitHeight));

    x += leftWidth;
    paint->drawText(QRect(x, y, rightWidth, unitHeight), Qt::AlignCenter, list[1]);
    paint->drawRect(QRect(x, y, rightWidth, unitHeight));
}

//TODO: 测试新功能在这里，vtk-Tab中测试pdf
void MainWindow::on_pushButton_testQt_clicked()
{
    qDebug() << QStringLiteral("使用pdf生成检测报告");

    QString pdfName = "E://"+QDateTime::currentDateTime().toString("yyyy-MM-dd-HH-mm-ss")+".pdf";
    QString pdfPath = QFileDialog::getSaveFileName(this, QStringLiteral("QPdfWriter方式导出PDF"), pdfName, "*.pdf");
    if(pdfPath.isEmpty())
        return;

    QFile pdfFile(pdfPath);
    if(!pdfFile.open(QIODevice::WriteOnly))
    {
        QMessageBox::warning(this,tr("write File"),tr("Cannot open file:\n%1").arg(QStringLiteral("检测报告.pdf")));
        return;
    }

    // 实例化写入对象
    QPdfWriter *writer = new QPdfWriter(&pdfFile);
    writer->setPageSize(QPageSize(QPageSize::A4));      // 设置纸张属性（ps：有反馈说设置其他纸张类型，但是打印机还是A4的格式，有条件可以测试下）
    writer->setResolution(300);                         // 设置dpi 好像基本都是设置300像素
    writer->setPageMargins(QMarginsF(12,17,12,17), QPageLayout::Millimeter);     // 设置边距

    // 画笔
    QPainter *painter = new QPainter(writer);
    painter->setRenderHint(QPainter::Antialiasing);

    qDebug() << painter->viewport();
    int nPDFWidth = painter->viewport().width();
    int nPDFHeight = painter->viewport().height();
    //    painter->setPen(QPen(QBrush(QColor(0,0,0)), 5));
    //    painter->drawLine(0, 0, nPDFWidth, 0);
    //    painter->drawLine(0, 0, 0, nPDFHeight);

    qDebug() << QStringLiteral("逻辑DPI") << logicalDpiX() << "*" << logicalDpiY();
    qDebug() << QStringLiteral("物理DPI") << physicalDpiX() << "*" << physicalDpiY();

    // 设置标题字体
    const float factor = 1.1f;
    QString strPage = ("共 1 页  第 1 页  page 1 of 1 ");
    QString strTitle = QStringLiteral("中航复合材料有限责任公司 复合材料检测技术中心");
    QString strAVIC = QStringLiteral("AVIC COMPOSITE CORPORATION LTD");
    QString strCenter = QStringLiteral("Composite Testing Technology Center");
    QString strMethod = QStringLiteral(" 超声 ");
    QString strReport = QStringLiteral("检测报告 ");
    QString strMethodEng = QString(" Ultrasonic ");
    QString strReportEng = QString("Test Report");
    QString strReportNo = QStringLiteral("报告单编号Report No.：");
    QString strFootnote = QStringLiteral("注 Note：1）本报告仅对来样负责：This report is responsible for the received sample only；")
            + QStringLiteral("2)未经许可本报\n")
            + QStringLiteral("告的局部复印件无效。Any duplicate of the section of the report without permission is invalid.\n")
            + QStringLiteral("地址：北京市顺义区双河大街航空产业园，邮编：101300 \n")
            + QStringLiteral("Address：Aerospace Industrial Park, shuanghe street, Shunyi District, Beijing\n")
            + QStringLiteral("19JC0514-003-A");


    int y = 0;  // 左上角起点y坐标
    int stringHeight = 0;
    int stringWidth =0;

    // 共 1 页  第 1 页  page 1 of 1
    y = 0;
    painter->setFont(QFont("Times New Roman", 10, QFont::Normal));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();  // 不算 line gap
    painter->drawText(QRect(0, y, nPDFWidth, stringHeight * factor),
                      Qt::AlignRight|Qt::AlignVCenter, strPage);

    // 中航复合材料有限责任公司 复合材料检测技术中心
    y += stringHeight * factor;
    painter->setFont(QFont(QStringLiteral("黑体"), 14, QFont::Bold));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    painter->drawText(QRect(0, y, nPDFWidth, stringHeight * factor),
                      Qt::AlignCenter|Qt::AlignVCenter, strTitle);

    // AVIC COMPOSITE CORPORATION LTD
    y += stringHeight * factor;
    painter->setFont(QFont("Times New Roman", 14, QFont::Bold));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    painter->drawText(QRect(0, y, nPDFWidth, stringHeight * factor),
                      Qt::AlignCenter|Qt::AlignVCenter, strAVIC);

    // Composite Testing Technology Center
    y += stringHeight * factor;
    painter->setFont(QFont("Times New Roman", 14, QFont::Bold));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    painter->drawText(QRect(0, y, nPDFWidth, stringHeight * factor),
                      Qt::AlignCenter|Qt::AlignVCenter, strCenter);

    // 超声检测报告 Ultrasonic Test Report
    y += stringHeight * factor;
    painter->setFont(QFont(QStringLiteral("黑体"), 16, QFont::Bold));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    stringWidth = painter->fontMetrics().horizontalAdvance(strReport);
    painter->drawText(QRectF(0, y, nPDFWidth/2, stringHeight * factor),
                      Qt::AlignRight|Qt::AlignVCenter, strReport);

    QFont font = QFont(QStringLiteral("黑体"), 16, QFont::Bold);
    font.setUnderline(true);
    painter->setFont(font);
    painter->drawText(QRectF(0, y, nPDFWidth/2-stringWidth, stringHeight * factor),
                      Qt::AlignRight|Qt::AlignVCenter, strMethod);

    stringWidth = painter->fontMetrics().horizontalAdvance(strMethodEng);
    font = QFont("Times New Roman", 16, QFont::Bold);
    font.setUnderline(true);
    painter->setFont(font);
    painter->drawText(QRectF(nPDFWidth/2, y, stringWidth, stringHeight * factor),
                      Qt::AlignRight|Qt::AlignVCenter, strMethodEng);

    font.setUnderline(false);
    painter->setFont(font);
    painter->drawText(QRectF(nPDFWidth/2+stringWidth, y, nPDFWidth/2-stringWidth, stringHeight * factor),
                      Qt::AlignLeft|Qt::AlignVCenter, strReportEng);

    // 报告单编号Report No.：{$任务编号}-01
    y += stringHeight * factor;
    painter->setFont(QFont("Times New Roman", 10, QFont::Normal));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    painter->drawText(QRect(0, y, nPDFWidth, stringHeight * factor),
                      Qt::AlignRight|Qt::AlignVCenter, strReportNo);

    // 表格1
    y += stringHeight * factor;
    painter->setFont(QFont("Times New Roman", 12, QFont::Normal));
    stringHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    QStringList list;
    list << QStringLiteral("委托单位\nCustomer") << "" << QStringLiteral("任务编号\nTask No.") << "";
    list << QStringLiteral("收样日期\nReceipt date") << "" << QStringLiteral("客户地址\nCustomer address") << "";
    pdfDrawForm(painter, y, 0, 2, 4, stringHeight*factor*2,
                QFont("Times New Roman", 12, QFont::Normal), list);

    // 表格2
    y += stringHeight * factor * 2 * 2; // 单元行高2，row=2
    list.clear();
    list << QStringLiteral("制件名称\nPart name") << QStringLiteral("零件名称\nXXXX");
    pdfDrawRow(painter, y, 0, 1, 3, stringHeight*factor*2,
               QFont("Times New Roman", 12, QFont::Normal), list);

    // 表格3
    y += stringHeight * factor * 2;
    list.clear();
    list << QStringLiteral("材料/牌号\nMaterial/Type") << "" << QStringLiteral("制件状态\nPart status") << "";
    list << QStringLiteral("图   号\nDrawing No.") << "" << QStringLiteral("质量编号\nS/N") << "";
    list << QStringLiteral("数   量\nQuantity") << "" << QStringLiteral("检测地点\nTesting location") << "";
    list << QStringLiteral("仪器型号/编号\nInstrument model/No.") << "" << QStringLiteral("探头型号/编号\nTransducer model/No.") << "";
    list << QStringLiteral("检测方法/规范\nTesting Method/Spec.") << "" << QStringLiteral("验收标准及等级\nTesting standard&level") << "";
    pdfDrawForm(painter, y, 0, 5, 4, stringHeight*factor*2,
                QFont("Times New Roman", 12, QFont::Normal), list);
    //    int resultTop = y + stringHeight * factor * 2 * 5;

    // 表格4
    y += stringHeight * factor * 5;
    list.clear();
    list << "" /*<< "" << "" << ""*/;
    painter->setFont(QFont("Times New Roman", 12, QFont::Normal));
    painter->setPen(Qt::red);
    painter->drawRect(QRect(0, y, nPDFWidth, nPDFHeight - y));


    // 页脚
    painter->setFont(QFont("Times New Roman", 10, QFont::Normal));
    int footFontHeight = painter->fontMetrics().ascent() + painter->fontMetrics().descent();
    int footTop = nPDFHeight - footFontHeight * 5;
    painter->drawText(QRectF(0, footTop, nPDFWidth, footFontHeight * 5),
                      Qt::AlignLeft|Qt::AlignTop, strFootnote);





    // 新页
    writer->newPage();
    painter->drawPixmap(0, 0, QPixmap("E:/logo.png"));



    delete painter;
    painter=nullptr;
    delete writer;
    writer = nullptr;

    // 打开
    QDesktopServices::openUrl(pdfPath);
    pdfFile.close();
}

void MainWindow::on_pushButton_toImage_clicked()
{
    m_vtkWidget->saveImg("./VolScan_"+QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")+".png");
}

void MainWindow::on_hSlider_opacity_valueChanged(int value)
{
    m_vtkWidget->changeOpacity(1.0-float(value)/100);
}

void MainWindow::on_checkBox_slices_stateChanged(int arg)
{
    if (arg == Qt::Checked)
    {
        m_vtkWidget->imagePlaneSlices(true);
        m_vtkWidget->resetImagePlaneSlices();
    }
    else
    {
        m_vtkWidget->imagePlaneSlices(false);
    }
}

void MainWindow::on_checkBox_defectSurface_stateChanged(int arg1)
{
    if (arg1 == Qt::Checked) {
        m_vtkWidget->createDefectSurface();
    } else {
        m_vtkWidget->hideDefectSurface();
    }
}

void MainWindow::on_checkBox_selectAscanPt_stateChanged(int arg1)
{
    m_vtkWidget->setPickAscanMode(arg1 == Qt::Checked);
}


//void MainWindow::on_pushButton_slicesReset_clicked()
//{
//    if(ui->pushButton_slicesReset->isEnabled())
//    {
//        m_vtkWidget->resetImagePlaneSlices();
//    }
//}

void MainWindow::on_pBtn_saveVtkFile_clicked()
{
    // 保存含有缺陷的CScan.dat
    //    m_vtkWidget->create_Simulated_CScan();
    m_vtkWidget->create_Simulated_CScan_many();
    //    m_vtkWidget->create_Simulated_CScan_impact();
}



#pragma endregion }


//************************ Test模块，包括大曲率、语言识别模块
#pragma region 选项卡-Test {

void MainWindow::on_pushButton_clicked()
{
    // 按钮：更新扫描显示
    //  模拟每点一次推进一个点，走完一圈回到起点
    static unsigned int j = 0;                                    // int → unsigned，与接口一致

    const unsigned int total = m_scanShowWidget->totalPoints();
    if(total == 0)                                               // 扫查网格还没建（未打开扫查窗口）
    {
        qDebug() << QStringLiteral("扫描网格尚未建立，忽略本次点击");
        return;
    }

    m_scanShowWidget->updateScanPoint(j);
    m_scanShowWidget->updateScanImageActor(j);

    j = (j + 1) % total;                                         // 回绕，避免无限增长
}


// 大曲率src文件处理
void MainWindow::on_pBtn_openSrcDatFile_clicked()
{
    QString srcFileName;
    QString datFileName;
    QString result = QStringLiteral("后处理文件为：\n");

    QStringList fileNames = QFileDialog::getOpenFileNames(this,
                                                          QStringLiteral("打开src文件和dat文件"),
                                                          QDir::currentPath(),
                                                          QStringLiteral("src文件和dat文件 (*.src *.dat)")
                                                          );

    if(fileNames.size() %2 != 0)
    {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("必须选择成对的src和dat文件！"));
        return;
    }
    else
    {
        foreach (const QString &fileName, fileNames)
        {
            QFileInfo fileInfo(fileName);
            QString suffix = fileInfo.suffix().toLower();

            if(suffix == "src")
            {
                srcFileName = fileName;
                m_largeCurvature->postProcess_src(srcFileName);
            }
            else if(suffix == "dat")
            {
                datFileName = fileName;
                m_largeCurvature->postProcess_dat(datFileName);
            }
            else
            {
                QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请选择正确的src文件和dat文件！"));
                return;
            }

            result += fileInfo.absoluteFilePath() + "\n";
        }
    }

    QMessageBox::information(this, QStringLiteral("后处理"), result);
}

// 语音识别模块
void MainWindow::on_pushButton_AudioInput_toggled(bool checked)
{
    if (checked) // 按钮按下
    {
        if (!m_audioCapture->startRecording())
        {
            // 启动失败，将按钮弹起恢复原状态
            ui->pushButton_AudioInput->blockSignals(true);
            ui->pushButton_AudioInput->setChecked(false);
            ui->pushButton_AudioInput->blockSignals(false);
        }
    }
    else // 按钮弹起
    {
        m_audioCapture->stopRecording();  // 内部触发 recordingFinished 信号
    }
}

void MainWindow::_setupAudioCapture()
{
    m_audioCapture = new AudioCapture(this);

    // 录音正常结束时：保存数据 + 同步按钮
    connect(m_audioCapture, &AudioCapture::recordingFinished, this, [this]()
    {
        QByteArray pcmData = m_audioCapture->getRecordedData();
        if (pcmData.isEmpty())
        {
            qWarning() << QStringLiteral("录音数据为空");
            return;
        }

        // 保存 WAV 文件
        QString filePath = QCoreApplication::applicationDirPath() + "/"
                + QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss") + ".wav";
        if (!AudioCapture::saveToWavFile(pcmData, filePath, m_audioCapture->format()))
            qWarning() << QStringLiteral("保存 WAV 文件失败:") << filePath;
        else
            qDebug() << QStringLiteral("录音已保存:") << filePath;

        // 同步按钮状态
        ui->pushButton_AudioInput->blockSignals(true);
        ui->pushButton_AudioInput->setChecked(false);
        ui->pushButton_AudioInput->blockSignals(false);
    });

    // 错误提示
    connect(m_audioCapture, &AudioCapture::error, this, [](const QString &msg)
    {
        qWarning() << QStringLiteral("音频采集错误:") << msg;
    });
}

#pragma endregion }


//************************ 记录AScan波形模块
#pragma region 记录AScan波形到csv和nde模块 {

void MainWindow::on_btnSaveImg_clicked()
{
    if(isOpened)
        ui->plot->savePng ("./Img_"+QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".png", 1920, 1080, 1, 96);
}

void MainWindow::on_btnSaveOne_clicked()
{
    // bug #22: 设备未打开/已关闭时，m_controller==nullptr，而按钮可能仍处于enabled
    if (!m_controller || !m_controller->m_worker)
        return;

    // 如果未在AScan工作状态
    if (m_controller->m_worker->getState() == UltraWorker::State::Stopped)
        return;

    QFile file(QCoreApplication::applicationDirPath() +
               "/AScan_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".csv");
    if (!file.open(QFile::WriteOnly | QFile::Truncate))
        return;

    QTextStream out(&file);
    const QVector<double> values = this->_getCurrentWaveformValues();
    for (double v : values)
        out << v << "\n";
    file.close();
}

void MainWindow::on_btnSaveMany_toggled(bool checked)
{
    if (checked)
    {
#if 1
        // 首先检查当前是否已选中工件
        if (m_currentSpecimenFields.isEmpty())
        {
            QMessageBox::warning(this, tr("记录失败"), tr("请先通过“工件库”选择一个工件！"));
            // 复位按钮
            ui->btnSaveMany->blockSignals(true);
            ui->btnSaveMany->setChecked(false);
            ui->btnSaveMany->blockSignals(false);
            return;
        }
#endif

        double durationSec = ui->doubleSpinBox_nSec->value();
        if (durationSec <= 0.0)
        {
            // 无效时长，复位按钮
            ui->btnSaveMany->blockSignals(true);
            ui->btnSaveMany->setChecked(false);
            ui->btnSaveMany->blockSignals(false);
            return;
        }

        // 记录总帧数：8、16、32……
        int freqHz = ui->spinBox_frameFreq->value();    // 10Hz
        m_manyFrameFreq = qMax(1, freqHz);              // bug #16
        int rawFrames = qCeil(durationSec * freqHz);
        if(rawFrames <= 8)
        {
            m_manyTotalRecords = 8;
        }
        else
        {
            int power = 8;
            while (power < rawFrames)
                power <<= 1;   // 乘2
            m_manyTotalRecords = power;
        }
        m_manyRecordedCount = 0;

        // 在按钮上启动倒计时显示
        ui->btnSaveMany->setText("3");                              // 初始显示3
        ui->btnSaveMany->setStyleSheet("QPushButton { font-size: 24px; font-weight: bold; }");
        m_countdownDisplayTimer->setProperty("secondsLeft", 2);        // 下一次显示2
        m_countdownDisplayTimer->start();                              // 每秒更新
    }
    else
    {
        // 按钮弹起：停止倒计时或记录
        if (m_countdownDisplayTimer->isActive())
        {
            m_countdownDisplayTimer->stop();
            ui->btnSaveMany->setText("");          // 恢复图标
            ui->btnSaveMany->setStyleSheet("");    // 恢复默认样式
        }
        if (m_manyRecording)
            this->_stopManyRecording();
    }
}

void MainWindow::_setRecordingTimer()
{    
    // 记录定时器
    m_manyRecordTimer = new QTimer(this);
    connect(m_manyRecordTimer, &QTimer::timeout, this, &MainWindow::_writeOneWaveToBuffer);

#if 1
    // 倒计时显示定时器
    m_countdownDisplayTimer = new QTimer(this);
    m_countdownDisplayTimer->setInterval(1000);
    connect(m_countdownDisplayTimer, &QTimer::timeout, this, [this]()
    {
        int secondsLeft = m_countdownDisplayTimer->property("secondsLeft").toInt();
        if (secondsLeft > 0)
        {
            // 更新按钮文字
            ui->btnSaveMany->setText(QString::number(secondsLeft));
            m_countdownDisplayTimer->setProperty("secondsLeft", secondsLeft - 1);
        }
        else
        {
            // 倒计时结束，恢复按钮样式，并开始实际记录
            m_countdownDisplayTimer->stop();
            ui->btnSaveMany->setText("");               // 恢复图标
            ui->btnSaveMany->setStyleSheet("");         // 恢复默认样式
            this->_startManyRecording();                   // 开始记录
        }
    });
#endif

    m_manyRecording    = false;
    m_manyTotalRecords = 0;
    m_manyRecordedCount = 0;
}

void MainWindow::_startManyRecording()
{
    m_waveBuffer.clear();          // 清空缓存
    m_manyRecording = true;
    //    m_manyRecordTimer->start(100); // 每100ms采集一条波形
    m_manyRecordTimer->start(qMax(1, qRound(1000.0 / m_manyFrameFreq)));    // bug #16
}

void MainWindow::_stopManyRecording()
{
    if (!m_manyRecording) return;

    m_manyRecordTimer->stop();
    m_manyRecording = false;

    if (m_waveBuffer.isEmpty())
    {
        // 没有数据，直接恢复按钮状态
        ui->btnSaveMany->blockSignals(true);
        ui->btnSaveMany->setChecked(false);
        ui->btnSaveMany->blockSignals(false);
        return;
    }

    QString dataDir = QCoreApplication::applicationDirPath() + "/data";
    QDir dir(dataDir);
    if (!dir.exists())
    {
        dir.mkpath(".");   // 递归创建
    }

    /**** {纤维类型}_{基体类型}_{结构}_{检测方法}_{缺陷类型}_{型号}_{时间戳}.nde
        纤维类型
            CF  碳纤维
            GF  玻璃纤维，石英纤维
            BF  硼纤维Boron
            AF  芳纶纤维Aramid
            C/SiC   碳/碳化硅
        基体类型
            EP  环氧Epoxy
            BMI 双马BMI
            PI  聚酰亚胺Polyimide
            TP  热塑Thermoplastic （PEEK PPS）
            SiC 碳化硅
        结构
            Plate   平板（RTM、RFI）
            Taper   变厚度平板
            RZone   R区
            BondPP  板板胶接Plate-Plate bonding
            BondSC  板芯胶接Skin-Core bonding
            Hybrid  混杂铺层
        检测方法
            WRUT   水耦合反射水膜/水浸单探头water
            WPUT   水穿透
            DBUT  延迟块耦合单探头Delay block
            PAUT  相控阵
            AUT  空耦AirUT
            LUT  激光LaserUT
        缺陷类型
            OK      好区
            Dl      分层Delamination
            Db      脱粘Debonding
            Po      孔隙Porosity
            Vo      气孔Void
            In      夹杂Inclusion
            Fb      纤维相关Fiber-related，纤维屈曲，纤维褶皱
            Rs      树脂相关Resin-related，富脂，贫胶
            Cp      耦合不良Coupling-related, 探头耦合不充分、水膜异常等）
            Uc      不可识别Unclassified
    */
#if 1
    //    // 检查是否已选中工件
    //    if (m_currentSpecimenFields.isEmpty())
    //    {
    //        QMessageBox::warning(this, tr("记录失败"), tr("请先通过“工件库”选择一个工件！"));
    //        // 恢复按钮状态
    //        ui->btnSaveMany->blockSignals(true);
    //        ui->btnSaveMany->setChecked(false);
    //        ui->btnSaveMany->blockSignals(false);
    //        return;
    //    }

    // 从当前工件中读取字段
    QString fiber      = m_currentSpecimenFields.value("fiber").toString();
    QString matrix     = m_currentSpecimenFields.value("matrix").toString();
    QString structure  = m_currentSpecimenFields.value("structure").toString();
    QString method     = m_currentSpecimenFields.value("method").toString();
    QString defectType = m_currentSpecimenFields.value("defectType").toString();
    QString code       = m_currentSpecimenFields.value("code").toString();

    // 检查必要字段是否完整
    if (fiber.isEmpty() || matrix.isEmpty() || structure.isEmpty() ||
            method.isEmpty() || defectType.isEmpty() || code.isEmpty())
    {
        QMessageBox::warning(this, tr("记录失败"), tr("当前工件信息不完整，请检查工件库！"));
        // 恢复按钮状态
        ui->btnSaveMany->blockSignals(true);
        ui->btnSaveMany->setChecked(false);
        ui->btnSaveMany->blockSignals(false);
        return;
    }

    // 处理文件名中的非法字符（例如 C/SiC 中的 '/'）
    auto sanitize = [](const QString &str) -> QString {
        QString safe = str;
        safe.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
        return safe;
    };
    QString safeFiber      = sanitize(fiber);
    QString safeMatrix     = sanitize(matrix);
    QString safeStructure  = sanitize(structure);
    QString safeMethod     = sanitize(method);
    QString safeDefectType = sanitize(defectType);
    QString safeCode       = sanitize(code);


#else
    QString fiber, matrix, structure, method, defectType, code;
    if (!m_currentSpecimenFields.isEmpty())
    {
        fiber      = m_currentSpecimenFields.value("fiber").toString("CF");
        matrix     = m_currentSpecimenFields.value("matrix").toString("EP");
        structure  = m_currentSpecimenFields.value("structure").toString("Plate");
        method     = m_currentSpecimenFields.value("method").toString("WRUT");
        defectType = m_currentSpecimenFields.value("defectType").toString("Dl");
        code       = m_currentSpecimenFields.value("code").toString("Z109");
    }
    else
    {
        fiber      = "CF";
        matrix     = "EP";
        structure  = "Plate";
        method     = "WRUT";
        defectType = "Dl";
        code       = "Z109";
    }

#endif

    QString timeStamp   = QDateTime::currentDateTime().toString("yyyyMMddHHmmss");
    QString baseName    = dataDir  + "/"
            + fiber + "_"
            + matrix + "_"
            + structure + "_"
            + method + "_"
            + defectType + "_"
            + code + "-"
            + timeStamp;


    // 保存为 CSV 文件
    this->_saveManyToCSV(m_waveBuffer, baseName);

    // 保存为 NDE (HDF5) 文件
    this->_saveManyToNDE(m_waveBuffer, baseName);

    // 设置label_info
    QString fullText = QStringLiteral("保存至:%1.csv/nde").arg(baseName);
    QFontMetrics fm(ui->label_info->font());
    int labelWidth = ui->label_info->width() - 4;
    QString elidedText = fm.elidedText(fullText, Qt::ElideMiddle, labelWidth);
    ui->label_info->setText(elidedText);
    ui->label_info->setToolTip(fullText);

    // 恢复按钮状态
    ui->btnSaveMany->blockSignals(true);
    ui->btnSaveMany->setChecked(false);
    ui->btnSaveMany->blockSignals(false);
}

QVector<double> MainWindow::_getCurrentWaveformValues() const
{
    QVector<double> values;
    QSharedPointer<QCPGraphDataContainer> data = ui->plot->graph(0)->data();
    if (data->isEmpty())
        return values;

    // 判断是否启用闸门过滤
    bool useGate = false;
    double gateLow = 0.0, gateHigh = 0.0;
    if (ui->checkBox_Twave->isChecked() && m_Twave)
    {
        QCPItemPosition *startPos = m_Twave->start;
        QCPItemPosition *endPos   = m_Twave->end;
        if (startPos && endPos)
        {
            gateLow  = startPos->key();
            gateHigh = endPos->key();
            if (gateLow > gateHigh)
                std::swap(gateLow, gateHigh);
            useGate = true;
        }
    }

    // 遍历数据点，按条件提取 value
    for (int i = 0; i < data->size(); ++i)
    {
        auto it = data->at(i);
        if (!useGate || (it->key >= gateLow && it->key <= gateHigh))
        {
            values.append(it->value);
        }
    }
    return values;
}

void MainWindow::_writeOneWaveToBuffer()
{
    if (!m_manyRecording)
        return;

    if (m_manyRecordedCount >= m_manyTotalRecords)
    {
        this->_stopManyRecording();
        return;
    }

    // 调用公共函数获取当前波形数据（闸门过滤已内置）
    QVector<double> wave = this->_getCurrentWaveformValues();
    if (wave.isEmpty())
    {
        // 无有效数据，可跳过不记录
        return;
    }
    m_waveBuffer.append(wave);
    m_manyRecordedCount++;
}

void MainWindow::_saveManyToCSV(const QVector<QVector<double> > &waves, const QString& baseFileName) const
{
    if (waves.isEmpty()) return;

    const int rows = waves.first().size();  // bug #15: 帧长度一样
    const int cols = waves.size();

    QString base = baseFileName.isEmpty()
            ? QCoreApplication::applicationDirPath() + "/MultiAScan_" +
              QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")
            : baseFileName;

    QString fileName = base + ".csv";

    QFile file(fileName);
    if (!file.open(QFile::WriteOnly | QFile::Truncate))
    {
        qWarning() << QStringLiteral("无法创建CSV文件:") << fileName;
        return;
    }
    QTextStream out(&file);

    for (int i = 0; i < rows; ++i)
    {
        for (int j = 0; j < cols; ++j)
        {
            if (j != 0) out << ",";
            out << waves[j][i];
        }
        out << "\n";
    }
    file.close();

    //    qDebug() << QStringLiteral("CSV保存完成，共%1条波形，每列%2个点").arg(cols).arg(rows);
}

void MainWindow::_saveManyToNDE(const QVector<QVector<double> > &waves, const QString& baseFileName) const
{
    if (waves.isEmpty()) return;

    const int numFrames = waves.size();
    const int numPoints = waves.first().size();

    // 获取可执行文件所在目录（JSON 文件应与 exe 同目录）
    QString exeDir = QCoreApplication::applicationDirPath();    // FIXME: json没放在可执行目录中
    //    QString exeDir = "E:/MyCode/QtCode/Aaron_BAK/AaronUSD_ai";
    QString propPath = exeDir + "/config/properties_ut_ascans.json";    // TODO: json验证没做
    QString setupPath = exeDir + "/config/setup_ut_ascans.json";

    // ---------- 1. 读取 Properties 模板 ----------
    QFile propFile(propPath);
    if (!propFile.open(QIODevice::ReadOnly))
    {
        qWarning() << "Cannot open" << propPath;
        return;
    }
    QJsonParseError err;
    QJsonObject properties = QJsonDocument::fromJson(propFile.readAll(), &err).object();
    propFile.close();
    if (err.error != QJsonParseError::NoError)
    {
        qWarning() << "Properties JSON parse error:" << err.errorString();
        return;
    }

    // 动态设置时间（北京时间，ISO8601）
    QDateTime now = QDateTime::currentDateTime().toTimeZone(QTimeZone("Asia/Shanghai"));
    QJsonObject fileObj = properties["file"].toObject();
    fileObj["creationDate"] = now.toString(Qt::ISODate);
    fileObj["modificationDate"] = now.addSecs(3600).toString(Qt::ISODate); // 修改时间晚1小时
    properties["file"] = fileObj;

    // ---------- 2. 读取 Setup 模板 ----------
    QFile setupFile(setupPath);
    if (!setupFile.open(QIODevice::ReadOnly)) {
        qWarning() << "Cannot open" << setupPath;
        return;
    }
    QJsonObject setup = QJsonDocument::fromJson(setupFile.readAll(), &err).object();
    setupFile.close();
    if (err.error != QJsonParseError::NoError) {
        qWarning() << "Setup JSON parse error:" << err.errorString();
        return;
    }

    // ---------- 3. 根据实际采集数据更新 Setup 中的动态字段 ----------
    // 3.1 更新数据集维度（UCoordinate 和 Ultrasound）
    QJsonArray groups = setup["groups"].toArray();
    if (!groups.isEmpty()) {
        QJsonObject group0 = groups[0].toObject();
        QJsonArray datasets = group0["datasets"].toArray();
        if (!datasets.isEmpty()) {
            QJsonObject ds0 = datasets[0].toObject();
            QJsonArray dims = ds0["dimensions"].toArray();
            if (dims.size() >= 1) {
                QJsonObject u = dims[0].toObject();
                u["quantity"] = numFrames;
                dims[0] = u;
            }
            if (dims.size() >= 3) {
                QJsonObject ultra = dims[2].toObject();
                ultra["quantity"] = numPoints;
                dims[2] = ultra;
            }
            ds0["dimensions"] = dims;
            datasets[0] = ds0;
            group0["datasets"] = datasets;

            // 3.2 更新 processes 中的 ascanLength（根据 digitizingFrequency）
            QJsonArray processes = group0["processes"].toArray();
            if (!processes.isEmpty()) {
                QJsonObject proc0 = processes[0].toObject();
                QJsonObject us = proc0["ultrasonicConventional"].toObject();
                double digitFreq = us["digitizingFrequency"].toDouble(80e6); // 从 Setup 中读取
                QJsonArray beams = us["beams"].toArray();
                if (!beams.isEmpty()) {
                    QJsonObject beam0 = beams[0].toObject();
                    beam0["ascanLength"] = static_cast<double>(numPoints) / digitFreq;
                    beams[0] = beam0;
                }
                us["beams"] = beams;
                proc0["ultrasonicConventional"] = us;
                processes[0] = proc0;
                group0["processes"] = processes;
            }
        }
        groups[0] = group0;
        setup["groups"] = groups;
    }


    // 3.3 更新 acquisitionRate（从界面控件获取）
    QJsonArray acqUnits = setup["acquisitionUnits"].toArray();
    if (!acqUnits.isEmpty()) {
        QJsonObject unit0 = acqUnits[0].toObject();
        unit0["acquisitionRate"] = static_cast<double>(/*ui->spinBox_Hz->value()*/10);
        acqUnits[0] = unit0;
        setup["acquisitionUnits"] = acqUnits;
    }


    // ---------- 4. 生成 NDE 文件路径 ----------
    QString base = baseFileName.isEmpty()
            ? exeDir + "/MultiAScan_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")
            : baseFileName;
    QString fileName = base + ".nde";

    try {
        // ---------- 5. 写入 HDF5 ----------
        H5::H5File file(fileName.toUtf8().constData(), H5F_ACC_TRUNC);

        // 5.1 写入 Properties
        std::string propsStr = QJsonDocument(properties).toJson(QJsonDocument::Indented).toStdString();
        size_t len = propsStr.size();                 // 不含末尾 '\0' 的字符数
        H5::StrType strType(H5::PredType::C_S1, len); // 固定长度
        strType.setCset(H5T_CSET_UTF8);
        H5::DataSpace propsScalar;
        H5::DataSet ds = file.createDataSet("Properties", strType, propsScalar);
        ds.write(propsStr.c_str(), strType);          // 必须用 c_str()，且长度恰好匹配


        // 5.2 写入 Public/Setup
        H5::Group publicGroup = file.createGroup("Public");
        std::string setupStr = QJsonDocument(setup).toJson(QJsonDocument::Indented).toStdString();
        size_t setupLen = setupStr.size();
        H5::StrType setupStrType(H5::PredType::C_S1, setupLen);
        setupStrType.setCset(H5T_CSET_UTF8);
        H5::DataSpace publicScalar;
        H5::DataSet dsSetup = publicGroup.createDataSet("Setup", setupStrType, publicScalar);
        dsSetup.write(setupStr.c_str(), setupStrType);

        // 5.3 写入 AScanAmplitude
        {
            // 将 QVector<QVector<double>> 转换为连续的 float 数组
            std::vector<float> buffer(numFrames * numPoints);
            for (int i = 0; i < numFrames; ++i) {
                const QVector<double>& frame = waves[i];
                for (int j = 0; j < numPoints; ++j) {
                    buffer[i * numPoints + j] = static_cast<float>(frame[j]);
                }
            }

            // 创建父组结构：Public -> Groups -> 0 -> Datasets
            H5::Group groupsGroup = publicGroup.createGroup("Groups");
            H5::Group group0 = groupsGroup.createGroup("0");
            H5::Group datasetsGroup = group0.createGroup("Datasets");

            // 定义三维数据空间：帧数 x 1 x 采样点数
            hsize_t dims[3] = {static_cast<hsize_t>(numFrames), 1, static_cast<hsize_t>(numPoints)};
            H5::DataSpace dataspace(3, dims);
            H5::DataSet dataset = datasetsGroup.createDataSet("0-AScanAmplitude",
                                                              H5::PredType::NATIVE_FLOAT, dataspace);
            dataset.write(buffer.data(), H5::PredType::NATIVE_FLOAT);
        }

#if 0
        // ---------- 6. 写入 Private 标签 ----------
        H5::Group privateGroup = file.createGroup("Private");

        // Private/FrameLabels: 逐帧标签（全部 -1 表示未标注）
        {
            std::vector<int> labels(numFrames, -1);
            hsize_t labelDim = numFrames;
            H5::DataSpace labelSpace(1, &labelDim);
            H5::DataSet labelDs = privateGroup.createDataSet("FrameLabels", H5::PredType::NATIVE_INT, labelSpace);
            labelDs.write(labels.data(), H5::PredType::NATIVE_INT);
        }

        // Private/GlobalLabel: 全局标签（包含采集参数等信息）
        {
            QJsonObject global;
            global["description"] = "Handheld manual scan";
            // 使用工件库中的材料信息
            global["fiber"]      = m_currentSpecimenFields.value("fiber").toString();
            global["fiberGrade"] = m_currentSpecimenFields.value("fiberGrade").toString();   // 增强体牌号
            global["matrix"]     = m_currentSpecimenFields.value("matrix").toString();
            global["matrixGrade"]= m_currentSpecimenFields.value("matrixGrade").toString();  // 基体牌号
            global["structure"]  = m_currentSpecimenFields.value("structure").toString();
            global["method"]     = m_currentSpecimenFields.value("method").toString();
            global["defectType"] = m_currentSpecimenFields.value("defectType").toString();
            global["code"]       = m_currentSpecimenFields.value("code").toString();
            global["probe_type"] = "5MHz water-bag focused";   // 可根据实际探头修改
            global["defect"]     = false;                       // 默认无缺陷
            global["frameFreq"]  = ui->spinBox_frameFreq->value(); // 从界面读取实际值

            std::string globalStr = QJsonDocument(global).toJson(QJsonDocument::Indented).toStdString();
            size_t globalLen = globalStr.size();
            H5::StrType globalStrType(0, H5T_VARIABLE);        // 变长 UTF-8
            globalStrType.setCset(H5T_CSET_UTF8);
            H5::DataSpace scalar;
            H5::DataSet globalDs = privateGroup.createDataSet("GlobalLabel", globalStrType, scalar);
            const char* pGlobal = globalStr.c_str();
            globalDs.write(&pGlobal, globalStrType);
        }
#else
        // ---------- 6. 写入 Private 标签 ----------
        H5::Group privateGroup = file.createGroup("Private");

        // 逐帧标签（全部 -1 表示未标注）
        {
            std::vector<int> labels(numFrames, -1);
            hsize_t labelDim = numFrames;
            H5::DataSpace labelSpace(1, &labelDim);
            H5::DataSet labelDs = privateGroup.createDataSet("FrameLabels",
                                                             H5::PredType::NATIVE_INT, labelSpace);
            labelDs.write(labels.data(), H5::PredType::NATIVE_INT);
        }

        // ---- 材料标签 MaterialInfo ----
        {
            QJsonObject material;
            material["fiber"]       = m_currentSpecimenFields.value("fiber").toString();
            material["fiberGrade"]  = m_currentSpecimenFields.value("fiberGrade").toString();
            material["matrix"]      = m_currentSpecimenFields.value("matrix").toString();
            material["matrixGrade"] = m_currentSpecimenFields.value("matrixGrade").toString();

            std::string materialStr = QJsonDocument(material).toJson(QJsonDocument::Indented).toStdString();
            H5::StrType varStr(0, H5T_VARIABLE);
            varStr.setCset(H5T_CSET_UTF8);
            H5::DataSpace scalar;
            H5::DataSet matDs = privateGroup.createDataSet("MaterialInfo", varStr, scalar);
            const char* pMat = materialStr.c_str();
            matDs.write(&pMat, varStr);
        }

        // ---- 全局标签 GlobalLabel ----
        {
            QJsonObject global;
            global["description"]  = "Handheld manual scan";
            global["method"]       = m_currentSpecimenFields.value("method").toString();
            global["defectType"]   = m_currentSpecimenFields.value("defectType").toString();
            global["probe_type"]   = "5MHz water-bag focused";   // 可替换为实际探头
            global["defect"]       = false;
            global["frameFreq"]    = ui->spinBox_frameFreq->value();
            global["structure"]   = m_currentSpecimenFields.value("structure").toString();
            global["code"]        = m_currentSpecimenFields.value("code").toString();

            std::string globalStr = QJsonDocument(global).toJson(QJsonDocument::Indented).toStdString();
            H5::StrType varStr(0, H5T_VARIABLE);
            varStr.setCset(H5T_CSET_UTF8);
            H5::DataSpace scalar;
            H5::DataSet globalDs = privateGroup.createDataSet("GlobalLabel", varStr, scalar);
            const char* pGlobal = globalStr.c_str();
            globalDs.write(&pGlobal, varStr);
        }
#endif

        qDebug() << "NDE file saved:" << fileName;

    } catch (const H5::Exception& e) {
        qWarning() << "HDF5 error:" << e.getCDetailMsg();
    } catch (const std::exception& e) {
        qWarning() << "Error saving NDE:" << e.what();
    }
}

#pragma endregion }


//************************ 工件信息处理模块
#pragma region 工件信息处理模块{
void MainWindow::_setupSpeciments()
{
    QString dataDir = QCoreApplication::applicationDirPath() + "/data";
    QFile file(dataDir + "/specimens.json");
    if (file.open(QIODevice::ReadOnly))
    {
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        QJsonObject root = doc.object();
        m_currentSpecimenName = root.value("lastUsed").toString();
        file.close();
        if (!m_currentSpecimenName.isEmpty())
        {
            m_currentSpecimenFields = SpecimenDialog::loadSpecimenByName(dataDir, m_currentSpecimenName);
            if (m_currentSpecimenFields.isEmpty())
            {
                m_currentSpecimenName.clear(); // 名称存在但数据被删？清零
            }
        }
    }
}

void MainWindow::on_btnSpecimens_clicked()
{
    QString dataDir = QCoreApplication::applicationDirPath() + "/data";
    QDir().mkpath(dataDir);

    SpecimenDialog dlg(dataDir, this);
    if (dlg.exec() == QDialog::Accepted)
    {
        m_currentSpecimenName = dlg.selectedName();
        m_currentSpecimenFields = dlg.currentSpecimen();
    }
}


#pragma endregion }


//************************ 孔隙率评估模块
#pragma region 孔隙率评估模块 {

int MainWindow::poroMaterialCount() const
{
    return m_poroMaterials.size();
}

PoroMaterial MainWindow::poroMaterialAt(int i) const
{
    return (i >= 0 && i < m_poroMaterials.size()) ?
                m_poroMaterials.at(i) : PoroMaterial();
}

bool MainWindow::upsertPoroMaterial(const PoroMaterial& m, QString* why)
{
    // 曲线为空或交叉，拒绝入库
    if(!m.validate(why))
    {
        qWarning() << QStringLiteral("材料库：拒绝入库") << m.name
                   << (why ? *why : QString());
        return false;
    }

    // 覆盖孔隙率曲线
    for(int i = 0; i < m_poroMaterials.size(); ++i)
    {
        if(m_poroMaterials[i].name == m.name)
        {
            m_poroMaterials[i] = m;
            PoroLib::save(m_poroMaterials);
            return true;
        }
    }

    // 新建孔隙率曲线
    m_poroMaterials.append(m);
    PoroLib::save(m_poroMaterials);
    return true;
}

bool MainWindow::removePoroMaterial(const QString &name)
{
    for(int i = 0; i < m_poroMaterials.size(); ++i)
    {
        if(m_poroMaterials[i].name != name) continue;

        // 内置材料不能删：下次 load() 会按 name 自动补回来
        if(m_poroMaterials[i].builtin) return false;

        const PoroMaterial removed = m_poroMaterials.takeAt(i);

        // 写盘失败则回滚内存
        if(!PoroLib::save(m_poroMaterials))
        {
            m_poroMaterials.insert(i, removed);
            return false;
        }
        return true;
    }
    return false;
}

// 闸门内整流平滑包络的峰值（极性无关）
static bool gateEnvelopePeak(const QVector<double>& x,
                             const QVector<double>& y,
                             double lo, double hi,
                             double sampleFreq_MHz,
                             double& tPeak, double& aPeak)
{
    tPeak = 0.0;
    aPeak = 0.0;
    if(x.isEmpty() || x.size() != y.size()) return false;
    if(lo > hi) std::swap(lo, hi);

    // 找闸门索引范围
    int i0 = -1, i1 = -1;
    for(int i = 0; i < x.size(); ++i)
    {
        if(x[i] < lo || x[i] > hi) continue;
        if(i0 < 0) i0 = i;
        i1 = i;
    }
    if(i0 < 0 || i1 < i0) return false;

//    // 平滑半宽：约半个周期（按 5MHz 中心频率估算）
//    const int k = qBound(1, int(sampleFreq_MHz / 10.0), 16);
    // 平滑半宽：约半个周期；同时不超过闸门长度的 1/4
    const int gateLen = i1 - i0 + 1;
    int k = qBound(1, int(sampleFreq_MHz / 10.0), 16);
    k = qMin(k, qMax(1, gateLen / 4));

    auto envAt = [&](int i) -> double
    {
        const int a = qMax(i0, i - k);
        const int b = qMin(i1, i + k);
        double s = 0.0;
        for(int j = a; j <= b; ++j)
            s += qAbs(y[j]);
        return s / double(b - a + 1);
    };

//    double best = -1.0;
//    int bestIdx = -1;
//    for(int i = i0; i <= i1; ++i)
//    {
//        const double e = envAt(i);
//        if(e > best) { best = e; bestIdx = i; }
//    }
//    if(bestIdx < 0 || best <= 0.0) return false;
    // 先求全局最大，作为阈值参考
    double best = 0.0;
    for(int i = i0; i <= i1; ++i)
        best = qMax(best, envAt(i));
    if(best <= 0.0) return false;

    // 从左侧开始，找第一个超过 40% 全局最大的包络瓣
    const double th = 0.4 * best;
    int start = -1;
    for(int i = i0; i <= i1; ++i)
    {
        if(envAt(i) >= th) { start = i; break; }
    }
    if(start < 0) return false;

    // 在第一个瓣内找局部最大，而不是全局最大
    int bestIdx = start;
    for(int i = start; i <= i1 && envAt(i) >= th; ++i)
    {
        if(envAt(i) > envAt(bestIdx))
            bestIdx = i;
    }

    // 三点抛物线插值，减小采样点跳变
    double off = 0.0;
    if(bestIdx > i0 && bestIdx < i1)
    {
        const double e0 = envAt(bestIdx - 1);
        const double e1 = best;
        const double e2 = envAt(bestIdx + 1);
        const double den = e0 - 2.0 * e1 + e2;
        if(qAbs(den) > 1e-12)
            off = 0.5 * (e0 - e2) / den;
        off = qBound(-0.5, off, 0.5);
    }

    const double dt = (x.size() > 1) ? (x[1] - x[0]) : 0.0;
    tPeak = x[bestIdx] + off * dt;
    aPeak = best;
    return true;
}

bool MainWindow::poroTimeDiff(double &dt_us) const
{
    dt_us = 0.0;

    // 界波/底波闸门未勾选时，不再取值
    if(!ui->checkBox_Fwave->isChecked() || !ui->checkBox_Bwave->isChecked())
        return false;

    if(!m_controller || !m_controller->m_worker ||
            !m_controller->m_worker->m_ultrasonic)
        return false;

    QCPGraph* g = ui->plot->graph(0);
    if(!g || !m_Fwave || !m_Bwave) return false;

    const QSharedPointer<QCPGraphDataContainer> d = g->data();
    if(!d || d->isEmpty()) return false;

    const double fs = m_controller->m_worker->m_ultrasonic->getSampleFreq();

    QVector<double> xs, ys;
    xs.reserve(d->size());
    ys.reserve(d->size());
    for(auto it = d->constBegin(); it != d->constEnd(); ++it)
    {
        xs << it->key;
        ys << it->value;
    }

    auto peakTime = [&](WaveGate* gate, double& tOut) -> bool
    {
        if(!gate) return false;

        double lo = gate->start->key();
        double hi = gate->end->key();
        if(lo > hi) std::swap(lo, hi);

        double aPeak = 0.0;
        return gateEnvelopePeak(xs, ys, lo, hi, fs, tOut, aPeak);
    };

    double tF = 0.0, tB = 0.0;
    if(!peakTime(m_Fwave, tF) || !peakTime(m_Bwave, tB)) return false;
    if(tB <= tF) return false;

    dt_us = tB - tF;
    return true;
}

bool MainWindow::poroAttenuation(double &delta_dB, double &aF, double &aB) const
{
    delta_dB = 0.0;
    aF = 0.0;
    aB = 0.0;

    // 界波/底波闸门未勾选时，不再取值
    if(!ui->checkBox_Fwave->isChecked() || !ui->checkBox_Bwave->isChecked())
        return false;

    if(!m_controller || !m_controller->m_worker ||
            !m_controller->m_worker->m_ultrasonic)
        return false;

    QCPGraph* g = ui->plot->graph(0);
    if(!g || !m_Fwave || !m_Bwave) return false;

    const QSharedPointer<QCPGraphDataContainer> d = g->data();
    if(!d || d->isEmpty()) return false;

    const double fs = m_controller->m_worker->m_ultrasonic->getSampleFreq();

    QVector<double> xs, ys;
    xs.reserve(d->size());
    ys.reserve(d->size());
    for(auto it = d->constBegin(); it != d->constEnd(); ++it)
    {
        xs << it->key;
        ys << it->value;
    }

    auto peak = [&](WaveGate* gate, double& amp) -> bool
    {
        if(!gate) return false;

        double lo = gate->start->key();
        double hi = gate->end->key();
        if(lo > hi) std::swap(lo, hi);

        double tPeak = 0.0;
        return gateEnvelopePeak(xs, ys, lo, hi, fs, tPeak, amp);
    };

    if(!peak(m_Fwave, aF) || !peak(m_Bwave, aB)) return false;

    delta_dB = 20.0 * std::log10(aF / aB);
    return true;
}

void MainWindow::on_checkBox_porosity_stateChanged(int arg1)
{
    if(!m_porosityText) return;
    m_porosityText->setVisible(arg1 != 0);
    ui->plot->replot();
}

void MainWindow::on_pushButton_poroWizard_clicked()
{
    // 已经打开
    if(auto *w = findChild<PorosityWizard*>())
    {
        w->raise();
        w->activateWindow();
        return;
    }

    auto *wizard = new PorosityWizard(this, this);
    wizard->setAttribute(Qt::WA_DeleteOnClose);   // 关闭后自动 delete

    // 关闭向导窗口时，更新材料
    connect(wizard, &QDialog::accepted, this, [this, wizard]()
    {
        if(wizard->isLibMaterial()) return;

        PoroMaterial m;
        m.name       = wizard->materialName();
        m.builtin    = false;
        m.soundSpeed = wizard->soundSpeed();
        m.speedPts   = wizard->speedPts();

        m.basePts     = wizard->basePts();
        m.hasBaseline = !m.basePts.isEmpty();
        m.baseA       = wizard->baseA();
        m.baseB       = wizard->baseB();

        QString why;
        if(upsertPoroMaterial(m, &why))
        {
            QMessageBox::information(this, QStringLiteral("材料库"),
                                     QStringLiteral("已新增材料[%1]。").arg(m.name));
        }
        else
        {
            QMessageBox::information(this, QStringLiteral("未入库"),
                                     QStringLiteral("材料[%1]未入库：\n%2")
                                     .arg(m.name, why));
        }
    });

    wizard->show();
    wizard->raise();
    wizard->activateWindow();

}

void MainWindow::_setupPorosity()
{
    PoroLib::load(m_poroMaterials);
    qDebug() << QStringLiteral("孔隙率材料库已装载：")
             << m_poroMaterials.size() << QStringLiteral("套");
}

int MainWindow::_poroDefaultIndex() const
{
    for(int i = 0; i < m_poroMaterials.size(); ++i)
    {
        if(m_poroMaterials[i].useFormula)
            return i;
    }
    return -1;
}

// 输入整帧数据和闸门
//  x: 时间轴，us
//  y: 幅值轴，double，12位补码
//  gate: 闸门
//  tOut: 峰值所在的时刻，us
// 返回: 峰值幅值，max(y[i])
double MainWindow::_gatePeak(const QVector<double>& x, const QVector<double>& y,
                               WaveGate* gate, double* tOut) const
  {
      if(!gate)
          return 0.0;

      double lo = gate->start->key();
      double hi = gate->end->key();
      if(lo > hi)
          std::swap(lo, hi);

      const double fs =
          (m_controller && m_controller->m_worker && m_controller->m_worker->m_ultrasonic)
              ? m_controller->m_worker->m_ultrasonic->getSampleFreq() : 25.0;

      double tPeak = 0.0, aPeak = 0.0;
      if(!gateEnvelopePeak(x, y, lo, hi, fs, tPeak, aPeak))
          return 0.0;

      if(tOut)
          *tOut = tPeak;

      return aPeak;
  }

// 刷新qcp孔隙率数值
//  att: 相对衰减，20log(界波/底波)，dB
//  AF: 界波幅值
//  AB: 底波幅值
//  valid: 本帧是否有效，false显示--
void MainWindow::_updatePorosityDisplay(double att, double AF, double AB, bool valid)
{
    // qcp尚未创建
    if(!m_porosityText)
        return;

    // 孔隙复选框是否选中
    if(!ui->checkBox_porosity->isChecked())
    {
        m_porosityText->setVisible(false);
        return;
    }
    m_porosityText->setVisible(true);

//    const double FS = 2048.0;                       // 12位满量程
//    const double clipLevel = FS * 0.995;            // 实际最大值 2047
//    const bool clipped = (AF >= clipLevel || AB >= clipLevel);

//    // 第一行：孔隙率数值，%
//    QString p1 = valid ? QStringLiteral("孔隙率：%1%").arg(m_poroSmooth, 0, 'f', 2)
//                       : QStringLiteral("孔隙率：--");
//    if(valid && clipped)
//        p1 += QStringLiteral("（限幅）");

    const double FS = 2048.0;                       // 12位满量程
    const double enterLevel = FS * 0.995;           // ≈2037.8，进入超量程
    const double exitLevel  = FS * 0.97;            // ≈1986.6，退岀超量程

    // 回差：防止幅值在阈值附近时红/绿反复切换
    if(AF >= enterLevel || AB >= enterLevel)
        m_poroClipLatch = true;
    else if(AF < exitLevel && AB < exitLevel)
        m_poroClipLatch = false;

    const bool clipped = m_poroClipLatch;

    // 超量程：文字变红；正常：恢复波形绿色
    m_porosityText->setColor(clipped ? QColor(255, 0, 0) : line_colors[0]);

    // 第一行：孔隙率数值，%
    QString p1 = valid ? QStringLiteral("孔隙率：%1%").arg(m_poroSmooth, 0, 'f', 2)
                       : QStringLiteral("孔隙率：--");

    // 第二行：相对衰减，ΔdB
    m_porosityText->setText(
                p1 + QStringLiteral("\nΔ：%1dB").arg(att, 0, 'f', 2));
}


#pragma endregion }



//************************ AI缺陷评估模型
#pragma region AI缺陷评估模型 {

namespace{

/*
 * E:\MyCode\QtCode\Aaron_BAK\build-AaronUSD_ai-Desktop_Qt_5_14_2_MSVC2017_64bit-Release\release\
   E:\MyCode\QtCode\Aaron_BAK\build-AaronUSD_ai-Desktop_Qt_5_14_2_MSVC2017_64bit-Release\release\config\settings.ini
 */
QString resolveAiModelDir()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    QSettings s(appDir + "/config/settings.ini", QSettings::IniFormat);
    const QString configured = s.value(QStringLiteral("AI/MODEL_DIR")).toString().trimmed();

    // 1.从exe目录的settings.ini文件中，读出models所在的目录
    QStringList candidates;
    if(!configured.isEmpty())
    {
        // settings.ini中[AI/MODEL_DIR]有值
        QDir d(configured);
        candidates << ( d.isAbsolute() ?
                            configured : QDir(appDir).filePath(configured));
    }

    // 2.settings.ini中的[AI/MODEL_DIR]有值是空的，在exe目录附近乱找
    candidates << QDir(appDir).filePath(QStringLiteral("ai_models"))
               << QDir(appDir).filePath(QStringLiteral("../../AaronUSD_ai/ai_models"))
               << QDir(appDir).filePath(QStringLiteral("../AaronUSD_ai/ai_models"));

    for(const QString &c : candidates)
    {
        if(QFile::exists(QDir(c).filePath(QStringLiteral("models.json"))))
        {
            return QDir(c).absolutePath();
        }
    }

    return QString();
}
}

void MainWindow::_setupAiService()
{
    m_onnxModels = std::make_shared<OnnxModels>();

    QSettings s(QCoreApplication::applicationDirPath() + "/config/settings.ini", QSettings::IniFormat);
    const int interval = s.value(QStringLiteral("AI/PREDICT_INTERVAL_MS"), 1000).toInt();

    QString err;
    const QString dir = resolveAiModelDir();

    // 加载models
    if (!dir.isEmpty())
    {
        m_aiLoad = m_onnxModels->load(dir, &err);
    }
    else
    {
        err = QStringLiteral("未找到 ai_models/models.json");
    }

    m_aiHasResult = false;
    m_lastAiResult = PredictResult();
    if (m_aiLoad)
    {
        this->_refreshAiLabel(QStringLiteral("AiNDT就绪"));
    }
    else
    {
        this->_refreshAiLabel(QStringLiteral("AiNDT模型加载失败：%1").arg(err));
    }

    // 设置定时器
    m_aiTimer = new QTimer(this);
    m_aiTimer->setInterval(qMax(200, interval));
    connect(m_aiTimer, &QTimer::timeout, this, &MainWindow::_onAiTick);
    m_aiTimer->start();
}

MetaFields MainWindow::_currentMetaFields() const
{
    MetaFields meta;
    meta.fiber       = m_currentSpecimenFields.value(QStringLiteral("fiber")).toString();
    meta.fiberGrade  = m_currentSpecimenFields.value(QStringLiteral("fiberGrade")).toString();
    meta.matrixGrade = m_currentSpecimenFields.value(QStringLiteral("matrixGrade")).toString();
    meta.structure   = m_currentSpecimenFields.value(QStringLiteral("structure")).toString();
    return meta;
}

void MainWindow::_onAiTick()
{
    if (!m_aiLoad || !m_onnxModels || m_aiBusy)
    {
        // 模型未加载，ORT环境未建立，模型推理中
        return;
    }
    if (!ui || ui->tabWiget_Control->currentIndex() != 2)
    {
        // AiNDT选项卡
        return;
    }
    if (!isPlotting)
    {
        // 波形未绘制
        const bool sessionActive = ui && ui->actionStop->isEnabled();  // 已开始且未停止，含暂停
        this->_refreshAiLabel(sessionActive ?
                                QStringLiteral("已暂停：点击运行后继续评估")
                                : QStringLiteral("AiNDT已就绪"));
        return;
    }
    if (!m_ascanBuffer.isFull())
    {
        // 64帧未攒满
        this->_refreshAiLabel(QStringLiteral("思考中，%1/64帧").arg(m_ascanBuffer.count()));
        return;
    }

    // 1.准备数据
    const QVector<qint16> frames = m_ascanBuffer.toOrderedAScan();
    const int validLen = m_ascanBuffer.lastLength();
    const MetaFields meta = _currentMetaFields();
    const auto models = m_onnxModels;

#if 1 // 分类都是耦合不良
    double mn = 1e18, mx = -1e18, sum = 0.0, sumsq = 0.0;
    int cnt = 0;
    for (int r = 0; r < AScanBuffer::Rows; ++r)
    {
        const qint16 *row = frames.constData() + r * AScanBuffer::Cols;
        for (int c = 0; c < validLen; ++c)
        {
            const double v = row[c];
            mn = qMin(mn, v);
            mx = qMax(mx, v);
            sum += v;
            sumsq += v * v;
            ++cnt;
        }
    }
    const double mean = sum / cnt;
    const double sd = qSqrt(qMax(0.0, sumsq / cnt - mean * mean));
    qDebug() << "[AI] model" << m_onnxModels->activeModelId()
             << "validLen" << validLen
             << "min" << mn << "max" << mx
             << "mean" << mean << "std" << sd
             << "meta:" << meta.fiber << meta.fiberGrade
             << meta.matrixGrade << meta.structure;
#endif

    // 2.推理子线程
    m_aiBusy = true;
    auto *watcher = new QFutureWatcher<PredictResult>(this);
    m_aiWatcher = watcher;
    connect(watcher, &QFutureWatcher<PredictResult>::finished, this, [this, watcher]() {
        const PredictResult res = watcher->result();
        if (m_aiWatcher == watcher)
        {
            m_aiWatcher = nullptr;
        }
        watcher->deleteLater();
        m_aiBusy = false;
        this->_onAiResult(res);
    });

    //
    watcher->setFuture(QtConcurrent::run([models, frames, validLen, meta]() {
        return models->predict(frames, validLen, meta);
    }));

}

void MainWindow::_onAiResult(const PredictResult &res)
{
#if 1 // 分类都是耦合不良
    qDebug() << "[AI] result" << res.modelId << res.prediction.code
             << res.prediction.nameZh << res.prediction.confidence
             << res.prediction.probabilities << "err:" << res.error;
#endif


    m_lastAiResult = res;
    m_aiHasResult = res.valid;
    if (!res.valid)
    {
        _refreshAiLabel(QStringLiteral("推理失败：%1").arg(res.error));
    }
    else
    {
        _refreshAiLabel(QString());
    }
}

void MainWindow::_refreshAiLabel(const QString &status)
{
    if (!ui || !ui->label_Evaluation)
        return;

    ui->label_Evaluation->setTextFormat(Qt::RichText);

    // 抬头显示AiNDT
    QString html;
    if (m_aiHasResult && m_lastAiResult.valid)
    {
        const ClassPrediction &p = m_lastAiResult.prediction;
        const bool ok = OnnxModels::isOkClass(p.code);
        const QString color = ok ? QStringLiteral("#00ff00") : QStringLiteral("#ff0000");
        const QString text = QStringLiteral("%1（%2%）")
                .arg(p.nameZh)
                .arg(p.confidence * 100.0, 0, 'f', 1);

        html = QStringLiteral(
                    "<div align='center'>"
                    "<span style='color:%1;font-size:30px;font-weight:700;'>%2</span>"
                    "</div>")
                .arg(color)
                .arg(text.toHtmlEscaped());

        if (!status.isEmpty())
        {
            html += QStringLiteral(
                        "<div align='center'>"
                        "<span style='color:#888888;font-size:11px;'>%1</span>"
                        "</div>")
                    .arg(status.toHtmlEscaped());
        }

        ui->label_Evaluation->setToolTip(
                    QStringLiteral("模型：%1\n置信度：%2%\n耗时：%3 ms")
                    .arg(m_lastAiResult.modelNameZh)
                    .arg(p.confidence * 100.0, 0, 'f', 1)
                    .arg(m_lastAiResult.latencyMs));
    }
    else
    {
        const QString text = status.isEmpty() ? QStringLiteral("等待采集") : status;
        html = QStringLiteral(
                    "<div align='center'><span style='color:#888888;font-size:20px;'>%1</span></div>")
                .arg(text.toHtmlEscaped());
        ui->label_Evaluation->setToolTip(QString());
    }

    ui->label_Evaluation->setText(html);
}

void MainWindow::_resetAiWindow(const QString &reason)
{
    m_ascanBuffer.reset();
    m_aiHasResult = false;
    this->_refreshAiLabel(reason.isEmpty() ? QStringLiteral("等待采集") : reason);
}

#pragma endregion }


//************************ AiChat
#pragma region AiChat模块 {

namespace{

QString loadDeepSeekKey()
{
    // 环境变量
    QString key = qEnvironmentVariable("DEEPSEEK_API_KEY").trimmed();
    if (!key.isEmpty())
        return key;

    // exe/ai_models/.env
    const QString dir = resolveAiModelDir();
    if (dir.isEmpty())
        return QString();

    QFile f(QDir(dir).filePath(QStringLiteral(".env")));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();

    while (!f.atEnd())
    {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.startsWith(QStringLiteral("DEEPSEEK_API_KEY")))
        {
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq > 0)
                return line.mid(eq + 1).trimmed();
        }
    }
    return QString();
}
}


void MainWindow::on_pushButton_AiBackend_clicked()
{
//    qDebug() << "on_pushButton_AiBackend_clicked()";

    auto showBackend = [this](const QString &name, bool available)
    {
        QFont f = ui->pushButton_AiBackend->font();
        f.setStrikeOut(!available);
        ui->pushButton_AiBackend->setFont(f);
        ui->pushButton_AiBackend->setText(name);
    };

    // 状态机
    switch (m_aiBackend)
    {
    case AiBackend::Cloud:
        m_aiBackend = AiBackend::Master;

        // 主从不可用
        showBackend(QStringLiteral("主从"), false);

        break;

    case AiBackend::Master:
        m_aiBackend = AiBackend::Edge;

        // 端侧总是可用的
        showBackend(QStringLiteral("端侧"), true);
//        ui->pushButton_AiBackend->setText(QStringLiteral("端侧"));
        break;

    case AiBackend::Edge:
        m_aiBackend = AiBackend::Cloud;
        {
            const bool cloudOk = m_aiChat && m_aiChat->hasApiKey();
            showBackend(QStringLiteral("云端"), cloudOk);
        }
        break;
    }
}


void MainWindow::_setupAiChat()
{
    // 创建AiChat
    m_aiChat = new AiChat(this);

    // 从settings文件，加载模型和api_key
    QSettings s(QCoreApplication::applicationDirPath() + "/config/settings.ini", QSettings::IniFormat);
    m_aiChat->setModel(s.value(QStringLiteral("AI/DEEPSEEK_MODEL"), QStringLiteral("deepseek-chat")).toString());
    m_aiChat->setApiKey(loadDeepSeekKey());

    // 按钮slot，回车slot
    connect(ui->pushButton_AiSend, &QPushButton::clicked, this, &MainWindow::_sendAiQuestion);
    ui->plainTextEdit_AiInput->installEventFilter(this);

    // 信号
    connect(m_aiChat, &AiChat::chunk, this, &MainWindow::_appendChatText);
    connect(m_aiChat, &AiChat::finished, this, [this](const QString &full)
    {
        _saveChatHistory(m_chatPendingQuestion, full);
        m_chatPendingQuestion.clear();
        m_chatStreaming = false;
        _setChatBusy(false);
        ui->statusBar->clearMessage();
    });
    connect(m_aiChat, &AiChat::failed, this, [this](const QString &err)
    {
        _appendChatPlain(QStringLiteral("AiNDT：失败：%1\n").arg(err));
        m_chatStreaming = false;
        _setChatBusy(false);
        ui->statusBar->clearMessage();
    });

    // 对话框
    this->_appendChatPlain(QStringLiteral("AiNDT：你好，我是AiNDT超声智能检测助手。\n"));

    // 设置三态按钮
    if (!m_aiChat->hasApiKey())
    {
        QFont f = ui->pushButton_AiBackend->font();
        f.setStrikeOut(true);
        ui->pushButton_AiBackend->setFont(f);
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == ui->plainTextEdit_AiInput && event->type() == QEvent::KeyPress)
    {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
        {
            if (ke->modifiers() & Qt::ShiftModifier)
            {
                // Shift+回车：换行
                return false;
            }

            this->_sendAiQuestion();     // 回车：发送/停止

            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::_sendAiQuestion()
{
    if (!m_aiChat || !m_onnxModels)
        return;

    if (m_chatStreaming)
    {
        m_aiChat->cancel();     // 在途
        return;
    }

    // 1.提出问题
    const QString text = ui->plainTextEdit_AiInput->toPlainText().trimmed();
    if (text.isEmpty())
        return;
    ui->plainTextEdit_AiInput->clear();
    this->_appendChatPlain(QStringLiteral("我：") + text, ChatRole::User);

    // 本地命令优先
    if (_handleAiCommand(text))
    {
        return;
    }

    // 云端 / 离线问答
    m_chatPendingQuestion = text;
    m_chatFull.clear();
    m_chatStreaming = true;
    _setChatBusy(true);
    _appendChatPlain(QStringLiteral("AiNDT："));

    // AiChat.ask()
    m_aiChat->ask(this->_aiSystemPrompt(), m_chatHistory, text, this->_aiFallbackAnswer());
    if (m_aiChat->hasApiKey())
    {
        ui->statusBar->showMessage(QStringLiteral("AiNDT 正在请求云端回答…"), 35000);
    }
}

bool MainWindow::_handleAiCommand(const QString &text)      // TODO: 改成三态，可能没用了
{
    QString t = text;
    t.remove(QRegularExpression(QStringLiteral("[\\s，。？！?,.!、]")));

    // 本地命令同样是 AiNDT 的回答：统一加“AiNDT：”前缀
    auto appendAiReply = [this](const QString &reply)
    {
        _appendChatPlain(QStringLiteral("AiNDT：") + reply, ChatRole::Ai);
    };

    // 模型列表（“模型有哪些/模型列表/有什么模型/可选模型/模型”）
    if (t.contains(QStringLiteral("模型")) &&
            (t.contains(QStringLiteral("哪些")) || t.contains(QStringLiteral("列表")) ||
             t.contains(QStringLiteral("有什么")) || t.contains(QStringLiteral("可选")) ||
             t == QStringLiteral("模型")))
    {
        const QList<ModelInfo> models = m_onnxModels->availableModels();

        QString reply = QStringLiteral("当前可用模型（当前：%1）：\n")
                .arg(m_onnxModels->activeModelName());
        for (int i = 0; i < models.size(); ++i)
        {
            reply += QStringLiteral("%1. %2 — 精度 %3% — %4\n")
                    .arg(i + 1)
                    .arg(models.at(i).nameZh)
                    .arg(models.at(i).accuracy * 100.0, 0, 'f', 1)
                    .arg(models.at(i).description);
        }
        reply += QStringLiteral("输入序号即可切换，例如输入 1。\n");
        appendAiReply(reply);
        return true;
    }

    // 当前模型
    if (t == QStringLiteral("当前模型"))
    {
        appendAiReply(QStringLiteral("当前模型：%1\n")
                      .arg(m_onnxModels->activeModelName()));
        return true;
    }

    // 序号切换：支持 "1" / "使用1" / "切换到1" / "切换第2个" / "换2"
    static const QRegularExpression reNum(QStringLiteral("(\\d+)"));
    static const QRegularExpression rePure(QStringLiteral("^\\d+$"));
    static const QRegularExpression reOrdinal(QStringLiteral("^第\\d+(?:个|号)?$"));

    const QRegularExpressionMatch m = reNum.match(t);
    const bool pureNumber = rePure.match(t).hasMatch();
    const bool ordinal = reOrdinal.match(t).hasMatch();
    const bool keyword = t.contains(QStringLiteral("切换")) ||
            t.contains(QStringLiteral("切到")) ||
            t.contains(QStringLiteral("使用")) ||
            t.contains(QStringLiteral("选择")) ||
            t.contains(QStringLiteral("换"));
    if (m.hasMatch() && t.size() <= 16 && (pureNumber || ordinal || keyword))
    {
        const QList<ModelInfo> models = m_onnxModels->availableModels();
        const int n = m.captured(1).toInt();
        if (n < 1 || n > models.size())
        {
            // 富文本版本（先注释，保留以便恢复）
            // _appendChatHtml(QStringLiteral("序号无效，请输入 1~%1。<br>").arg(models.size()));
            appendAiReply(QStringLiteral("序号无效，请输入 1~%1。\n").arg(models.size()));
            return true;
        }
        QString err;
        if (m_onnxModels->setActiveModel(models.at(n - 1).id, &err))
        {
            // 富文本版本（先注释，保留以便恢复）
            // _appendChatHtml(QStringLiteral("已切换到：<b>%1</b>（精度 %2%）<br>")
            //                 .arg(models.at(n - 1).nameZh.toHtmlEscaped())
            //                 .arg(models.at(n - 1).accuracy * 100.0, 0, 'f', 1));
            appendAiReply(QStringLiteral("已切换到：%1（精度 %2%）\n")
                          .arg(models.at(n - 1).nameZh)
                          .arg(models.at(n - 1).accuracy * 100.0, 0, 'f', 1));
            _resetAiWindow(QStringLiteral("模型已切换，重新累积 64 帧"));
        }
        else
        {
            // 富文本版本（先注释，保留以便恢复）
            // _appendChatHtml(QStringLiteral("切换失败：%1<br>").arg(err.toHtmlEscaped()));
            appendAiReply(QStringLiteral("切换失败：%1\n").arg(err));
        }
        return true;
    }

    return false;
}

QString MainWindow::_aiSystemPrompt() const
{
    QString p = QStringLiteral(
                "你是 AiNDT，面向复合材料超声检测的智能分析助手。"
                "输入是设备实时采集的最近 64 帧 AScan 窗口，没有文件名或数据库记录，不要编造文件信息。"
                "你没有浏览器或网络检索能力，不要声称可以联网检索外部资料。"
                "请用中文回答：先给结论，再给依据和建议；不确定时明确说明。\n");

    if (m_currentSpecimenFields.isEmpty())
    {
        p += QStringLiteral("工况：未填写工件信息。\n");
    }
    else
    {
        p += QStringLiteral("工况：纤维=%1，纤维牌号=%2，树脂牌号=%3，结构=%4。\n")
                .arg(m_currentSpecimenFields.value(QStringLiteral("fiber")).toString(),
                     m_currentSpecimenFields.value(QStringLiteral("fiberGrade")).toString(),
                     m_currentSpecimenFields.value(QStringLiteral("matrixGrade")).toString(),
                     m_currentSpecimenFields.value(QStringLiteral("structure")).toString());
    }

    if (m_aiHasResult && m_lastAiResult.valid)
    {
        p += QStringLiteral("当前模型：%1；最近判断：%2（%3），置信度 %4%。\n")
                .arg(m_lastAiResult.modelNameZh,
                     m_lastAiResult.prediction.nameZh,
                     m_lastAiResult.prediction.code)
                .arg(m_lastAiResult.prediction.confidence * 100.0, 0, 'f', 1);

        QStringList parts;
        const QStringList cls = m_onnxModels->classNames();
        const QVector<double> pr = m_lastAiResult.prediction.probabilities;
        for (int i = 0; i < cls.size() && i < pr.size(); ++i)
            parts << QStringLiteral("%1 %2%").arg(cls.at(i)).arg(pr.at(i) * 100.0, 0, 'f', 1);
        p += QStringLiteral("五类概率：%1。\n").arg(parts.join(QStringLiteral("，")));
    }
    else
    {
        p += QStringLiteral("当前尚无有效推理结果（窗口未满或已暂停）。\n");
    }

    if (m_ascanBuffer.isFull())
    {
        const QVector<qint16> frames = m_ascanBuffer.toOrderedAScan();
        const int len = m_ascanBuffer.lastLength();
        double mn = 1e18, mx = -1e18, sum = 0.0, sumsq = 0.0;
        int cnt = 0;
        for (int r = 0; r < AScanBuffer::Rows; ++r)
        {
            const qint16 *row = frames.constData() + r * AScanBuffer::Cols;
            for (int c = 0; c < len; ++c)
            {
                const double v = row[c];
                mn = qMin(mn, v);
                mx = qMax(mx, v);
                sum += v;
                sumsq += v * v;
                ++cnt;
            }
        }
        const double mean = sum / cnt;
        const double sd = qSqrt(qMax(0.0, sumsq / cnt - mean * mean));
        p += QStringLiteral("窗口统计：min=%1，max=%2，mean=%3，std=%4。\n")
                .arg(mn, 0, 'f', 1).arg(mx, 0, 'f', 1)
                .arg(mean, 0, 'f', 1).arg(sd, 0, 'f', 1);
    }

    return p;
}

QString MainWindow::_aiFallbackAnswer() const
{
    QString s = QStringLiteral("（离线模板回答）");

    if (!m_aiHasResult || !m_lastAiResult.valid)
        return s + QStringLiteral("当前还没有有效的评估结果（窗口未满或已暂停），请先在 AI页点击运行采集。\n");

    const ClassPrediction &p = m_lastAiResult.prediction;
    s += QStringLiteral("当前模型：%1；判断：%2（置信度 %3%）。")
            .arg(m_lastAiResult.modelNameZh, p.nameZh)
            .arg(p.confidence * 100.0, 0, 'f', 1);

    QString hint;
    if (p.code == QLatin1String("OK"))
        hint = QStringLiteral("波形未见明显异常反射，判断为好区。");
    else if (p.code == QLatin1String("Dl"))
        hint = QStringLiteral("可能与层间/近底面异常反射（分层）有关，建议复核波形并对照实物位置。");
    else if (p.code == QLatin1String("Db"))
        hint = QStringLiteral("可能与粘接界面异常（脱粘）有关，建议重点检查界面区域。");
    else if (p.code == QLatin1String("Po"))
        hint = QStringLiteral("可能与材料内部孔隙/衰减有关，可结合孔隙率功能进一步评估。");
    else if (p.code == QLatin1String("Cp"))
        hint = QStringLiteral("信号较弱，可能耦合不良；请检查探头耦合、增益与工件接触。");
    s += QStringLiteral("依据：%1\n").arg(hint);

    if (m_ascanBuffer.isFull())
    {
        const QVector<qint16> frames = m_ascanBuffer.toOrderedAScan();
        const int len = m_ascanBuffer.lastLength();
        double mn = 1e18, mx = -1e18, sum = 0.0, sumsq = 0.0;
        int cnt = 0;
        for (int r = 0; r < AScanBuffer::Rows; ++r)
        {
            const qint16 *row = frames.constData() + r * AScanBuffer::Cols;
            for (int c = 0; c < len; ++c)
            {
                const double v = row[c];
                mn = qMin(mn, v); mx = qMax(mx, v);
                sum += v; sumsq += v * v; ++cnt;
            }
        }
        const double mean = sum / cnt;
        const double sd = qSqrt(qMax(0.0, sumsq / cnt - mean * mean));
        s += QStringLiteral("窗口统计：min=%1，max=%2，mean=%3，std=%4。\n")
                .arg(mn, 0, 'f', 1).arg(mx, 0, 'f', 1)
                .arg(mean, 0, 'f', 1).arg(sd, 0, 'f', 1);
    }

    s += QStringLiteral("（未配置 DEEPSEEK_API_KEY 或网络不可用，已使用本地模板）\n");
    return s;
}


// 纯文本追加：按角色用底色区分（AI 浅绿 / 用户浅蓝），统一左对齐
void MainWindow::_appendChatPlain(const QString &text, ChatRole role)
{
    const QString msg = text.trimmed();
    if (msg.isEmpty())
        return;

    const bool isUser = (role == ChatRole::User);

    QTextCursor cur = ui->textBrowser_AiChat->textCursor();
    cur.movePosition(QTextCursor::End);

    QTextBlockFormat fmt;
    fmt.setAlignment(Qt::AlignLeft);                    // 不分左右
    fmt.setTopMargin(4);
    fmt.setBottomMargin(4);
    fmt.setLeftMargin(8);                               // 色带两侧留一点边
    fmt.setRightMargin(8);
    fmt.setBackground(QBrush(isUser ? QColor("#e3f2fd")     // 用户：浅蓝
                                    : QColor("#eef7ee")));  // AI：浅绿

    // 新消息另起一段；文档开头直接用当前段
    if (!cur.block().text().isEmpty())
        cur.insertBlock(fmt);
    else
        cur.setBlockFormat(fmt);

    // 文字颜色比底色深一档，保证对比度
    QTextCharFormat cf;
    cf.setForeground(isUser ? QColor("#123a63") : QColor("#1f4d2a"));
    cur.insertText(msg, cf);

    cur.movePosition(QTextCursor::End);
    ui->textBrowser_AiChat->setTextCursor(cur);
    ui->textBrowser_AiChat->ensureCursorVisible();
}

// 模型流式增量：累计全文，并追加到"当前 AI 段落"（不新建段）
void MainWindow::_appendChatText(const QString &text)
{
    m_chatFull += text;

    QTextCursor cur = ui->textBrowser_AiChat->textCursor();
    cur.movePosition(QTextCursor::End);

    // 与 AI 消息的正文颜色保持一致（底色由所在 block 继承）
    QTextCharFormat cf;
    cf.setForeground(QColor("#1f4d2a"));
    cur.insertText(text, cf);

    cur.movePosition(QTextCursor::End);
    ui->textBrowser_AiChat->setTextCursor(cur);
    ui->textBrowser_AiChat->ensureCursorVisible();
}

void MainWindow::_setChatBusy(bool busy)
{
    ui->pushButton_AiSend->setText(busy ? QStringLiteral("停止") : QStringLiteral("发送"));
    ui->plainTextEdit_AiInput->setEnabled(!busy);
    if (!busy)
        ui->plainTextEdit_AiInput->setFocus();
}

void MainWindow::_saveChatHistory(const QString &user, const QString &assistant)
{
    if (user.isEmpty())
        return;
    QJsonObject u;
    u.insert(QStringLiteral("role"), QStringLiteral("user"));
    u.insert(QStringLiteral("content"), user);
    m_chatHistory.append(u);

    QJsonObject a;
    a.insert(QStringLiteral("role"), QStringLiteral("assistant"));
    a.insert(QStringLiteral("content"), assistant);
    m_chatHistory.append(a);

    while (m_chatHistory.size() > 6)
        m_chatHistory.removeFirst();
}
#pragma endregion }

