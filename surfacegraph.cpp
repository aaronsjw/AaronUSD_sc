#include "surfacegraph.h"

#include <QtMath>


SurfaceGraph::SurfaceGraph(Q3DSurface *surface)
    : m_graph(surface)
{
    // 1. 设置坐标轴
    m_graph->axisX()->setTitle("X-axis");
    m_graph->axisY()->setTitle("Z-axis");
    m_graph->axisZ()->setTitle("Y-axis");
    m_graph->axisX()->setTitleVisible(true);
    m_graph->axisY()->setTitleVisible(true);
    m_graph->axisZ()->setTitleVisible(true);
    m_graph->axisZ()->setReversed(true);
    m_graph->scene()->activeCamera()->setCameraPreset(Q3DCamera::CameraPresetIsometricRight);

    // 2. Setting up Proxies and Data
    // 2.1 heightMapImage
    QImage heightMapImage(":/maps/cscan/cscan.jpg");     // 用灰度值作为y_value
    m_heightMapProxy = new QHeightMapSurfaceDataProxy(heightMapImage, this);
    m_heightMapSeries = new QSurface3DSeries(m_heightMapProxy, this);
    m_heightMapSeries->setItemLabelFormat(QStringLiteral("(@xLabel, @zLabel): @yLabel"));
    m_heightMapProxy->setValueRanges(34.0f, 40.0f, 18.0f, 24.0f);   // 扫描坐标范围
    m_heightMapWidth = heightMapImage.width();
    m_heightMapHeight = heightMapImage.height();

    // 2.2 设置scan扫查, scanImage
    m_scanProxy = new QSurfaceDataProxy(this);
    m_scanSeries = new QSurface3DSeries(m_scanProxy, this);
}

SurfaceGraph::~SurfaceGraph()
{
//    delete m_graph;
}

void SurfaceGraph::fillScanProxy(float xStart, float xEnd, float xStep,
                                 float yStart, float yEnd, float yStep,
                                 float zStart, float zEnd, float zStep)
{
    Q_UNUSED(zStart);
    Q_UNUSED(zEnd);
    Q_UNUSED(zStep);

    // bug #30: 步进为0
    if(xStep == 0.0f || yStep == 0.0f)
    {
        qWarning() << QStringLiteral("步进为0，无法构建扫查网格") << xStep << yStep;
        return;
    }

    float xAxisStart = xStart;
    float xAxisEnd = xEnd;
    float xAxisStep = xStep;
    int xAxisDir = (xEnd>xStart) ? 1 : -1;
    int xAxisCount = std::abs(xEnd - xStart) / xStep + 1;
    int xAxisSample = xAxisCount +1;

    float zAxisStart = yStart;
    float zAxisEnd = yEnd;
    float zAxisStep = yStep;
    int zAxisDir = (yEnd>yStart) ? 1 : -1;
    int zAxisCount = std::abs(yEnd - yStart) / yStep +1;    // 覆盖扫查终点需要+1段，8段9个点
    int zAxisSample = zAxisCount +1;                        // 9个点
    zAxisSample = (zAxisSample%2) ?  zAxisSample+1 : zAxisSample;

    qDebug() << __FUNCTION__ << __LINE__ << QStringLiteral("调整后的起止点：");
    qDebug() << QStringLiteral("x轴：")
             << xAxisStart << "->" << xAxisEnd
             << ", " << xAxisStep << "mm, Dir=" << xAxisDir
             << ", xCount=" << xAxisCount << ", xSample=" << xAxisSample;
    qDebug() << QStringLiteral("y轴：")
             << zAxisStart << "->" << zAxisEnd
             << ", " << zAxisStep << "mm, Dir=" << zAxisDir
             << ", yCount=" << zAxisCount << ", ySample=" << zAxisSample;

    QSurfaceDataArray *dataArray = new QSurfaceDataArray;
    dataArray->reserve(zAxisSample);
    for(int i= 0; i < zAxisSample; i++)
    {
        QSurfaceDataRow *newRow = new QSurfaceDataRow(xAxisSample);

        float z = i * zAxisStep + zAxisStart;
        int index = 0;
        for (int j = 0; j < xAxisSample; j++)
        {
            float x = j * xAxisStep + xAxisStart;
            float y = 1.0f;
            (*newRow)[index++].setPosition(QVector3D(x, y, z));
        }
        *dataArray << newRow;
    }
    m_scanProxy->resetArray(dataArray);

#if 1
    // Series拥有自己的绘图模式
    m_scanSeries->setDrawMode(QSurface3DSeries::DrawWireframe);
    m_scanSeries->setFlatShadingEnabled(true);

    m_graph->axisX()->setLabelFormat("%.2f");
    m_graph->axisX()->setLabelAutoRotation(30);

    m_graph->axisZ()->setLabelFormat("%.2f");
    m_graph->axisZ()->setLabelAutoRotation(30);

    m_graph->axisY()->setRange(0.0f, 2.0f);
    m_graph->axisY()->setLabelAutoRotation(90);

    m_graph->removeSeries(m_heightMapSeries);
    m_graph->addSeries(m_scanSeries);
#endif

    m_graph->axisX()->setAutoAdjustRange(true);
    m_graph->axisZ()->setAutoAdjustRange(true);
}

void SurfaceGraph::slot_enablePlanModel(bool enable)
{
    if (enable)
    {
        m_graph->scene()->activeCamera()->setCameraPreset(Q3DCamera::CameraPresetDirectlyAbove);
    }
}

void SurfaceGraph::slot_enableScanModel(bool enable)
{
    if (enable)
    {
        m_graph->scene()->activeCamera()->setCameraPreset(Q3DCamera::CameraPresetIsometricRight);       
    }
}











