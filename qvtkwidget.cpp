/**
 * @file    qvtkwidget.cpp
 * @brief   QVtkwidget 类实现 - 三维渲染管线、C扫描拾取、数据加载管理
 *
 * 复合材料内部缺陷超声智能三维可视化软件V1.0
 */

#include "qvtkwidget.h"

#include <QFileInfo>
#include <QFile>
#include <QDebug>
#include <QApplication>
#include <QProgressDialog>
#include <QMessageBox>
#include <QDateTime>

#include <QMouseEvent>
#include <QSurfaceFormat>
#include <QVTKOpenGLNativeWidget.h>
#include <vtkSphereSource.h>
#include <vtkPolyDataMapper.h>
#include <vtkActor.h>
#include <vtkRenderer.h>
#include <vtkRenderWindow.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkNamedColors.h>
#include <vtkProperty.h>
#include <vtkSmartPointer.h>
#include <vtkAxesActor.h>
#include <vtkImageData.h>
#include <vtkDataSetMapper.h>
#include <vtkCamera.h>
#include <vtkEventQtSlotConnect.h>
#include <vtkTextActor.h>
#include <vtkTextWidget.h>
#include <vtkImagePlaneWidget.h>
#include <vtkCellPicker.h>
#include <vtkRendererCollection.h>
#include <vtkSelectionNode.h>
#include <vtkExtractSelection.h>
#include <vtkVertexGlyphFilter.h>
#include <vtkDoubleArray.h>
#include <vtkPlanes.h>
#include <vtkClipVolume.h>
#include <vtkXMLImageDataWriter.h>
#include <vtkResliceCursorLineRepresentation.h>
#include <vtkResliceCursorWidget.h>
#include <vtkResliceCursorActor.h>
#include <vtkResliceCursorPolyDataAlgorithm.h>
#include <vtkPLYWriter.h>
#include <vtkImageDataGeometryFilter.h>
#include <vtkContourFilter.h>
#include <vtkPolyDataNormals.h>
#include <vtkPlane.h>
#include <vtkClipPolyData.h>
#include <vtkAbstractPicker.h>

#include "vtkAutoInit.h"
VTK_MODULE_INIT(vtkRenderingOpenGL2);
VTK_MODULE_INIT(vtkInteractionStyle);
VTK_MODULE_INIT(vtkRenderingVolumeOpenGL2);
VTK_MODULE_INIT(vtkRenderingFreeType);


QVtkwidget::QVtkwidget(QWidget *parent) : QVTKOpenGLNativeWidget(parent)
{
    // 0.首先要建立QT与vtk的联系，否者会报错
    //  QT -QVTKOpenGLNativeWidget
    //  vtk-vtkGenericOpenGLRenderWindow
    m_renderWindow = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
    this->setRenderWindow(m_renderWindow);  // error before running VTK rendering code 16 OpenGL errors detected

    //
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();   // 重合拓扑，用于clip volume

    // 初始化场景：
    m_imageData = vtkSmartPointer<vtkImageData>::New();
    m_mapper = vtkSmartPointer<vtkDataSetMapper>::New();
    m_actor = vtkSmartPointer<vtkActor>::New();

    // actor，左下角坐标系
    vtkSmartPointer<vtkAxesActor> actor2 = vtkSmartPointer<vtkAxesActor>::New();
    actor2->SetPosition(0, 0, 0);
    actor2->SetTotalLength(1, 1, 1);
    actor2->SetShaftType(0);
    actor2->SetAxisLabels(0);
    actor2->SetCylinderRadius(0.02);

    // 1. render
    m_renderer = vtkSmartPointer<vtkRenderer>::New();
    m_renderer->AddActor(actor2);
    m_renderer->SetBackground(vtkNew<vtkNamedColors>()->GetColor3d("Wheat").GetData());

    // 2. renderWindow
    m_renderWindow->AddRenderer(m_renderer);
    m_renderWindow->Render();

    // 3. renderWindowInteractor
#if 0
    m_interactor = vtkSmartPointer<vtkRenderWindowInteractor>::New();
    m_interactor = m_renderWindow->GetInteractor();
    m_interactor->Initialize();
    m_interactor->Start();
#endif

    // 4. Qt::QVTKOpenGLNativeWidget
    this->setRenderWindow(m_renderWindow);

    // 5. vtk_Event--->Qt_slots
    vtkNew<vtkEventQtSlotConnect> slotConnector;        // 用于将 VTK 事件与 Qt 对象的槽函数或信号进行绑定。
    this->m_connections = slotConnector;

    // 方式1：vtk_Event--->直接连接到槽函数slots
    this->m_connections->Connect(
                this->renderWindow()->GetInteractor(), vtkCommand::LeftButtonPressEvent,
                this, SLOT(slot_clicked(vtkObject*, unsigned long, void*, void*)));

    // 方式2：vtk_Event--->发出信号SIGNAL，支持连接多个槽
    this->m_connections->Connect(
                this->renderWindow()->GetInteractor(), vtkCommand::LeftButtonPressEvent,
                this, SIGNAL(signal_clicked(vtkObject*, unsigned long, void*, void*)));

    this->_initLookupTables();
}

void QVtkwidget::openFile(const QString &fileName)
{
    //********************************** 1.打开文件 **********************************

    // 1.1 获取新文件的规范化绝对路径
    QString newFilePath = QFileInfo(fileName).canonicalFilePath();
    if (newFilePath.isEmpty())
    {
        QMessageBox::warning(this, QStringLiteral("文件无效"),
                             QStringLiteral("无法获取文件路径，请检查文件是否存在。"));
        return;
    }

    // 1.2 检查是否与当前已加载文件相同
    if (m_isLoad && !m_fileName.isEmpty())
    {
        QString currentFilePath = QFileInfo(m_fileName).canonicalFilePath();
        if (!currentFilePath.isEmpty() && currentFilePath == newFilePath)
        {
            QMessageBox::information(this, QStringLiteral("提示"),
                                     QStringLiteral("该文件已加载，无需重复打开。"));
            return;
        }
    }
    QApplication::restoreOverrideCursor();      // 恢复光标（防止上次异常退出残留）

    // 1.3 如果之前已加载过数据，则先清理旧场景
    if (m_isLoad)
    {
        this->_clearScene();
    }

    // 1.4 打开CScan.dat
    m_fileName = newFilePath;
    QFile dataFile(m_fileName);
    if (!dataFile.open(QIODevice::ReadOnly))
    {
        qWarning() << "Unable to open data file:" << dataFile.fileName();
        QMessageBox::critical(this, QStringLiteral("错误"),
                              QStringLiteral("无法打开数据文件，请检查文件权限。"));
        return;
    }


    //********************************** 2.解析文件 **********************************

    QDataStream in(&dataFile);
    in.setFloatingPointPrecision(QDataStream::SinglePrecision);

    // 2.1 解析头info，64Bytes
    in.startTransaction();
    try{
        in >> m_scanInfo.xSpeed  ;          if(m_scanInfo.xSpeed>1000)          throw std::invalid_argument("bad xSpeed");
        in >> m_scanInfo.ySpeed  ;          if(m_scanInfo.ySpeed>1000)          throw std::invalid_argument("bad ySpeed");
        in >> m_scanInfo.zSpeed  ;          if(m_scanInfo.zSpeed>1000)          throw std::invalid_argument("bad zSpeed");
        in >> m_scanInfo.xStep   ;          if(std::isinf(m_scanInfo.xStep ))   throw std::invalid_argument("bad xStep ");
        in >> m_scanInfo.yStep   ;          if(std::isinf(m_scanInfo.yStep ))   throw std::invalid_argument("bad yStep ");
        in >> m_scanInfo.zStep   ;          if(std::isinf(m_scanInfo.zStep ))   throw std::invalid_argument("bad zStep ");
        in >> m_scanInfo.xStart  ;          if(std::isinf(m_scanInfo.xStart))   throw std::invalid_argument("bad xStart");
        in >> m_scanInfo.xEnd    ;          if(std::isinf(m_scanInfo.xEnd  ))   throw std::invalid_argument("bad xEnd  ");
        in >> m_scanInfo.yStart  ;          if(std::isinf(m_scanInfo.yStart))   throw std::invalid_argument("bad yStart");
        in >> m_scanInfo.yEnd    ;          if(std::isinf(m_scanInfo.yEnd  ))   throw std::invalid_argument("bad yEnd  ");
        in >> m_scanInfo.zStart  ;          if(std::isinf(m_scanInfo.zStart))   throw std::invalid_argument("bad zStart");
        in >> m_scanInfo.zEnd    ;          if(std::isinf(m_scanInfo.zEnd  ))   throw std::invalid_argument("bad zEnd  ");
        in >> m_scanInfo.samplePts;         if(m_scanInfo.samplePts>4000)       throw std::invalid_argument("bad samplePts");
        in >> m_scanInfo.sampleFreq;        if(m_scanInfo.sampleFreq>160)       throw std::invalid_argument("bad sampleFreq");
        in >> m_scanInfo.dB;                if(std::isinf(m_scanInfo.dB ))      throw std::invalid_argument("bad dB");
    }
    catch(std::invalid_argument  const& ex)
    {
        QApplication::restoreOverrideCursor();
        QMessageBox::critical(this, QStringLiteral("文件格式不正确"), QStringLiteral("错误代码：")+ex.what());
        in.abortTransaction();
        return;
    }
    if(false == in.commitTransaction())
    {
        QApplication::restoreOverrideCursor();
        qDebug() << __FUNCTION__ << __LINE__ << "read head info failed";
        QMessageBox::critical(this, QStringLiteral("错误"), QStringLiteral("文件头读取失败。"));
        return;
    }

    // 2.2 解析location
    int xDir = (m_scanInfo.xEnd > m_scanInfo.xStart) ? 1 : -1;      Q_UNUSED(xDir);
    int yDir = (m_scanInfo.yEnd > m_scanInfo.yStart) ? 1 : -1;      Q_UNUSED(yDir);
    unsigned int XDIM   = std::abs(m_scanInfo.xEnd - m_scanInfo.xStart) / m_scanInfo.xStep + 2;
    unsigned int YDIM   = std::abs(m_scanInfo.yEnd - m_scanInfo.yStart) / m_scanInfo.yStep +2;
    YDIM = (YDIM % 2) ?  YDIM+1 : YDIM;

    const unsigned int SampleCount = XDIM * YDIM;

    // 保存维度及间距
    m_XDIM = XDIM;
    m_YDIM = YDIM;
    m_xSpacing = m_scanInfo.xStep;
    m_ySpacing = m_scanInfo.yStep;

    // 读取波形数据的进度条
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QProgressDialog progress;
    progress.setMinimumWidth(300);
    progress.setWindowTitle(QStringLiteral("加载3D检测数据"));
    progress.setLabelText(QStringLiteral("正在加载..."));
    progress.setCancelButtonText(QStringLiteral("取消"));
    progress.setRange(0, SampleCount);
    progress.setModal(true);

    // 2.3 读入原始波形数据
    m_dataCScan.resize(SampleCount);
    const unsigned int kProgressInterval = qMax(1u, SampleCount / 100); // 最多更新100次进度

    // 逐C扫描的采样点读取
    for(unsigned int i = 0; i<SampleCount; i++)
    {
        in.startTransaction();

        // 读取CScan.dat的一个采样点的头，
        in >> m_dataCScan[i].index
           >> m_dataCScan[i].time_us
           >> m_dataCScan[i].x
           >> m_dataCScan[i].y
           >> m_dataCScan[i].z;

        // 检查流状态，防止文件意外结束
        if (in.status() != QDataStream::Ok)
        {
            in.abortTransaction();
            QApplication::restoreOverrideCursor();
            QMessageBox::critical(this, QStringLiteral("错误"), QStringLiteral("数据块头部读取失败，文件可能已损坏。"));
            this->_clearScene();
            return;
        }

        // 读取CScan.dat的一个采样点的波形数据，QVector<double>
        in >> m_dataCScan[i].data;

        if (in.status() != QDataStream::Ok)
        {
            in.abortTransaction();
            QApplication::restoreOverrideCursor();
            QMessageBox::critical(this, QStringLiteral("错误"), QStringLiteral("波形数据读取失败。"));
            this->_clearScene();
            return;
        }

        // 填充 size 字段（从实际读取的向量长度获取）
        m_dataCScan[i].size = static_cast<uint32_t>(m_dataCScan[i].data.size());

        // 合理性检查：长度必须不少于采样点数，长度不应超过采样点数
        if (m_dataCScan[i].size < m_scanInfo.samplePts ||
            m_dataCScan[i].size > m_scanInfo.samplePts * 2)
        {
            in.abortTransaction();
            QApplication::restoreOverrideCursor();
            QMessageBox::critical(this, QStringLiteral("错误"), QStringLiteral("数据块大小异常。"));
            this->_clearScene();
            return;
        }

        // 读取结束
        if(false == in.commitTransaction())
        {
            QApplication::restoreOverrideCursor();
            qDebug() << __FUNCTION__ << __LINE__ << "read data failed";
            QMessageBox::information(this, QStringLiteral("加载失败"), QStringLiteral("数据读取失败。"));
            this->_clearScene();
            return;
        }

        // 更新进度条
        if (i % kProgressInterval == 0 || i == SampleCount - 1)
        {
            progress.setValue(i);
            QCoreApplication::processEvents();
        }

        // 取消进度条
        if(progress.wasCanceled())
        {
            QApplication::restoreOverrideCursor();
            this->_clearScene();
            QMessageBox::information(this, QStringLiteral("取消加载"), QStringLiteral("用户取消了数据加载"));
            return;
        }
    }

    // 2.4 读入成功
    QString     res;
    QTextStream info(&res);
    info << "m_scanInfo.xSpeed       = " << m_scanInfo.xSpeed       << "\n";
    info << "m_scanInfo.ySpeed       = " << m_scanInfo.ySpeed       << "\n";
    info << "m_scanInfo.zSpeed       = " << m_scanInfo.zSpeed       << "\n";
    info << "m_scanInfo.xStep        = " << m_scanInfo.xStep        << "\n";
    info << "m_scanInfo.yStep        = " << m_scanInfo.yStep        << "\n";
    info << "m_scanInfo.zStep        = " << m_scanInfo.zStep        << "\n";
    info << "m_scanInfo.xStart       = " << m_scanInfo.xStart       << "\n";
    info << "m_scanInfo.xEnd         = " << m_scanInfo.xEnd         << "\n";
    info << "m_scanInfo.yStart       = " << m_scanInfo.yStart       << "\n";
    info << "m_scanInfo.yEnd         = " << m_scanInfo.yEnd         << "\n";
    info << "m_scanInfo.zStart       = " << m_scanInfo.zStart       << "\n";
    info << "m_scanInfo.zEnd         = " << m_scanInfo.zEnd         << "\n";
    info << "m_scanInfo.bufSize      = " << m_scanInfo.samplePts      << "\n";
    info << "m_scanInfo.samplePeriod = " << m_scanInfo.sampleFreq << "\n";
    info << "m_scanInfo.dB           = " << m_scanInfo.dB           ;
    QApplication::restoreOverrideCursor();
    progress.close();
    QMessageBox::information(this, QStringLiteral("加载成功"), res);
    m_isLoad = true;        // CScan.dat成功加载

    //********************************** 3.三维重建与显示vtk **********************************

    // 3.1 计算体素间距
    float thickAdj = 0.1f;
    float xSpacing = m_scanInfo.xStep;                                          // 扫查步进0.1mm
    float ySpacing = m_scanInfo.yStep;                                          // 扫查步进0.1mm
    float zSpacing = 1.0/m_scanInfo.sampleFreq/1000000*3000000 * thickAdj;      // 深度方向，1个采样点对应_mm = 1s/80MHz * 3000m/s
    m_zSpacing= zSpacing;
    m_samplePtsForThickness = m_scanInfo.samplePts;

    // 初始化进度条
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QProgressDialog progress2;
    progress2.setMinimumWidth(300);
    progress2.setWindowTitle(QStringLiteral("重构3D检测数据"));
    progress2.setLabelText(QStringLiteral("正在重构3D检测数据..."));
    progress2.setCancelButtonText(QStringLiteral("取消"));
    progress2.setRange(0, m_scanInfo.samplePts);
    progress2.setModal(true);

    // 3.2 配置vtk图像数据
    m_imageData->SetOrigin(0,0,0);
    m_imageData->SetDimensions(XDIM, YDIM, m_scanInfo.samplePts);
    m_imageData->AllocateScalars(VTK_UNSIGNED_CHAR, 1);
    m_imageData->SetSpacing(xSpacing, ySpacing, zSpacing);

    const unsigned int kProgressInterval2 = qMax(1u, m_scanInfo.samplePts / 100); // 每 1% 更新一次

    // 3.3 逐C扫描采样点，把m_dataCScan放入m_imageData
    for (unsigned int z = 0; z < m_scanInfo.samplePts; z++)
    {
        for (unsigned int y = 0; y < YDIM; y++)
        {
            for (unsigned int x = 0; x < XDIM; x++)
            {
                unsigned char* ptr = static_cast<unsigned char*>(m_imageData->GetScalarPointer(x, y, z));
                double val = m_dataCScan[x + y * XDIM].data[z];     // 原始数据范围：-2048 ~ 2047
                val = (val + 2048.0) / 4096.0 * 255.0;              // 映射到 [0, 255]
                val = qBound(0.0, val, 255.0);                      // 防止边界溢出
                *ptr = static_cast<unsigned char>(val);
            }
        }

        // 更新进度条
        if (z % kProgressInterval2 == 0 || z == m_scanInfo.samplePts - 1)
        {
            progress2.setValue(z);
            QCoreApplication::processEvents();
        }

        // 取消进度条
        if(progress2.wasCanceled())  // TODO: 应该让dataSet参与进来
        {
            QApplication::restoreOverrideCursor();
            this->_clearScene();
            QMessageBox::information(this, QStringLiteral("取消重构"), QStringLiteral("用户取消了数据重构。"));
            return;
        }
    }
    QApplication::restoreOverrideCursor();
    progress2.close();

    // 2. filter
#if 0//缺陷等值面
    vtkNew<vtkContourFilter> contourFilter;
    contourFilter->SetInputData(m_imageData);
    contourFilter->SetValue(0, 180.0);
    contourFilter->ComputeNormalsOn();
    contourFilter->ComputeScalarsOff();   // 不使用原始标量值着色，用单一颜色

    vtkNew<vtkPolyDataNormals> normals;
    normals->SetInputConnection(contourFilter->GetOutputPort());
    normals->SetFeatureAngle(60.0);

    // 创建一个裁剪平面，原点设在工件中心偏上位置，法向朝下（切除上方）
        vtkNew<vtkPlane> clipPlane;
        double clipOrigin[3] = { 0.0, 0.0, 0.0 };
        // 计算工件厚度方向范围：厚度 = 单程声时 * 声速 = depth_us * soundVelocity
        // 注意：这里使用生成时的计算结果，但因 openFile 中没有传 depth_us，
        // 可以从 m_scanInfo 估算或使用固定值。为通用，我们根据 zSpacing 和 samplePts 估算。
        double totalThickness_mm = m_scanInfo.samplePts * zSpacing;
        // 将裁剪平面设置在工件厚度约 1/4 处（即切除掉表面附近的部分）
        clipOrigin[2] = totalThickness_mm * 0.1;   // 可调整比例，如 0.2 ~ 0.3
        clipPlane->SetOrigin(clipOrigin);
        clipPlane->SetNormal(0.0, 0.0, 1.0);       // 法向朝下，保留 Z < origin 的部分

        vtkNew<vtkClipPolyData> clipper;
        clipper->SetInputConnection(normals->GetOutputPort());
        clipper->SetClipFunction(clipPlane);
        clipper->InsideOutOff();    // 保留法向所指一侧（即下半部分）
        clipper->GenerateClippedOutputOn();

    // 创建 mapper
    vtkNew<vtkPolyDataMapper> surfaceMapper;
    surfaceMapper->SetInputConnection(clipper->GetOutputPort());
    surfaceMapper->ScalarVisibilityOff();

    // 创建 actor 用于缺陷表面
    m_defectSurfaceActor = vtkSmartPointer<vtkActor>::New();
    m_defectSurfaceActor->SetMapper(surfaceMapper);
    m_defectSurfaceActor->GetProperty()->SetColor(1.0, 0.0, 0.0);   // 红色
    m_defectSurfaceActor->GetProperty()->SetOpacity(0.6);           // 半透明，便于观察内部
    m_defectSurfaceActor->GetProperty()->SetRepresentationToSurface();
    m_defectSurfaceActor->GetProperty()->SetInterpolationToPhong();

    m_renderer->AddActor(m_defectSurfaceActor);
#endif

    // 3.4 配置渲染管线
    // mapper
    m_mapper->SetInputData(m_imageData);              // 直接dataSet
    m_mapper->SetLookupTable(m_luts[0]);

    // actor
    m_actor->SetMapper(m_mapper);

    // render
    m_renderer->AddActor(m_actor);
    m_renderer->GetActiveCamera()->SetViewUp(0, 0, -1);
    m_renderer->GetActiveCamera()->SetPosition(3, 4, -2);
    m_renderer->ResetCamera();
    m_renderer->ResetCameraClippingRange();

    // renderWindow
    m_renderWindow->Render();
}

bool QVtkwidget::isLoad() const
{
    return m_isLoad;
}

void QVtkwidget::saveImg(const QString &imgName) const
{
    if (!m_imageData)
    {
        return;
    }

//    int width = m_imageData->GetDimensions()[1];        // = YDIM
//    int height = m_imageData->GetDimensions()[2];       // = samplePts
    int width  = m_imageData->GetDimensions()[0];   // XDIM bug #7
    int height = m_imageData->GetDimensions()[1];   // YDIM
    QImage qimage(width, height, QImage::Format_RGB32);
    QRgb* rgbPtr = reinterpret_cast<QRgb*>(qimage.bits()) + width * (height - 1);
    unsigned char* colorsPtr = reinterpret_cast<unsigned char*>(m_imageData->GetScalarPointer());

    for (int row = 0; row < height; row++)
    {
        for (int col = 0; col < width; col++)
        {
//            *(rgbPtr++) = QColor(colorsPtr[0], colorsPtr[1], colorsPtr[2]).rgb();
            *(rgbPtr++) = QColor(colorsPtr[0], colorsPtr[0], colorsPtr[0]).rgb();   // bug #7
            colorsPtr += m_imageData->GetNumberOfScalarComponents();                // =1
        }
        rgbPtr -= width * 2;
    }

    qimage.save(imgName);
}

void QVtkwidget::changeOpacity(double arg)
{
    if(m_imageData)
    {
        m_actor->GetProperty()->SetOpacity(arg);
        m_renderWindow->Render();
    }
}

void QVtkwidget::imagePlaneSlices(int arg)
{
    // 若体数据尚未加载，直接返回
    if (!m_isLoad || !m_imageData)
        return;

    // 如果平面控件尚未创建，则先进行初始化（仅首次勾选时执行）
    if (!m_planeWidget[0])  // 只要第一个未创建，则认为三个都未创建
    {
        // 创建并配置三个正交平面控件
        vtkSmartPointer<vtkCellPicker> picker = vtkSmartPointer<vtkCellPicker>::New();
        picker->SetTolerance(0.005);
        vtkSmartPointer<vtkProperty> ipwProp = vtkSmartPointer<vtkProperty>::New();
        int imageDims[3];
        m_imageData->GetDimensions(imageDims);

        for (int i = 0; i < 3; i++)
        {
            m_planeWidget[i] = vtkSmartPointer<vtkImagePlaneWidget>::New();
            m_planeWidget[i]->SetInteractor(this->interactor());
            m_planeWidget[i]->SetPicker(picker);
            m_planeWidget[i]->RestrictPlaneToVolumeOn();
            double color[3] = { 0.0, 0.0, 0.0 };
            color[i] = 1.0;
            m_planeWidget[i]->GetPlaneProperty()->SetColor(color);
            m_planeWidget[i]->SetTexturePlaneProperty(ipwProp);
            m_planeWidget[i]->TextureInterpolateOff();
            m_planeWidget[i]->SetResliceInterpolateToLinear();
            m_planeWidget[i]->SetInputData(m_imageData);
            m_planeWidget[i]->SetPlaneOrientation(i);
            m_planeWidget[i]->SetSliceIndex(imageDims[i] / 2);
            m_planeWidget[i]->DisplayTextOn();
            m_planeWidget[i]->SetDefaultRenderer(m_renderer);
            m_planeWidget[i]->SetWindowLevel(255, 127);
        }
    }

    // 根据复选框状态显示或隐藏平面控件
    if (arg)
    {
        for (int i = 0; i < 3; i++)
        {
            if (m_planeWidget[i])
            {
                m_planeWidget[i]->On();
                m_planeWidget[i]->InteractionOn();
            }
        }
    }
    else
    {
        for (int i = 0; i < 3; i++)
        {
            if (m_planeWidget[i])
            {
                m_planeWidget[i]->InteractionOff();
                m_planeWidget[i]->Off();
            }
        }
    }

    m_renderWindow->Render();
}

void QVtkwidget::resetImagePlaneSlices()
{
    int imageDims[3];
    m_imageData->GetDimensions(imageDims);

    for (int i = 0; i < 3; i++)
    {
        m_planeWidget[i]->SetPlaneOrientation(i);
        m_planeWidget[i]->SetSliceIndex(imageDims[i] / 2);
        m_planeWidget[i]->SetWindowLevel(256, 128); // 映射范围(128-256/2, 128+256/2)
    }

    m_renderWindow->Render();
}

int QVtkwidget::create_Simulated_CScan() const
{
    // 初始化CScan.dat的信息头
    ScanInfoHead info;
    info.xSpeed = 6;
    info.ySpeed = 6;
    info.zSpeed = 6;
    info.xStep  = 0.2f;
    info.yStep  = 0.2f;
    info.zStep  = 0.1f;
    info.xStart = 6.0f;
    info.xEnd   = -14.0f;   // 注意：xEnd < xStart，表示负向扫描
    info.yStart = -22.0f;
    info.yEnd   = -2.0f;
    info.zStart = 0.0f;
    info.zEnd   = 0.0f;
    info.samplePts = 2000;
    info.sampleFreq = 80;
    info.dB = 30.0;

    // 使用与读取端完全相同的维度计算
    unsigned int XDIM = static_cast<unsigned int>(std::abs(info.xEnd - info.xStart) / info.xStep) + 2;
    unsigned int YDIM = static_cast<unsigned int>(std::abs(info.yEnd - info.yStart) / info.yStep) + 2;
    YDIM = (YDIM % 2) ? YDIM + 1 : YDIM;


    // 根据起止点确定扫描方向符号
    int xDir = (info.xEnd >= info.xStart) ? 1 : -1;
    int yDir = (info.yEnd >= info.yStart) ? 1 : -1;


    // 工件厚度与声速
    const double thickness_mm = 10.0;
    const double soundVelocity_mm_per_us = 3.0;
    const double depth_us = thickness_mm / soundVelocity_mm_per_us;

    // 圆形缺陷的位置
    float centerX = (info.xStart + info.xEnd) / 2.0f;
    float centerY = (info.yStart + info.yEnd) / 2.0f;
    float defectRadius = 5.0f;
    double defectDepth_us = depth_us / 2.0;

    // 创建文件
    QString fileName = "CScan_Simulated_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".dat";
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly))
    {
        qDebug() << QStringLiteral("无法创建文件");
        return -1;
    }

    QDataStream out(&file);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);

    // 写入文件头（64字节）
    out << info.xSpeed << info.ySpeed << info.zSpeed
        << info.xStep  << info.yStep  << info.zStep
        << info.xStart << info.xEnd
        << info.yStart << info.yEnd
        << info.zStart << info.zEnd
        << info.samplePts
        << info.sampleFreq
        << info.dB;

    // 逐点生成并写入（严格按网格遍历）
    int index = 0;
    for (unsigned int iy = 0; iy < YDIM; ++iy)
    {
        float y = info.yStart + iy * info.yStep * yDir;
        for (unsigned int ix = 0; ix < XDIM; ++ix)
        {
            float x = info.xStart + ix * info.xStep * xDir;

            float dx = x - centerX;
            float dy = y - centerY;
            bool inDefect = ((dx*dx + dy*dy) <= (defectRadius * defectRadius));

            QVector<double> waveform = this->_generateWaveform(depth_us, inDefect, defectDepth_us);

            AscanOneLine_t rec;
            rec.index = index++;
            rec.time_us = 0.0f;
            rec.x = x;
            rec.y = y;
            rec.z = 0.0f;
            out << rec.index << rec.time_us << rec.x << rec.y << rec.z;

#if 1 //不压缩写入
            rec.data = waveform;
            out << rec.data;
#else //压缩写入
            // 1. 将 waveform 转为 QByteArray（二进制）
            QByteArray raw;
            raw.resize(waveform.size() * sizeof(double));
            memcpy(raw.data(), waveform.constData(), raw.size());

            // 2. 压缩（默认使用 zlib，兼容性好）
            QByteArray compressed = qCompress(raw, 9); // 9 为最高压缩级别

            // 3. 先写压缩数据长度，再写压缩数据，方便读取时分配缓冲区
            out << (quint32)compressed.size();
            out.writeRawData(compressed.constData(), compressed.size());
#endif
        }

        if (iy % 10 == 0)
            qDebug() << QStringLiteral("进度：") << iy << "/" << YDIM;
    }

    file.close();
    qDebug() << QStringLiteral("模拟数据文件已生成：") << fileName;

    return 0;
}

int QVtkwidget::create_Simulated_CScan_many() const
{
    // 初始化CScan.dat的信息头
    ScanInfoHead info;
    info.xSpeed = 6;
    info.ySpeed = 6;
    info.zSpeed = 6;
    info.xStep  = 0.2f;
    info.yStep  = 0.2f;
    info.zStep  = 0.1f;
    info.xStart = 6.0f;
    info.xEnd   = -14.0f;   // 注意：xEnd < xStart，表示负向扫描
    info.yStart = -22.0f;
    info.yEnd   = -2.0f;
    info.zStart = 0.0f;
    info.zEnd   = 0.0f;
    info.samplePts = 2000;
    info.sampleFreq = 80;
    info.dB = 30.0;
    const double PI = 3.14159265358979323846;

    // 使用与读取端完全相同的维度计算
    unsigned int XDIM = static_cast<unsigned int>(std::abs(info.xEnd - info.xStart) / info.xStep) + 2;
    unsigned int YDIM = static_cast<unsigned int>(std::abs(info.yEnd - info.yStart) / info.yStep) + 2;
    YDIM = (YDIM % 2) ? YDIM + 1 : YDIM;

    // 根据起止点确定扫描方向符号
    int xDir = (info.xEnd >= info.xStart) ? 1 : -1;
    int yDir = (info.yEnd >= info.yStart) ? 1 : -1;

    // 工件厚度与声速
    const double thickness_mm = 30.0;
    const double soundVelocity_mm_per_us = 3.0;
    const double depth_us = thickness_mm / soundVelocity_mm_per_us;   // 单程声时 ≈3.333 μs

    // ************************************************************
    // 定义多缺陷：2行×3列，共6个缺陷（行=尺寸，列=深度）
    // 增加边界扰动参数，使圆不规则
    // ************************************************************
    struct Defect
    {
        double depth_us;      // 单程声时
        float centerX;
        float centerY;
        float radius;
        // 边界波动参数：有效半径 = radius * (1 + amp * sin(freq * angle + phase))
        float noiseAmp;       // 波动幅度（相对于半径的比例，例如0.2表示±20%）
        float noiseFreq;      // 波动频率（角频率，即一圈内波动的周期数）
        float noisePhase;     // 相位偏移
    };
    QVector<Defect> defects;

    // 扫描区域范围（用于计算放置位置）
    float xMin = qMin(info.xStart, info.xEnd);   // -14.0
    float xMax = qMax(info.xStart, info.xEnd);   //   6.0
    float yMin = qMin(info.yStart, info.yEnd);   // -22.0
    float yMax = qMax(info.yStart, info.yEnd);   //  -2.0

    // 列坐标（对应三个深度：1/8H, 1/2H, 7/8H）
    float colX[3] =
    {
        xMin + (xMax - xMin) * 0.2f,   // 约 -10.0
        (xMin + xMax) * 0.5f,           // 约  -4.0
        xMax - (xMax - xMin) * 0.2f     // 约   2.0
    };

    // 行坐标（对应两种尺寸）
    float rowY[2] =
    {
        yMin + (yMax - yMin) * 0.33f,   // 约 -15.3
        yMax - (yMax - yMin) * 0.33f    // 约  -8.7
    };

    // 三个深度 (1/8H, 1/2H, 7/8H)
    double depths_us[3] =
    {
        depth_us * 1.0 / 8.0,
        depth_us * 1.0 / 2.0,
        depth_us * 7.0 / 8.0
    };

    // 两种半径
    float smallR = 0.5f;
    float largeR = 1.5f;

    // 随机数生成器（用于初始化扰动参数）
    std::srand(static_cast<unsigned int>(std::time(nullptr)));

    // 填充缺陷：行0为小圆，行1为大圆；列0~2对应三个深度
    for (int col = 0; col < 3; ++col)
    {
        // 为每个缺陷生成随机扰动参数（幅度0.1~0.3，频率2~5，相位0~2π）
        float amp1 = 0.01f + 0.002f * (std::rand() / float(RAND_MAX));
        float freq1 = 2.0f + 3.0f * (std::rand() / float(RAND_MAX));
        float phase1 = 2.0f * static_cast<float>(PI) * (std::rand() / float(RAND_MAX));
        defects.append({depths_us[col], colX[col], rowY[0], smallR, amp1, freq1, phase1});

        float amp2 = 0.1f + 0.2f * (std::rand() / float(RAND_MAX));
        float freq2 = 2.0f + 3.0f * (std::rand() / float(RAND_MAX));
        float phase2 = 2.0f * static_cast<float>(PI) * (std::rand() / float(RAND_MAX));
        defects.append({depths_us[col], colX[col], rowY[1], largeR, amp2, freq2, phase2});
    }

    // 创建文件
    QString fileName = "CScan_Simulated_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".dat";
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly))
    {
        qDebug() << QStringLiteral("无法创建文件");
        return -1;
    }

    QDataStream out(&file);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);

    // 写入文件头（64字节）
    out << info.xSpeed << info.ySpeed << info.zSpeed
        << info.xStep  << info.yStep  << info.zStep
        << info.xStart << info.xEnd
        << info.yStart << info.yEnd
        << info.zStart << info.zEnd
        << info.samplePts
        << info.sampleFreq
        << info.dB;

    // 逐点生成并写入（严格按网格遍历）
    int index = 0;
    for (unsigned int iy = 0; iy < YDIM; ++iy)
    {
        float y = info.yStart + iy * info.yStep * yDir;
        for (unsigned int ix = 0; ix < XDIM; ++ix)
        {
            float x = info.xStart + ix * info.xStep * xDir;

            // 判断当前点属于哪个缺陷（取第一个命中的）
            bool inDefect = false;
            double defectDepth_us = 0.0;
            for (const Defect& def : defects)
            {
                float dx = x - def.centerX;
                float dy = y - def.centerY;
                float dist = std::sqrt(dx*dx + dy*dy);
                // 计算极角（atan2 返回 -π 到 π）
                float angle = std::atan2(dy, dx);
                // 有效半径：基础半径 + 正弦扰动
                float effectiveRadius = def.radius * (1.0f + def.noiseAmp * std::sin(def.noiseFreq * angle + def.noisePhase));
                if (dist <= effectiveRadius)
                {
                    inDefect = true;
                    defectDepth_us = def.depth_us;
                    break;
                }
            }

            QVector<double> waveform = this->_generateWaveform(depth_us, inDefect, defectDepth_us);

            AscanOneLine_t rec;
            rec.index = index++;
            rec.time_us = 0.0f;
            rec.x = x;
            rec.y = y;
            rec.z = 0.0f;
            out << rec.index << rec.time_us << rec.x << rec.y << rec.z;

#if 1 //不压缩写入（原逻辑）
            rec.data = waveform;
            out << rec.data;
#else //压缩写入（可选）
            // 1. 将 waveform 转为 QByteArray（二进制）
            QByteArray raw;
            raw.resize(waveform.size() * sizeof(double));
            memcpy(raw.data(), waveform.constData(), raw.size());

            // 2. 压缩（默认使用 zlib，兼容性好）
            QByteArray compressed = qCompress(raw, 9); // 9 为最高压缩级别

            // 3. 先写压缩数据长度，再写压缩数据，方便读取时分配缓冲区
            out << (quint32)compressed.size();
            out.writeRawData(compressed.constData(), compressed.size());
#endif
        }

        if (iy % 10 == 0)
            qDebug() << QStringLiteral("进度：") << iy << "/" << YDIM;
    }

    file.close();
    qDebug() << QStringLiteral("模拟数据文件已生成：") << fileName;

    return 0;
}

int QVtkwidget::create_Simulated_CScan_impact() const
{
    // 初始化CScan.dat的信息头
    ScanInfoHead info;
    info.xSpeed = 6;
    info.ySpeed = 6;
    info.zSpeed = 6;

    // ========== 修改1：根据目标点数和分辨率计算步长和范围 ==========
    const unsigned int TARGET_XDIM = 102;
    const unsigned int TARGET_YDIM = 102;
    const double SPATIAL_RESOLUTION = 0.2;  // mm/点

    info.xStep = static_cast<float>(SPATIAL_RESOLUTION);
    info.yStep = static_cast<float>(SPATIAL_RESOLUTION);
    info.zStep = 0.1f;

    // 计算新范围（保持原扫描中心不变）
    double xRange = (TARGET_XDIM - 1) * SPATIAL_RESOLUTION;  // 157.4 mm
    double yRange = (TARGET_YDIM - 1) * SPATIAL_RESOLUTION;  // 106.0 mm

    // 原中心坐标
    double xCenter = (6.0f + (-14.0f)) / 2.0;   // -4.0 mm
    double yCenter = (-22.0f + (-2.0f)) / 2.0;  // -12.0 mm

    // 新起止坐标（x负向扫描，y正向扫描）
    info.xStart = static_cast<float>(xCenter + xRange / 2.0);   // -4.0 + 78.7 = 74.7 mm
    info.xEnd   = static_cast<float>(xCenter - xRange / 2.0);   // -4.0 - 78.7 = -82.7 mm
    info.yStart = static_cast<float>(yCenter - yRange / 2.0);   // -12.0 - 53.0 = -65.0 mm
    info.yEnd   = static_cast<float>(yCenter + yRange / 2.0);   // -12.0 + 53.0 = 41.0 mm

    info.zStart = 0.0f;
    info.zEnd   = 0.0f;
    info.samplePts = 2000;
    info.sampleFreq = 80;
    info.dB = 30.0;

    // 直接使用目标维度，移除奇偶调整
    unsigned int XDIM = TARGET_XDIM;
    unsigned int YDIM = TARGET_YDIM;

    // 根据起止点确定扫描方向符号
    int xDir = (info.xEnd >= info.xStart) ? 1 : -1;
    int yDir = (info.yEnd >= info.yStart) ? 1 : -1;

    // 工件厚度与声速
    const double thickness_mm = 10.0;
    const double soundVelocity_mm_per_us = 3.0;
    const double depth_us = thickness_mm / soundVelocity_mm_per_us;

    // 圆形缺陷的位置（可根据需要调整）
    float centerX = (info.xStart + info.xEnd) / 2.0f;
    float centerY = (info.yStart + info.yEnd) / 2.0f;
    float defectRadius = 5.0f;
    double defectDepth_us = depth_us / 2.0;

    // 创建文件
    QString fileName = "CScan_Simulated_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".dat";
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly))
    {
        qDebug() << QStringLiteral("无法创建文件");
        return -1;
    }

    QDataStream out(&file);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);

    // 写入文件头（64字节）
    out << info.xSpeed << info.ySpeed << info.zSpeed
        << info.xStep  << info.yStep  << info.zStep
        << info.xStart << info.xEnd
        << info.yStart << info.yEnd
        << info.zStart << info.zEnd
        << info.samplePts
        << info.sampleFreq
        << info.dB;

    // 逐点生成并写入（严格按网格遍历）
    int index = 0;
    for (unsigned int iy = 0; iy < YDIM; ++iy)
    {
        float y = info.yStart + iy * info.yStep * yDir;
        for (unsigned int ix = 0; ix < XDIM; ++ix)
        {
            float x = info.xStart + ix * info.xStep * xDir;

            float dx = x - centerX;
            float dy = y - centerY;
            bool inDefect = ((dx*dx + dy*dy) <= (defectRadius * defectRadius));

            QVector<double> waveform = this->_generateWaveform(depth_us, inDefect, defectDepth_us);

            AscanOneLine_t rec;
            rec.index = index++;
            rec.time_us = 0.0f;
            rec.x = x;
            rec.y = y;
            rec.z = 0.0f;
            rec.data = waveform;

            out << rec.index << rec.time_us << rec.x << rec.y << rec.z << rec.data;
        }

        if (iy % 10 == 0)
            qDebug() << QStringLiteral("进度：") << iy << "/" << YDIM;
    }

    file.close();
    qDebug() << QStringLiteral("模拟数据文件已生成：") << fileName;

    return 0;
}

void QVtkwidget::createDefectSurface()
{
    if (m_defectSurfaceActor)
    {
        m_defectSurfaceActor->SetVisibility(true);
        m_renderWindow->Render();
        return;
    }

    // --- 等值面提取 ---
    vtkNew<vtkContourFilter> contourFilter;
    contourFilter->SetInputData(m_imageData);
    contourFilter->SetValue(0, 180.0);   // 阈值，可根据需要调整
    contourFilter->ComputeNormalsOn();
    contourFilter->ComputeScalarsOff();  // 不使用体素数值着色，用单一颜色

    // --- 法线平滑 ---
    vtkNew<vtkPolyDataNormals> normals;
    normals->SetInputConnection(contourFilter->GetOutputPort());
    normals->SetFeatureAngle(60.0);

    // --- 裁剪平面（固定切除比例，例如总厚度的20%）---
    m_clipPlane = vtkSmartPointer<vtkPlane>::New();
    double totalThickness_mm = m_samplePtsForThickness * m_zSpacing;
    double clipFraction = 0.1;             // 切除顶部20%区域
    double originZ = totalThickness_mm * clipFraction;
    m_clipPlane->SetOrigin(0.0, 0.0, originZ);
    m_clipPlane->SetNormal(0.0, 0.0, 1.0); // 法向朝下，保留 Z >= originZ 的部分

    m_clipper = vtkSmartPointer<vtkClipPolyData>::New();
    m_clipper->SetInputConnection(normals->GetOutputPort());
    m_clipper->SetClipFunction(m_clipPlane);
    m_clipper->InsideOutOff();
    m_clipper->GenerateClippedOutputOn();

    // --- Mapper ---
    vtkNew<vtkPolyDataMapper> surfaceMapper;
    surfaceMapper->SetInputConnection(m_clipper->GetOutputPort());
    surfaceMapper->ScalarVisibilityOff();

    // --- Actor ---
    m_defectSurfaceActor = vtkSmartPointer<vtkActor>::New();
    m_defectSurfaceActor->SetMapper(surfaceMapper);
    m_defectSurfaceActor->GetProperty()->SetColor(1.0, 0.0, 0.0);   // 红色
    m_defectSurfaceActor->GetProperty()->SetOpacity(0.6);           // 半透明
    m_defectSurfaceActor->GetProperty()->SetRepresentationToSurface();
    m_defectSurfaceActor->GetProperty()->SetInterpolationToPhong();
    m_defectSurfaceActor->SetVisibility(true);
    m_defectSurfaceDark = false;

    m_renderer->AddActor(m_defectSurfaceActor);
    m_renderWindow->Render();
}

void QVtkwidget::hideDefectSurface()
{
    if (m_defectSurfaceActor)
    {
        m_defectSurfaceActor->SetVisibility(false);
        m_renderWindow->Render();
    }
}

void QVtkwidget::setPickAscanMode(bool enabled)
{
    m_pickAscanMode = enabled;

    // 当取消模式时，隐藏指示线并关闭A扫描窗口
    if (!enabled)
    {
        this->_hidePickIndicator();               // 只隐藏，不销毁
        if (m_ascanDialog)
        {
            m_ascanDialog->close();
        }
        return;
    }

    // 如果启用模式且指示线尚未创建，则动态创建
    if (!m_pickIndicatorLine)
    {
        m_pickIndicatorLine = vtkSmartPointer<vtkLineSource>::New();
        m_pickIndicatorLine->SetPoint1(0.0, 0.0, 0.0);
        m_pickIndicatorLine->SetPoint2(0.0, 0.0, 1.0);
        m_pickIndicatorLine->Update();

        m_pickIndicatorMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        m_pickIndicatorMapper->SetInputConnection(m_pickIndicatorLine->GetOutputPort());

        m_pickIndicatorActor = vtkSmartPointer<vtkActor>::New();
        m_pickIndicatorActor->SetMapper(m_pickIndicatorMapper);
        m_pickIndicatorActor->GetProperty()->SetColor(0.0, 1.0, 0.0);   // 绿色
        m_pickIndicatorActor->GetProperty()->SetLineWidth(2);
        m_pickIndicatorActor->SetVisibility(false);   // 初始隐藏

        m_renderer->AddActor(m_pickIndicatorActor);
    }

        // 立即弹出 A‑scan 对话框（空波形，坐标为0）
        QVector<double> emptyData;
        this->_showAscanDialog(emptyData, 0.0f, 0.0f);
}

void QVtkwidget::_initLookupTables()
{
    vtkNew<vtkLookupTable> grayScaleLut;
    grayScaleLut->SetHueRange(0, 0);
    grayScaleLut->SetSaturationRange(0, 0);
    grayScaleLut->SetValueRange(0.2, 1.0);
    grayScaleLut->SetNumberOfColors(256);
    grayScaleLut->SetHueRange(0.0, 0.667);
    grayScaleLut->Build();
    m_luts.push_back(grayScaleLut);

    vtkNew<vtkLookupTable> rainbowBlueRedLut;
    rainbowBlueRedLut->SetNumberOfColors(256);
    rainbowBlueRedLut->SetHueRange(0.667, 0.0);
    rainbowBlueRedLut->SetHueRange(1.0, 0.0);
    rainbowBlueRedLut->SetValueRange(-0, +2000);
    rainbowBlueRedLut->Build();
    m_luts.push_back(rainbowBlueRedLut);

    vtkNew<vtkLookupTable> rainbowRedBlueLut;
    rainbowRedBlueLut->SetNumberOfColors(256);
    rainbowRedBlueLut->SetHueRange(0.0, 0.667);
    rainbowRedBlueLut->Build();
    m_luts.push_back(rainbowRedBlueLut);

    vtkNew<vtkLookupTable> highContrastLut;
    highContrastLut->SetNumberOfColors(256);
    highContrastLut->Build();
    for (int l = 0; l < 16; ++l)
    {
        highContrastLut->SetTableValue(l * 16, 1, 0, 0, 1);
        highContrastLut->SetTableValue(l * 16 + 1, 0, 1, 0, 1);
        highContrastLut->SetTableValue(l * 16 + 2, 0, 0, 1, 1);
        highContrastLut->SetTableValue(l * 16 + 3, 0, 0, 0, 1);
    }
    m_luts.push_back(highContrastLut);
}

void QVtkwidget::_clearScene()
{
    // 关掉A扫描对话框
    this->_closeAscanDialog();

    // 1. 清除原始扫描数据
    m_dataCScan.clear();
    m_dataCScan.squeeze();

    // 2. 从渲染器中移除当前 Actor
    if (m_actor && m_renderer)
    {
        m_renderer->RemoveActor(m_actor);
    }

    // 销毁缺陷等值面
    if (m_defectSurfaceActor)
    {
        m_renderer->RemoveActor(m_defectSurfaceActor);
        m_defectSurfaceActor = nullptr;
    }
    m_clipPlane = nullptr;
    m_clipper  = nullptr;

    // 销毁指示线并重置指针
    if (m_pickIndicatorActor)
    {
        m_renderer->RemoveActor(m_pickIndicatorActor);
        m_pickIndicatorActor = nullptr;
    }
    m_pickIndicatorLine = nullptr;
    m_pickIndicatorMapper = nullptr;

    // 重置扫查坐标
    m_XDIM = 0;
    m_YDIM = 0;
    m_xSpacing = 0.0;
    m_ySpacing = 0.0;


    // 3. 关闭并清理三个正交剖切面 Widget
    for (int i = 0; i < 3; ++i)
    {
        if (m_planeWidget[i])
        {
            m_planeWidget[i]->Off();
            m_planeWidget[i]->SetInteractor(nullptr);
            m_planeWidget[i] = nullptr;
        }
    }

    // 4. 重新创建 VTK 图像数据对象
    m_imageData = vtkSmartPointer<vtkImageData>::New();
    m_mapper = vtkSmartPointer<vtkDataSetMapper>::New();
    m_actor = vtkSmartPointer<vtkActor>::New();
    m_actor->SetMapper(m_mapper);

    // 7. 重置加载标志与文件名
    m_isLoad = false;
    m_fileName.clear();

    // 8. 刷新渲染窗口，清空显示
    if (m_renderWindow)
    {
        m_renderWindow->Render();
        m_renderer->ResetCamera();
        m_renderer->ResetCameraClippingRange();
    }
}

// 生成模拟 A 扫描波形（带缺陷）
QVector<double> QVtkwidget::_generateWaveform(double depth_us, bool hasDefect, double defectDepth_us) const
{
    const int numPts = 2000;
    const double samplePeriod = 1.0 / 80.0;  // 80 MHz -> 0.0125 us
    QVector<double> waveform(numPts, 0.0);

    // 随机噪声基底
    for (int i = 0; i < numPts; ++i)
        waveform[i] = 5.0 * (rand() / double(RAND_MAX) - 0.5);

    auto addPulse = [&](double centerTime_us, double amplitude, double pulseWidth_us)
    {
        int centerIdx = static_cast<int>(centerTime_us / samplePeriod);
        int halfWidth = static_cast<int>(pulseWidth_us / samplePeriod);
        for (int i = -halfWidth; i <= halfWidth; ++i)
        {
            int idx = centerIdx + i;
            if (idx >= 0 && idx < numPts)
            {
                double t = i * samplePeriod;
                double envelope = exp(-0.5 * pow(t / (pulseWidth_us / 2.3548), 2));
                waveform[idx] += amplitude * envelope;
            }
        }
    };

    // 表面回波（约 0.5 us）
    addPulse(0.5, 1500.0, 0.2);

    // 底面回波时间 = 2 * depth_us（双程）
    double bottomTime_us = 2.0 * depth_us;
    double bottomAmp = hasDefect ? 800.0 : 1500.0;
    addPulse(bottomTime_us, bottomAmp, 0.2);

    // 缺陷回波（如果存在）
    if (hasDefect)
    {
        // 缺陷回波时间也应为双程（往返）
        double defectTime_us = 2.0 * defectDepth_us;
        if (defectTime_us > 0.5 && defectTime_us < bottomTime_us)
        {
            addPulse(defectTime_us, 1200.0, 0.2);
        }
    }

    return waveform;
}

void QVtkwidget::_showAscanDialog(const QVector<double> &data, float worldX, float worldY)
{
    // 已存在对话框 → 更新
    if (m_ascanDialog && m_ascanPlot)
    {
        m_ascanDialog->setWindowTitle(QString("A-Scan at (%1, %2) mm")
                                     .arg(worldX, 0, 'f', 2).arg(worldY, 0, 'f', 2));

        if (data.isEmpty())
        {
            m_ascanPlot->graph(0)->data()->clear();
        }
        else
        {
            const double samplePeriod = 1.0 / 80.0;
            QVector<double> time(data.size());
            for (int i = 0; i < data.size(); ++i)  time[i] = i * samplePeriod;
            m_ascanPlot->graph(0)->setData(time, data);
        }
        m_ascanPlot->rescaleAxes();
        m_ascanPlot->replot();
        m_ascanDialog->show();
        m_ascanDialog->raise();
        m_ascanDialog->activateWindow();
        return;
    }

    // *** 新建对话框 ***
    QDialog* dlg = new QDialog(this);
    dlg->setWindowTitle(QString("A-Scan at (%1, %2) mm")
                        .arg(worldX, 0, 'f', 2).arg(worldY, 0, 'f', 2));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->resize(600, 400);

    QVBoxLayout* layout = new QVBoxLayout(dlg);
    QCustomPlot* plot = new QCustomPlot(dlg);
    layout->addWidget(plot);

    plot->addGraph();
    plot->graph(0)->setName("A-Scan");
    plot->xAxis->setLabel("Time (us)");
    plot->yAxis->setLabel("Amplitude");

    if (!data.isEmpty())
    {
        const double samplePeriod = 1.0 / 80.0;
        QVector<double> time(data.size());
        for (int i = 0; i < data.size(); ++i)  time[i] = i * samplePeriod;
        plot->graph(0)->setData(time, data);
    }
    plot->rescaleAxes();
    plot->replot();

    m_ascanDialog = dlg;
    m_ascanPlot = plot;

    // *** 关闭对话框时清理 ***
    connect(dlg, &QDialog::finished, this,
        [this]()
        {
            m_ascanDialog = nullptr;
            m_ascanPlot = nullptr;
            this->_hidePickIndicator();
            m_pickAscanMode = false;

            // *** 新增/修改：查找顶层窗口中的复选框并取消选中 ***
            QWidget* topWin = this->window();
            if (topWin) {
                QCheckBox* cb = topWin->findChild<QCheckBox*>("checkBox_selectAscanPt");
                if (cb) {
                    cb->blockSignals(true);
                    cb->setChecked(false);
                    cb->blockSignals(false);
                }
            }
        });

    dlg->show();
}

void QVtkwidget::_closeAscanDialog()
{
    if (m_ascanDialog)
    {
        m_ascanDialog->close();   // finished 信号会自动清理指针
    }
}

void QVtkwidget::_updatePickIndicator(double worldX, double worldY)
{
    if (!m_pickIndicatorLine || !m_pickIndicatorActor) return;

    double bounds[6];
    m_imageData->GetBounds(bounds);
    double zMin = bounds[4];
    double zMax = bounds[5];

    m_pickIndicatorLine->SetPoint1(worldX, worldY, zMin);
    m_pickIndicatorLine->SetPoint2(worldX, worldY, zMax);
    m_pickIndicatorLine->Update();

    m_pickIndicatorActor->SetVisibility(true);
    m_renderWindow->Render();
}

void QVtkwidget::_hidePickIndicator()
{
    if (m_pickIndicatorActor)
    {
        m_pickIndicatorActor->SetVisibility(false);
        m_renderWindow->Render();
    }
}

void QVtkwidget::slot_clicked(vtkObject *, unsigned long, void *, void *)
{
    qDebug() << "Clicked.";

    int* clickPos = m_renderWindow->GetInteractor()->GetEventPosition();
    double px = clickPos[0];
    double py = clickPos[1];

    // 根据模式设置体渲染拾取状态
    bool wasPickable = true;
    if (m_actor) {
        wasPickable = m_actor->GetPickable();
        m_actor->SetPickable(m_pickAscanMode ? 1 : 0);
    }

    vtkPropPicker* propPicker = vtkPropPicker::SafeDownCast(
        m_renderWindow->GetInteractor()->GetPicker());
    if (propPicker) {
        propPicker->Pick(px, py, 0, m_renderer);
    }

    if (m_actor) {
        m_actor->SetPickable(wasPickable);
    }

    vtkActor* pickedActor = propPicker ? propPicker->GetActor() : nullptr;
    double picked[3] = {0.0, 0.0, 0.0};
    if (propPicker) {
        propPicker->GetPickPosition(picked);
    }

    // 处理拾取
    if (pickedActor)
    {
        // *** 新增/修改：点击体渲染且处于 A 扫描模式 ***
        if (pickedActor == m_actor.GetPointer() && m_pickAscanMode)
        {
            int ix = static_cast<int>((picked[0] - 0.0) / m_xSpacing + 0.5);
            ix = qBound(0, ix, static_cast<int>(m_XDIM) - 1);
            int iy = static_cast<int>((picked[1] - 0.0) / m_ySpacing + 0.5);
            iy = qBound(0, iy, static_cast<int>(m_YDIM) - 1);

            int idx = iy * static_cast<int>(m_XDIM) + ix;
            if (idx >= 0 && idx < m_dataCScan.size())
            {
                const AscanOneLine_t& line = m_dataCScan[idx];
                this->_showAscanDialog(line.data, static_cast<float>(picked[0]), static_cast<float>(picked[1]));
                this->_updatePickIndicator(picked[0], picked[1]);
            }
        }
        // *** 原有：缺陷等值面颜色切换 ***
        else if (pickedActor == m_defectSurfaceActor.GetPointer())
        {
            if (m_defectSurfaceDark)
            {
                m_defectSurfaceActor->GetProperty()->SetColor(1.0, 0.0, 0.0);
                m_defectSurfaceDark = false;
            }
            else
            {
                m_defectSurfaceActor->GetProperty()->SetColor(0.6, 0.0, 0.0);
                m_defectSurfaceDark = true;
            }
            m_renderWindow->Render();
        }
    }
}
