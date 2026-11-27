#include "scanShowWidget.h"

#include <vtkActor.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkLookupTable.h>
#include <vtkNamedColors.h>
#include <vtkNew.h>
#include <vtkPlatonicSolidSource.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkVersion.h>
#include <vtkCubeAxesActor.h>
#include <vtkTextProperty.h>
#include <vtkCamera.h>
#include <vtkAxesActor.h>
#include <vtkImageData.h>
#include <vtkImageIterator.h>
#include <vtkDataSetMapper.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkInteractorStyleSwitch.h>
#include <vtkPolyData.h>
#include <vtkTextProperty.h>
#include <vtkCaptionActor2D.h>
#include <vtkTransform.h>
#include <vtkSphereSource.h>
#include <thread>

#include <QSurfaceFormat>
#include <QDebug>
#include <QCloseEvent>

ScanShowWidget::ScanShowWidget(QWidget *parent)
    : QVTKOpenGLNativeWidget(parent)
{
    Qt::WindowFlags m_flags = windowFlags();
    this->setWindowFlags(m_flags | Qt::Window | Qt::WindowStaysOnTopHint);   // bug #14 独立顶层窗口 | 置顶
    this->setAttribute(Qt::WA_QuitOnClose, false);              // 在父窗口关闭后，应用程序会退出，同时会关闭子窗口
    this->setWindowTitle(QStringLiteral("扫查过程"));
    this->setRenderWindow(m_renderWindow);
    this->resize(600, 600);

    // Needed to ensure appropriate OpenGL context is created for VTK rendering.
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());

    m_renderer->SetBackground(m_colors->GetColor3d("SteelBlue").GetData());

    this->renderWindow()->AddRenderer(m_renderer);
    this->renderWindow()->SetWindowName("RenderWindowNoUIFile");

//    _add_axesActor();
//    QImage qimage = vtkImageDataToQImage(m_imageData);
//    qimage.save("qimage111.png");


    m_renderer->GetActiveCamera()->SetPosition(980, 980, 980);
    m_renderer->GetActiveCamera()->SetFocalPoint(0.0, 0.0, -10.0);
    m_renderer->GetActiveCamera()->SetViewUp(0.0, 0.0, 1.0);
    m_renderer->ResetCamera();
    m_renderer->ResetCameraClippingRange();
    m_renderWindow->Render();
}

QImage ScanShowWidget::vtkImageDataToQImage(vtkSmartPointer<vtkImageData> imageData)
{
    if (!imageData)
    {
        return QImage();
    }

    int width = imageData->GetDimensions()[0];
    int height = imageData->GetDimensions()[1];
    int depth = 2;
    QImage image(width, height, QImage::Format_RGB32);
    QRgb* rgbPtr = reinterpret_cast<QRgb*>(image.bits()) + width * (height - 1);
    unsigned char* colorsPtr = reinterpret_cast<unsigned char*>(imageData->GetScalarPointer());

    colorsPtr += imageData->GetNumberOfScalarComponents() * height * width * (depth-1);

    // Loop over the vtkImageData contents.
    for (int row = 0; row < height; row++)
    {
        for (int col = 0; col < width; col++)
        {
            *(rgbPtr++) = QColor(colorsPtr[0], colorsPtr[1], colorsPtr[2]).rgb();
            colorsPtr += imageData->GetNumberOfScalarComponents();
        }

        rgbPtr -= width * 2;
    }

    return image;
}

void ScanShowWidget::makeScanActors(float xStart, float xEnd, float xStep,
                                    float yStart, float yEnd, float yStep,
                                    float zStart, float zEnd, float zStep)
{
    Q_UNUSED(zStart);
    Q_UNUSED(zEnd);
    Q_UNUSED(zStep);

    m_xStart = xStart ;
    m_xEnd   = xEnd;
    m_xStep  = xStep;
    m_yStart = yStart;
    m_yEnd   = yEnd;
    m_yStep  = yStep;
    m_zStart = zStart;
    m_zEnd   = zEnd;
    m_zStep  = zStep;


    // 2.扫查点
    this->_add_cscanGridActor();
    this->_add_cscanPointActor();
    this->_add_axesActor();

    // 3.闸门成像1
    this->_add_cscanImageActor();


    m_renderer->ResetCamera();
}

void ScanShowWidget::updateScanPoint(unsigned int index)
{
    if(m_xTotal == 0 || m_yTotal == 0)          // 防整数除零：makeScanActors 未调用时 m_xTotal 默认 0
        return;
    if(index >= m_xTotal * m_yTotal)            // 防越界：与 updateScanImageActor 一致
        return;

    m_scanPoint->SetCenter(m_xStart+index%m_xTotal * m_xStep, m_yStart+index/m_xTotal*m_yStep, Zoffset);
    m_scanPoint->Update();
    m_renderWindow->Render();
}

void ScanShowWidget::updateScanImageActor(unsigned int index)
{
    if(index >= m_xTotal * m_yTotal)
        return;

    unsigned char r, g, b, a;
    m_colors->GetColor("red", r, g, b, a);

    int x = index % m_xTotal;
    int y = index / m_xTotal;
    int z = 0;

    unsigned char* ptr = static_cast<unsigned char*>(m_imageData->GetScalarPointer(x, y, z));
    *ptr++ = r;
    *ptr++ = g;
    *ptr++ = b;
    *ptr++ = a;

    m_imageData->Modified();
    m_renderWindow->Render();
}



//******************************************************* private:
void ScanShowWidget::_add_cscanGridActor()
{
    // 1.扫查网格
    vtkSmartPointer<vtkPoints> points = vtkSmartPointer<vtkPoints>::New();
    vtkSmartPointer<vtkCellArray> cells = vtkSmartPointer<vtkCellArray>::New();

    double rangeX[2] = { m_xStart, m_xEnd };
    double rangeY[2] = { m_yStart, m_yEnd };

    m_xTotal = 0;
    m_yTotal = 0;
    for (double gridX = rangeX[0]; gridX < rangeX[1] + (m_xStep / 2.0); gridX += m_xStep)
    {
        double lineStart[3] = { gridX, rangeY[0], Zoffset };
        double lineEnd[3]   = { gridX, rangeY[1], Zoffset };

        vtkIdType pointIdStart = points->InsertNextPoint(lineStart);
        vtkIdType pointIdEnd = points->InsertNextPoint(lineEnd);

        vtkIdType singleLineCell[2] = { pointIdStart, pointIdEnd };
        cells->InsertNextCell(2, singleLineCell);

        m_xTotal++;
    }

    for (double gridY = rangeY[0]; gridY < rangeY[1] + (m_yStep / 2.0); gridY += m_yStep)
    {
        double lineStart[3] = { rangeX[0], gridY, Zoffset };
        double lineEnd[3]   = { rangeX[1], gridY, Zoffset };

        vtkIdType pointIdStart = points->InsertNextPoint(lineStart);
        vtkIdType pointIdEnd = points->InsertNextPoint(lineEnd);

        vtkIdType singleLineCell[2] = { pointIdStart, pointIdEnd };
        cells->InsertNextCell(2, singleLineCell);

        m_yTotal++;
    }

    m_scanGridPolydata->SetLines(cells);
    m_scanGridPolydata->SetPoints(points);

    m_scanGridMapper->SetInputData(m_scanGridPolydata);
    m_scanGridActor->SetMapper(m_scanGridMapper);
    m_renderer->AddActor(m_scanGridActor);
}

void ScanShowWidget::_add_axesActor()
{
    const int length = m_xStep * 10;

    m_axesActor->SetPosition(0, 0, 0);
    m_axesActor->SetTotalLength(length, length, length);
    m_axesActor->SetShaftType(0);
    m_axesActor->SetAxisLabels(1);
    m_axesActor->SetCylinderRadius(0.02);
    m_renderer->AddActor(m_axesActor);
}

void ScanShowWidget::_add_cscanPointActor()
{
    m_scanPoint->SetCenter(0, 0, Zoffset);
    m_scanPoint->SetRadius(m_xStep/2.0);
    m_scanPoint->SetThetaResolution(30);
    m_scanPointMapper->SetInputConnection(m_scanPoint->GetOutputPort());
    m_scanPointActor->SetMapper(m_scanPointMapper);
    m_scanPointActor->GetProperty()->SetColor(m_colors->GetColor3d("Red").GetData());
    m_renderer->AddActor(m_scanPointActor);
}

void ScanShowWidget::_add_cscanImageActor()
{
    unsigned char r, g, b, a;
    m_colors->GetColor("cyan", r, g, b, a);
    a = 100;

//    cyan);
//    green)
//    yellow

    m_imageData->SetOrigin(m_xStart, m_yStart, 1.0);
    m_imageData->SetDimensions(m_xTotal, m_yTotal, 1);
    m_imageData->SetSpacing(m_xStep, m_yStep, 1);
    m_imageData->AllocateScalars(VTK_UNSIGNED_CHAR, 4);

    int* dims = m_imageData->GetDimensions();
    unsigned char* ptr = static_cast<unsigned char*>(m_imageData->GetScalarPointer(0, 0, 0));
    for (int z = 0; z < dims[2]; z++)
    {
        for (int y = 0; y < dims[1]; y++)
        {
            for (int x = 0; x < dims[0]; x++)
            {
                *ptr++ = r;
                *ptr++ = g;
                *ptr++ = b;
                *ptr++ = a;
            }
        }
    }
    m_imageMapper->SetInputData(m_imageData);
    m_imageActor->SetMapper(m_imageMapper);
    m_renderer->AddActor(m_imageActor);

    m_imageActor->SetObjectName("AAA");
}

void ScanShowWidget::closeEvent(QCloseEvent *event)
{
    this->hide();
    emit signal_hidden();
    event->ignore();
}

