#ifndef SCAN3DWIDGET_H
#define SCAN3DWIDGET_H


#include <QWidget>
#include <QLabel>
#include <QtDataVisualization>
using namespace QtDataVisualization;        // FIXME: 不想用这个

class SurfaceGraph;

/*
 * 扫查显示类
 */
class Scan3DWidget : public QWidget
{
    Q_OBJECT
public:
    explicit Scan3DWidget(QWidget *parent = nullptr);
    ~Scan3DWidget();

    void refreshSelectPt(int32_t _index, float _xStart, float _xEnd, float _xStep);     // 动态改变扫查点位置




signals:
    void signal_hidden();
    void signal_shown(float, float, float, float, float, float, float, float, float);

public slots:// FIXME: 改成一般函数
    void makeScanGrid(float, float, float, float, float, float, float, float, float);

private:
    void closeEvent(QCloseEvent *event) override;


public:
    Q3DSurface  *m_graph = nullptr;     // 图类型
    SurfaceGraph *m_modifier = nullptr; // 数据

    QLabel* m_xSpeedLabel = nullptr;
    QLabel* m_ySpeedLabel = nullptr;
    QLabel* m_zSpeedLabel = nullptr;
    QLabel* m_xStepLabel = nullptr;
    QLabel* m_yStepLabel = nullptr;
    QLabel* m_zStepLabel = nullptr;
    QLabel* m_xPosLabel = nullptr;
    QLabel* m_yPosLabel = nullptr;
    QLabel* m_zPosLabel = nullptr;
};

#endif // SCAN3DWIDGET_H


/*
x轴速度= 16
y轴速度= 33
z轴速度= 136
x轴步进= 0.1
y轴步进= 0.5
z轴步进= 9.9
x起点= -10
x终点= 20.2
y起点= 1.3
y终点= 1.3
z起点= 0
z终点= -200.6
 */
