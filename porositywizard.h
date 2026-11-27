#ifndef POROSITYWIZARD_H
#define POROSITYWIZARD_H

#include <QWizard>
#include <QWizardPage>
#include <QVector>
#include <QPointF>

class QTreeWidget;
class QPushButton;
class QLabel;
class QRadioButton;
class QButtonGroup;
class QCustomPlot;
class MainWindow;
class QDoubleSpinBox;
class QTableWidget;
class QTimer;


// MUT-1 孔隙率曲线参数
//  <exe>/data/porosity_curve_params.json
struct PoroCurveParams
{
    // 孔隙率调整系数（K2/C0/C1/A1..A4 当前不参与曲线）
    double K0 = 2.4;
    double K1 = 2.66;
    double K2 = 0.0;
    double C0 = 0.0, C1 = 0.0;
    double A0 = 10.0;
    double A1 = 0.0, A2 = 0.0, A3 = 0.0, A4 = 0.0;
    double reserved0 = 0.0;

    // 孔隙率测量修正
    double Dl = 0.0;
    double Dh = 0.0;
    bool   useDh = false;

    // MUT-1 硬编码的分段反解常数
    double slopeLow      = 0.57;
    double interceptLow  = 0.15;
    double thresholdQ    = 1.5;
    double interceptHigh = 0.5;

    // 绘图横轴上限（0 ~ pMax %）
    double pMax = 18.0;
};


/*
* 孔隙率评估向导窗口（超声衰减法）
*   Step 1/5 材料体系
*   Step 2/5 结构
*   Step 3/5 声速标定
*   Step 4/5 零孔隙标定
*   Step 5/5 孔隙率曲线
*/
class PorosityWizard : public QWizard
{
  Q_OBJECT
public:
  enum PoroPage { IdMaterial = 0, IdStructure, IdSpeed, IdBaseline, IdCurve };  // 页面ID

  explicit PorosityWizard(MainWindow *mw, QWidget *parent = nullptr);

  MainWindow* mainWindow()    const { return m_mw; }
  bool        isLibMaterial() const { return m_isLibMaterial; }
  void        setLibMaterial(bool v) { m_isLibMaterial = v; }
  QString     materialName()  const { return m_materialName; }
  void        setMaterialName(const QString& n) { m_materialName = n; }

  // W2 声速标定结果
  QVector<QPointF> speedPts()  const                        { return m_speedPts; }                  // 已采样点，(h mm, Δt µs)
  double           soundSpeed() const                       { return m_soundSpeed; }                // 声速
  void setSpeedCalib(const QVector<QPointF>& pts, double c) { m_speedPts = pts; m_soundSpeed = c; }

  // W3 零孔隙基线结果
  QVector<QPointF> basePts() const { return m_basePts; }   // (h mm, Δ dB)
  double baseA() const { return m_baseA; }
  double baseB() const { return m_baseB; }
  void setBaseline(const QVector<QPointF>& pts, double a, double b)
  { m_basePts = pts; m_baseA = a; m_baseB = b; }


private slots:
  void onCurrentIdChanged(int id);        // 更新窗口标题

private:
  MainWindow *m_mw = nullptr;
  bool        m_isLibMaterial = false;    // 材料库已有材料
  QString     m_materialName;

  // W2 声速标定
  QVector<QPointF> m_speedPts;
  double           m_soundSpeed = 3000.0;

  // W3 零孔隙标定
  QVector<QPointF> m_basePts;
  double           m_baseA = 0.0;
  double           m_baseB = 0.0;
};

// ================= Step 1/5：材料体系 =================
class PageMaterial : public QWizardPage
{
  Q_OBJECT
public:
  explicit PageMaterial(MainWindow *mw, QWidget *parent = nullptr);
  int nextId() const override;      // 下一步进入哪个页面
protected:
  bool validatePage() override;
private slots:
  void onNewMaterial();             // 新建材料按钮
  void onDeleteMaterial();          // 删除材料按钮
  void onTreeSelectionChanged();    // 材料tree选择
private:
  void _fillTree();
  void _plotEmpty(const QString& tip);
  void _plotMaterial(int libIndex);
  void _plotFormulaMaterial(int libIndex);  // 公式模式材料，MUT-1
  void _loadCurveParams();                  // 每次打开向导读取参数文件

  MainWindow  *m_mw     = nullptr;
  QTreeWidget *m_tree   = nullptr;
  QPushButton *m_btnNew = nullptr;
  QPushButton *m_btnDel = nullptr;
  QCustomPlot *m_plot   = nullptr;

  PoroCurveParams   m_curveParams;  // MUT-1曲线参数
};

// ================= Step 2/5：结构 =================
class PageStructure : public QWizardPage
{
  Q_OBJECT
public:
  explicit PageStructure(QWidget *parent = nullptr);
  int nextId() const override;
private slots:
  void onStructureChanged();    // 结构单选框，更新右侧示意图
private:
  QButtonGroup *m_structGroup = nullptr;    // 工件结构组
  QLabel       *m_diagram     = nullptr;
};


// ================= Step 3/5：声速标定 =================
class PageSpeed : public QWizardPage
{
    Q_OBJECT
public:
    explicit PageSpeed(MainWindow *mw, QWidget *parent = nullptr);  // 需要mw获取闸门
    bool validatePage() override;
    int  nextId() const override;
private slots:
    void onCapture();                               // 点击采样
    void onDeleteRow();                             // 删除表格当前行
    void onClearRows();                             // 清空表格
    void onLiveTick();                              // 每200ms定时刷新左上角“当前 Δt”
    void onSpeedMethodChanged();                    // 方法1/2 切换
private:
    void   _refreshFit();                           // 刷新表格、拟合结果、散点图
    void   _updatePlot();                           // 画散点图和过原点拟合线
    double _fitSpeed(bool* ok = nullptr) const;     // 过原点最小二乘
    void   _updateSpeedLabel();                     // 实时刷新“声速 c”
private:
    MainWindow       *m_mw        = nullptr;
    QDoubleSpinBox   *m_dSpinThk  = nullptr;        // 实测厚度输入
    QTableWidget     *m_table     = nullptr;        // 采样表格
    QLabel           *m_lblLive   = nullptr;        // 当前 Δt
    QLabel           *m_lblFit    = nullptr;        // 拟合声速
    QDoubleSpinBox   *m_dSpinManual = nullptr;      // 手动输入声速
    QRadioButton     *m_radioCalib  = nullptr;      // 方法1：由厚度标定
    QRadioButton     *m_radioManual = nullptr;      // 方法2：手输声速
    QPushButton      *m_btnCapture  = nullptr;      // 采样
    QPushButton      *m_btnDel      = nullptr;      // 删除选中
    QPushButton      *m_btnClear    = nullptr;      // 清空表格
    QCustomPlot      *m_plot      = nullptr;        // h–Δt 图
    QTimer           *m_liveTimer = nullptr;        // 实时刷新定时器
    QVector<QPointF> m_pts;                         // 采样点，(h mm, Δt µs)
};

// ================= Step 4/5：零孔隙标定 =================
class PageBaseline : public QWizardPage
{
    Q_OBJECT
public:
    explicit PageBaseline(MainWindow *mw, QWidget *parent = nullptr);
    bool validatePage() override;
    int  nextId() const override;
private slots:
    void onCapture();
    void onDeleteRow();
    void onClearRows();
    void onLiveTick();
    void onMethodChanged();     // 基于厚度/基于声速切换
private:
    void _refreshPlot();
    void _fitLine(bool* ok, double& a, double& b) const;
    void _updateThicknessFromSpeed();       // 方法2：按声速和 Δt 计算厚度

    struct BasePt
    {
        double h;       // 厚度 mm
        double delta;   // Δ dB
        double aF;      // 界波幅值
        double aB;      // 底波幅值
    };

    MainWindow       *m_mw        = nullptr;
    QDoubleSpinBox   *m_dSpinThk  = nullptr;
    QTableWidget     *m_table     = nullptr;
    QLabel           *m_lblDelta  = nullptr;   // 相对衰减
    QLabel           *m_lblF      = nullptr;   // 界波幅值
    QLabel           *m_lblB      = nullptr;   // 底波幅值
    QPushButton      *m_btnCapture= nullptr;
    QPushButton      *m_btnDel    = nullptr;
    QPushButton      *m_btnClear  = nullptr;
    QCustomPlot      *m_plot      = nullptr;
    QTimer           *m_liveTimer = nullptr;
    QRadioButton     *m_radioThk   = nullptr;   // 方法1：基于厚度
    QRadioButton     *m_radioSpeed = nullptr;   // 方法2：基于声速

    QVector<BasePt>   m_pts;
};

// ================= Step 5/5：孔隙率曲线 =================
class PageCurve : public QWizardPage
{
  Q_OBJECT
public:
  explicit PageCurve(QWidget *parent = nullptr);
  int nextId() const override;
private:
  QCustomPlot *m_plot = nullptr;
};

#endif // POROSITYWIZARD_H
