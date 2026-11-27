#ifndef SCANSHOWWIDGET_H
#define SCANSHOWWIDGET_H

#include <QVTKOpenGLNativeWidget.h>
#include <vtkNamedColors.h>
#include <vtkRenderer.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkImageData.h>
#include <vtkDataSetMapper.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkSphereSource.h>
#include <vtkAxesActor.h>


class vtkNamedColors;
class vtkCubeAxesActor;
class vtkRenderer;
class vtkPlatonicSolidSource;
class vtkPolyDataMapper;
class vtkActor;
class vtkAxesActor;
class vtkImageData;
class vtkDataSetMapper;
class vtkInteractorStyleSwitch;
class vtkPolyData;
class vtkSphereSource;

class ScanShowWidget : public QVTKOpenGLNativeWidget
{
    Q_OBJECT
public:
    explicit ScanShowWidget(QWidget *parent = nullptr);

    QImage vtkImageDataToQImage(vtkSmartPointer<vtkImageData> imageData);   // 转成QImage保存
    void makeScanActors(float xStart, float xEnd, float xStep,
                      float yStart, float yEnd, float yStep,
                      float zStart, float zEnd, float zStep);
    void updateScanPoint(unsigned int index);
    void updateScanImageActor(unsigned int index);
    unsigned int totalPoints() const { return m_xTotal * m_yTotal; }   // 供调用方判边界

private:
    void _add_cscanGridActor();
    void _add_axesActor();
    void _add_cscanPointActor();
    void _add_cscanImageActor();

signals:
    void signal_hidden();

protected:
    virtual void closeEvent(QCloseEvent *event) override;

private:
    vtkNew<vtkNamedColors>                  m_colors;
    vtkNew<vtkRenderer>                     m_renderer;
    vtkNew<vtkGenericOpenGLRenderWindow>    m_renderWindow;


    const double    Zoffset = 2.0;
    unsigned int    m_xTotal = 0;    // 总扫查点
    unsigned int    m_yTotal = 0;    // 总扫查点
    float m_xStart;
    float m_xEnd;
    float m_xStep;
    float m_yStart;
    float m_yEnd;
    float m_yStep;
    float m_zStart;
    float m_zEnd;
    float m_zStep;


private:
    vtkNew<vtkImageData>                    m_imageData;    // 这个是闸门对应的一个图
    vtkNew<vtkDataSetMapper>                m_imageMapper;
    vtkNew<vtkActor>                        m_imageActor;

    // 扫查网格
    vtkNew<vtkPolyData>         m_scanGridPolydata;
    vtkNew<vtkPolyDataMapper>   m_scanGridMapper;
    vtkNew<vtkActor>            m_scanGridActor;

    // 扫查点
    vtkNew<vtkSphereSource>     m_scanPoint;
    vtkNew<vtkPolyDataMapper>   m_scanPointMapper;
    vtkNew<vtkActor>            m_scanPointActor;

    // 坐标轴
    vtkNew<vtkAxesActor>        m_axesActor;



};

#endif // SCANSHOWWIDGET_H
