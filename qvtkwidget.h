/**
 * @file    qvtkwidget.h
 * @brief   QVtkwidget 类声明 - 复合材料内部缺陷超声智能三维可视化模块
 *
 * 复合材料内部缺陷超声智能三维可视化软件
 * QVtkwidget 封装了 VTK 三维渲染视图与 Qt 界面的深度集成，实现超声C扫描/体数据
 * 的三维交互显示。独创性地提供了“A扫描拾取模式”，用户可在三维模型表面任意点选，
 * 实时提取该位置沿深度方向的A扫描信号并显示波形曲线。
 *
 * 主要创新点：
 * - 指示线动态创建与复用：指示线及相关 mapper/actor 仅在首次启用时创建，后续
 *   仅控制可见性，有效降低 GPU 资源消耗。
 * - A扫描对话框生命周期管理：采用“按需创建，关闭即释放”的 WA_DeleteOnClose 策略，
 *   自动清理资源并同步主界面状态，避免内存泄漏。
 * - 三维到一维的坐标映射与信号提取，实现所见即所得的点位波形分析。
 *
 * 该模块是软件从“被动三维显示”到“主动一维分析”的关键交互枢纽。
 */

#ifndef QVTKWIDGET_H
#define QVTKWIDGET_H

#include <QWidget>
#include "QVTKOpenGLNativeWidget.h"
#include "vtkLookupTable.h"
#include "vtkImageData.h"
#include "vtkDataSetMapper.h"
#include "vtkActor.h"
#include "vtkResliceImageViewer.h"
#include "vtkImagePlaneWidget.h"
#include "vtkClipPolyData.h"
#include "vtkPropPicker.h"
#include "qcustomplot.h"
#include "vtkLineSource.h"

// CScan.dat的采样点
//      =(int32_t+longlong+float+float+float)+QVector<double>
struct AscanOneLine_t
{
    int32_t             index;
    long long           time_us;
    float               x;
    float               y;
    float               z;              // 36Bytes
    uint32_t            size;           // 没有读入，是通过samplePts计算的
    QVector<double>     data;
};

// CScan.dat的文件头, 64Bytes
struct ScanInfoHead
{
    unsigned int    xSpeed  =0;     // mm/s
    unsigned int    ySpeed  =0;
    unsigned int    zSpeed  =0;
    float           xStep   =0.0f;  // mm，调整后的
    float           yStep   =0.0f;
    float           zStep   =0.0f;
    float           xStart  =0.0f;  // mm
    float           xEnd    =0.0f;
    float           yStart  =0.0f;
    float           yEnd    =0.0f;
    float           zStart  =0.0f;
    float           zEnd    =0.0f;
    unsigned int    samplePts =2000;    // 2000个采样点
    unsigned int    sampleFreq = 80;    // 80MHz
    float           dB      =0.0f;
};



class vtkEventQtSlotConnect;

class QVtkwidget : public QVTKOpenGLNativeWidget
{
    Q_OBJECT
public:
    explicit QVtkwidget(QWidget *parent = nullptr);

private:
    void _initLookupTables();
    void _clearScene();                             // 再次读取CScan.dat时，先执行清理工作
    QVector<double> _generateWaveform(double depth_us, bool hasDefect, double defectDepth_us) const;
    void _showAscanDialog(const QVector<double>& data, float worldX, float worldY);
    void _closeAscanDialog();

    void _updatePickIndicator(double worldX, double worldY);    // 更新AScan指示器
    void _hidePickIndicator();                                  // 隐藏AScan指示器


public:
    void openFile(const QString &fileName);         // vtkTab--打开CScan.dat文件
    bool isLoad() const;
    void saveImg(const QString &imgName) const;     // vtkTab--保存图像
    void changeOpacity(double);                     // vtkTab--改变透明度
    void imagePlaneSlices(int);                     // vtkTab--切片
    void resetImagePlaneSlices();                   // vtkTab--重设切片     TODO: 应该改为最初状态
    int create_Simulated_CScan() const;             // 创建含分层
    int create_Simulated_CScan_many() const;        // 创建6个分层
    int create_Simulated_CScan_impact() const;      // 创建冲击损伤
    void createDefectSurface();                     // 创建缺陷等值面
    void hideDefectSurface();                       // 隐藏缺陷等值面
    void setPickAscanMode(bool enabled);            // 显示AScan窗口

signals:
    void signal_clicked(vtkObject*, unsigned long, void*, void*);

public slots:
    void slot_clicked(vtkObject*, unsigned long, void*, void*);     // vtk窗口交互，鼠标点击事件处理

private:
    std::vector<vtkSmartPointer<vtkLookupTable>> m_luts;

    /* pipeline */
    vtkSmartPointer<vtkImageData>                   m_imageData;
    vtkSmartPointer<vtkDataSetMapper>               m_mapper;
    vtkSmartPointer<vtkActor>                       m_actor;
    vtkSmartPointer<vtkRenderer>                    m_renderer;
    vtkSmartPointer<vtkGenericOpenGLRenderWindow>   m_renderWindow;
    vtkSmartPointer<vtkEventQtSlotConnect>          m_connections;      // 用于将VTK事件与Qt对象的槽函数或信号进行绑定。

    /* 等值面 */
    vtkSmartPointer<vtkActor>                       m_defectSurfaceActor;   // 缺陷等值面
    vtkSmartPointer<vtkPlane>                       m_clipPlane;            // 裁剪器
    vtkSmartPointer<vtkClipPolyData>                m_clipper;

    /* AScan选择指示器管线对象 */
    vtkSmartPointer<vtkActor>                       m_pickIndicatorActor;
    vtkSmartPointer<vtkLineSource>                  m_pickIndicatorLine;
    vtkSmartPointer<vtkPolyDataMapper>              m_pickIndicatorMapper;

    /*slice*/
    vtkSmartPointer<vtkImagePlaneWidget>            m_planeWidget[3];


    bool m_defectSurfaceDark = false;               // 鼠标选中缺陷等值面
    bool m_pickAscanMode = false;                   // 单选框控制，是否进入选取AScan状态
    QDialog* m_ascanDialog = nullptr;               // AScan对话框
    QCustomPlot* m_ascanPlot = nullptr;             // AScan波形图

    QVector<AscanOneLine_t>     m_dataCScan;        // CScan.dat的一个采样点
    ScanInfoHead                m_scanInfo;         // CScan.dat的信息头
    QString                     m_fileName;
    bool                        m_isLoad = false;

    // 鼠标点击，坐标转换所需
    unsigned int    m_XDIM = 0;
    unsigned int    m_YDIM = 0;
    double          m_xSpacing = 0.0;
    double          m_ySpacing = 0.0;
    double          m_zSpacing = 0.0;               // 深度方向的体素间距
    unsigned int    m_samplePtsForThickness = 0;    // 厚度计算的采样点，工件厚度=采样点*体素间距
};

#endif // QVTKWIDGET_H
