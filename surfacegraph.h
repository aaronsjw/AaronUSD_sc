#ifndef SURFACEGRAPH_H
#define SURFACEGRAPH_H

#include <QObject>
#include <QtDataVisualization/Q3DSurface>
#include <QtDataVisualization/QSurfaceDataProxy>
#include <QtDataVisualization/QHeightMapSurfaceDataProxy>
#include <QtDataVisualization/QSurface3DSeries>

using namespace QtDataVisualization;        // TODO: 不在依赖此

class SurfaceGraph : public QObject
{
    Q_OBJECT
public:
    explicit SurfaceGraph(Q3DSurface *surface);
    ~SurfaceGraph();

    // 根据起止点计算网格
    void fillScanProxy(float xStart, float xEnd, float xStep,
                       float yStart, float yEnd, float yStep,
                       float zStart, float zEnd, float zStep);

public slots:
    void slot_enablePlanModel(bool enable);
    void slot_enableScanModel(bool enable);

private:
    Q3DSurface              *m_graph;
    QSurfaceDataProxy       *m_scanProxy;
    QSurface3DSeries        *m_scanSeries;

    QHeightMapSurfaceDataProxy  *m_heightMapProxy;
    QSurface3DSeries            *m_heightMapSeries;

    int     m_heightMapWidth;
    int     m_heightMapHeight;
};

#endif // SURFACEGRAPH_H
