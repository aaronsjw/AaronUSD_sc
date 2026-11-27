#include "scan3dwidget.h"
#include "surfacegraph.h"
#include "mainwindow.h"

#include <QMessageBox>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QComboBox>
#include <QLabel>
#include <QGroupBox>
#include <QRadioButton>

Scan3DWidget::Scan3DWidget(QWidget *parent)
    : QWidget(parent),
      m_graph(new Q3DSurface)
{
    // 在父窗口关闭后，应用程序会退出，同时会关闭子窗口
    this->setAttribute(Qt::WA_QuitOnClose, false);

    // 1. 创建Q3DSurface
    QWidget *container = QWidget::createWindowContainer(m_graph);

    if (!m_graph->hasContext())
    {
        QMessageBox msgBox;
        msgBox.setText("Couldn't initialize the OpenGL context.");
        msgBox.exec();
        return;
    }

    //******************** SurfaceGraph
    m_modifier = new SurfaceGraph(m_graph);

    // 2. 构建界面
    QSize screenSize = m_graph->screen()->size();
    container->setMinimumSize(QSize(screenSize.width() / 2, screenSize.height() / 1.6));
    container->setMaximumSize(screenSize);
    container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    container->setFocusPolicy(Qt::StrongFocus);

    // 2.1 layout
    QHBoxLayout *hLayout = new QHBoxLayout(this);
    QVBoxLayout *vLayout = new QVBoxLayout();
    hLayout->addWidget(container, 1);
    hLayout->addLayout(vLayout);
    vLayout->setAlignment(Qt::AlignTop);
    this->setWindowTitle(QStringLiteral("3D-Scanning View"));

    // 扫查显示模式
    QGroupBox *modelGroupBox = new QGroupBox(QStringLiteral("显示模式"));

    QRadioButton *planModelRB = new QRadioButton(this);    // 高度图模式
    planModelRB->setText(QStringLiteral("C-View"));
    planModelRB->setChecked(false);
    QObject::connect(planModelRB, &QRadioButton::toggled, m_modifier, &SurfaceGraph::slot_enablePlanModel);

    QRadioButton *scanModelRB = new QRadioButton(this);     // 超声扫描模式
    scanModelRB->setText(QStringLiteral("3D-View"));
    scanModelRB->setChecked(false);
    QObject::connect(scanModelRB, &QRadioButton::toggled, m_modifier, &SurfaceGraph::slot_enableScanModel);

    QVBoxLayout *modelVBox = new QVBoxLayout;
    modelVBox->addWidget(planModelRB);
    modelVBox->addWidget(scanModelRB);
    modelGroupBox->setLayout(modelVBox);

    // 2.2 Selection Mode
    QGroupBox *selectionGroupBox = new QGroupBox(QStringLiteral("Selection Mode"));

    QRadioButton *modeNoneRB = new QRadioButton(this);
    modeNoneRB->setText(QStringLiteral("No selection"));
    modeNoneRB->setChecked(false);

    QRadioButton *modeItemRB = new QRadioButton(this);
    modeItemRB->setText(QStringLiteral("Item"));
    modeItemRB->setChecked(false);

    QRadioButton *modeSliceRowRB = new QRadioButton(this);
    modeSliceRowRB->setText(QStringLiteral("Row Slice"));
    modeSliceRowRB->setChecked(false);

    QRadioButton *modeSliceColumnRB = new QRadioButton(this);
    modeSliceColumnRB->setText(QStringLiteral("Column Slice"));
    modeSliceColumnRB->setChecked(false);

    QVBoxLayout *selectionVBox = new QVBoxLayout;
    selectionVBox->addWidget(modeNoneRB);
    selectionVBox->addWidget(modeItemRB);
    selectionVBox->addWidget(modeSliceRowRB);
    selectionVBox->addWidget(modeSliceColumnRB);
    selectionGroupBox->setLayout(selectionVBox);

    // QLabel
    QGroupBox *infoGroupBox = new QGroupBox(QStringLiteral("扫查参数："));

    m_xSpeedLabel = new QLabel(QStringLiteral("x轴速度："), this);
    m_ySpeedLabel = new QLabel(QStringLiteral("y轴速度："), this);
    m_zSpeedLabel = new QLabel(QStringLiteral("z轴速度："), this);
    m_xStepLabel = new QLabel(QStringLiteral("x轴步进："), this);
    m_yStepLabel = new QLabel(QStringLiteral("y轴步进："), this);
    m_zStepLabel = new QLabel(QStringLiteral("z轴步进："), this);
    m_xPosLabel = new QLabel(QStringLiteral("x轴扫查起止："), this);
    m_yPosLabel = new QLabel(QStringLiteral("y轴扫查起止："), this);
    m_zPosLabel = new QLabel(QStringLiteral("z轴扫查起止："), this);

    QVBoxLayout *infoVBox = new QVBoxLayout();
    infoVBox->addWidget(m_xSpeedLabel);
    infoVBox->addWidget(m_ySpeedLabel);
    infoVBox->addWidget(m_zSpeedLabel);
    infoVBox->addWidget(m_xStepLabel );
    infoVBox->addWidget(m_yStepLabel );
    infoVBox->addWidget(m_zStepLabel );
    infoVBox->addWidget(m_xPosLabel  );
    infoVBox->addWidget(m_yPosLabel  );
    infoVBox->addWidget(m_zPosLabel  );
    infoGroupBox->setLayout(infoVBox);

    vLayout->addWidget(modelGroupBox);
    vLayout->addWidget(selectionGroupBox);
    vLayout->addWidget(infoGroupBox);
    vLayout->addStretch(1);


    scanModelRB->setChecked(true);
    modeItemRB->setChecked(true);

}

Scan3DWidget::~Scan3DWidget()
{
//    delete m_graph;
}

void Scan3DWidget::refreshSelectPt(int32_t _index, float _xStart, float _xEnd, float _xStep)
{
    if(_index < 0)
        return;
    if(this->m_graph == nullptr || this->m_graph->seriesList().isEmpty())  // bug #10
    {
        qDebug() << QStringLiteral("未构建扫描网格");
        return;
    }
    if(_xStep == 0.0f)
    {
        qDebug() << QStringLiteral("x轴步进为0，无法定位扫查点");   // bug #10
        return;
    }

//    int xSample = std::abs(_xEnd-_xStart)/_xStep + 2;
//    if(xSample <= 0)    return;     // bug #10, _xStep < 0
    const double xSampleD = std::abs(_xEnd - _xStart) / _xStep + 2.0;
    if(!(xSampleD >= 1.0) || xSampleD > 1e6)   // 同时挡 NaN / inf / 负 / 超大
        return;
    const int xSample = static_cast<int>(xSampleD);

    int row = _index / xSample;
    int col = (row % 2 == 0) ? (_index % xSample) : (xSample - _index % xSample -1);
    this->m_graph->seriesList().at(0)->setSelectedPoint(QPoint(row, col));
}

void Scan3DWidget::makeScanGrid(float xStart, float xEnd, float xStep,
                              float yStart, float yEnd, float yStep,
                              float zStart, float zEnd, float zStep)
{
    qDebug() << __FUNCTION__ << __LINE__ << QStringLiteral("未调整的扫查起止点: ");
    qDebug() << xStart << "->" << xEnd << ", xStep=" << xStep << "mm";
    qDebug() << yStart << "->" << yEnd << ", yStep=" << yStep << "mm";
    qDebug() << zStart << "->" << zEnd << ", zStep=" << zStep << "mm";

    // 根据输入的起止点，计算填充data
    this->m_modifier->fillScanProxy(qMin(xStart, xEnd), qMax(xStart, xEnd), xStep,
                                    qMin(yStart, yEnd), qMax(yStart, yEnd), yStep,
                                    qMin(zStart, zEnd), qMax(zStart, zEnd), zStep);

}


void Scan3DWidget::closeEvent(QCloseEvent *event)
{
    this->hide();
    emit signal_hidden();
    event->ignore();
}
