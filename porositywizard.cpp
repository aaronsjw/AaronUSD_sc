#include "porositywizard.h"
#include "mainwindow.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QRadioButton>
#include <QButtonGroup>
#include <QTreeWidget>
#include <QPushButton>
#include <QLabel>
#include <QInputDialog>
#include <QMessageBox>
#include <QColor>
#include <QPen>
#include <QFrame>
#include <QFont>
#include <cmath>
#include <QCoreApplication>
#include <QFile>
#include <QJsonObject>
#include <QJsonDocument>
#include <QDoubleSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QHeaderView>
#include <QTimer>
#include <algorithm>

static const int kLeftStretch  = 382;
static const int kMiddleSpace  = 12;
static const int kRightStretch = 618;

// json对象--结构体
static PoroCurveParams poroCurveParamsFromJson(const QJsonObject& o)
{
    PoroCurveParams p;

    p.K0           = o.value(QStringLiteral("K0")).toDouble(p.K0);
    p.K1           = o.value(QStringLiteral("K1")).toDouble(p.K1);
    p.K2           = o.value(QStringLiteral("K2")).toDouble(p.K2);
    p.C0           = o.value(QStringLiteral("C0")).toDouble(p.C0);
    p.C1           = o.value(QStringLiteral("C1")).toDouble(p.C1);
    p.A0           = o.value(QStringLiteral("A0")).toDouble(p.A0);
    p.A1           = o.value(QStringLiteral("A1")).toDouble(p.A1);
    p.A2           = o.value(QStringLiteral("A2")).toDouble(p.A2);
    p.A3           = o.value(QStringLiteral("A3")).toDouble(p.A3);
    p.A4           = o.value(QStringLiteral("A4")).toDouble(p.A4);
    p.reserved0    = o.value(QStringLiteral("reserved0")).toDouble(p.reserved0);

    p.Dl           = o.value(QStringLiteral("Dl")).toDouble(p.Dl);
    p.Dh           = o.value(QStringLiteral("Dh")).toDouble(p.Dh);
    p.useDh        = o.value(QStringLiteral("useDh")).toBool(p.useDh);

    p.slopeLow     = o.value(QStringLiteral("slopeLow")).toDouble(p.slopeLow);
    p.interceptLow = o.value(QStringLiteral("interceptLow")).toDouble(p.interceptLow);
    p.thresholdQ   = o.value(QStringLiteral("thresholdQ")).toDouble(p.thresholdQ);
    p.interceptHigh= o.value(QStringLiteral("interceptHigh")).toDouble(p.interceptHigh);

    p.pMax         = o.value(QStringLiteral("pMax")).toDouble(p.pMax);
    return p;
}

static QCustomPlot* makePlot(const QString& xLab, const QString& yLab)
{
    auto *p = new QCustomPlot;
    p->setMinimumSize(240, 240);
    p->xAxis->setLabel(xLab);
    p->yAxis->setLabel(yLab);
    p->axisRect()->setupFullAxesBox(true);

    p->legend->setVisible(true);
    QFont lf = p->legend->font();
    lf.setPointSize(qMax(7, lf.pointSize() - 2));
    p->legend->setFont(lf);
    p->legend->setBrush(QColor(255, 255, 255, 190));
    p->legend->setBorderPen(QPen(QColor(180, 180, 180)));

    p->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom);
    return p;
}

// rescale 后给坐标轴留 8% 余量，否则端点贴边会被裁掉
static void rescaleWithMargin(QCustomPlot* p, double margin = 0.08)
{
    p->rescaleAxes();
    const QCPRange rx = p->xAxis->range();
    const QCPRange ry = p->yAxis->range();
    const double dx = (rx.size() > 0.0 ? rx.size() : 1.0) * margin;
    const double dy = (ry.size() > 0.0 ? ry.size() : 1.0) * margin;
    p->xAxis->setRange(qMax(0.0, rx.lower - dx), rx.upper + dx);   // 不显示负的 P
    p->yAxis->setRange(ry.lower - dy, ry.upper + dy);
}

// ============================ PorosityWizard ============================
#pragma region 向导主窗口 {

PorosityWizard::PorosityWizard(MainWindow *mw, QWidget *parent)
    : QWizard(parent), m_mw(mw)
{
    setWizardStyle(QWizard::ClassicStyle);
    setOption(QWizard::NoBackButtonOnStartPage, true);
    setButtonText(QWizard::NextButton,   QStringLiteral("下一步"));
    setButtonText(QWizard::BackButton,   QStringLiteral("上一步"));
    setButtonText(QWizard::FinishButton, QStringLiteral("完成"));
    setButtonText(QWizard::CancelButton, QStringLiteral("取消"));

    // 注册5个页面
    setPage(IdMaterial, new PageMaterial(m_mw));
    setPage(IdStructure, new PageStructure);
    setPage(IdSpeed,    new PageSpeed(m_mw));
    setPage(IdBaseline, new PageBaseline(m_mw));
    setPage(IdCurve,    new PageCurve);
    setStartId(IdMaterial);

    // 页面切换时更新标题
    connect(this, &QWizard::currentIdChanged,
            this, &PorosityWizard::onCurrentIdChanged);
    onCurrentIdChanged(IdMaterial);

    setFixedSize(820, 470);
}

void PorosityWizard::onCurrentIdChanged(int id)
{
    static const QString pageName[5] = {
        QStringLiteral("材料体系"),
        QStringLiteral("结构"),
        QStringLiteral("声速标定"),
        QStringLiteral("零孔隙标定"),
        QStringLiteral("孔隙率曲线")
    };
    const int i = qBound(0, id, 4);
    setWindowTitle(QStringLiteral("孔隙率评估向导 Step %1/5: %2")
                   .arg(i + 1).arg(pageName[i]));
}

#pragma endregion }

// ============================ Step 1/5：材料体系 ============================
#pragma region Step 1/5: 材料体系 {

PageMaterial::PageMaterial(MainWindow *mw, QWidget *parent)
    : QWizardPage(parent), m_mw(mw)
{
    // 材料库Tree
    m_tree = new QTreeWidget(this);
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(false);
    m_tree->setMinimumWidth(200);

    // 按钮
    m_btnNew = new QPushButton(QStringLiteral("新建材料"), this);
    m_btnDel = new QPushButton(QStringLiteral("删除材料"), this);

    auto *left = new QVBoxLayout;
    left->addWidget(new QLabel(QStringLiteral("材料库"), this));
    left->addWidget(m_tree, 1);

    auto *btnRow = new QHBoxLayout;
    btnRow->addWidget(m_btnNew);
    btnRow->addWidget(m_btnDel);
    left->addLayout(btnRow);

    // 厚度簇的衰减曲线
    m_plot = makePlot(QStringLiteral("孔隙率 𝑃(%)"), QStringLiteral("衰减 𝛥(dB)"));

    auto *lay = new QHBoxLayout(this);
    lay->addLayout(left, kLeftStretch);
    lay->addSpacing(kMiddleSpace);
    lay->addWidget(m_plot, kRightStretch);

    connect(m_btnNew, &QPushButton::clicked,
            this, &PageMaterial::onNewMaterial);
    connect(m_btnDel, &QPushButton::clicked,
            this, &PageMaterial::onDeleteMaterial);
    connect(m_tree, &QTreeWidget::itemSelectionChanged,
            this, &PageMaterial::onTreeSelectionChanged);

    this->_loadCurveParams();     // 每次打开向导，重新读取参数
    this->_fillTree();
}

void PageMaterial::_fillTree()
{
    m_tree->clear();
    if(!m_mw) return;

    for(int i = 0; i < m_mw->poroMaterialCount(); ++i)
    {
        const PoroMaterial mat = m_mw->poroMaterialAt(i);
        auto *it = new QTreeWidgetItem(m_tree);
        it->setText(0, mat.name);
        it->setData(0, Qt::UserRole,     i);        // ≥0 = 材料库下标
        it->setData(0, Qt::UserRole + 1, false);    // false = 非"新建"

        // 鼠标悬停
        if(!mat.fullName.isEmpty())
        {
            it->setToolTip(0, mat.fullName);
        }
    }
    if(m_tree->topLevelItemCount() > 0)
    {
        m_tree->setCurrentItem(m_tree->topLevelItem(0));
    }
}

void PageMaterial::onNewMaterial()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this,
                                               QStringLiteral("新建材料"),
                                               QStringLiteral("材料名称："),
                                               QLineEdit::Normal,
                                               QString(),
                                               &ok).trimmed();
    if(!ok || name.isEmpty()) return;

    // 重名检测
    for(int i = 0; i < m_tree->topLevelItemCount(); ++i)
    {
        if(m_tree->topLevelItem(i)->text(0) == name)
        {
            QMessageBox::warning(this, QStringLiteral("重名"),
                                 QStringLiteral("「%1」已存在。").arg(name));
            return;
        }
    }

    // 新建项
    auto *it = new QTreeWidgetItem(m_tree);
    it->setText(0, name);
    it->setData(0, Qt::UserRole,     -1);
    it->setData(0, Qt::UserRole + 1, true);
    m_tree->setCurrentItem(it);
}

void PageMaterial::onDeleteMaterial()
{
    QTreeWidgetItem *it = m_tree->currentItem();
    if(!it)
    {
        QMessageBox::information(this, QStringLiteral("删除材料"),
                                 QStringLiteral("请先在材料库中选择要删除的材料。"));
        return;
    }

    const int  idx   = it->data(0, Qt::UserRole).toInt();
    const bool isNew = it->data(0, Qt::UserRole + 1).toBool();

    // 新建但尚未入库的项：直接从树上移除
    if(isNew || idx < 0)
    {
        delete it;
        if(m_tree->topLevelItemCount() > 0)
            m_tree->setCurrentItem(m_tree->topLevelItem(0));
        else
            _plotEmpty(QStringLiteral("暂无材料"));
        return;
    }

    if(!m_mw) return;

    const PoroMaterial mat = m_mw->poroMaterialAt(idx);

    // 内置材料不能删除
    if(mat.builtin)
    {
        QMessageBox::warning(this, QStringLiteral("不可删除"),
                             QStringLiteral("「%1」是内置材料，不能删除。").arg(mat.name));
        return;
    }

    const auto ret = QMessageBox::question(
                this,
                QStringLiteral("删除材料"),
                QStringLiteral("确定删除材料「%1」吗？\n\n"
                               "删除后会同时从材料库文件中移除。").arg(mat.name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if(ret != QMessageBox::Yes) return;

    if(!m_mw->removePoroMaterial(mat.name))
    {
        QMessageBox::warning(this, QStringLiteral("删除失败"),
                             QStringLiteral("未能删除材料「%1」，"
                                            "请检查材料库文件是否可写。").arg(mat.name));
        return;
    }

    // 从树上删除该项
    m_tree->blockSignals(true);          // ★ 暂停 itemSelectionChanged
    delete it;

    // 修正后续材料库条目的下标
    for(int i = 0; i < m_tree->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem *x = m_tree->topLevelItem(i);
        if(x->data(0, Qt::UserRole + 1).toBool()) continue;   // 新建项跳过
        const int j = x->data(0, Qt::UserRole).toInt();
        if(j > idx) x->setData(0, Qt::UserRole, j - 1);
    }

    // 删除后如果自动没有当前项，补选第一项
    // 仍在 blockSignals 期间，不会触发槽
    if(m_tree->topLevelItemCount() > 0 && !m_tree->currentItem())
        m_tree->setCurrentItem(m_tree->topLevelItem(0));

    m_tree->blockSignals(false);         // 恢复信号

    // 索引已经修正完，这里只刷新一次右侧曲线
    if(m_tree->topLevelItemCount() > 0)
        onTreeSelectionChanged();
    else
        _plotEmpty(QStringLiteral("暂无材料"));
}

void PageMaterial::onTreeSelectionChanged()
{
    QTreeWidgetItem *it = m_tree->currentItem();
    if(!it)
    {
        _plotEmpty(QStringLiteral("请选择材料"));
        return;
    }

    const int  idx   = it->data(0, Qt::UserRole).toInt();
    const bool isNew = it->data(0, Qt::UserRole + 1).toBool();
    if(isNew || idx < 0)
    {
        _plotEmpty(QStringLiteral("新材料（暂无曲线）"));
        return;
    }

    if(m_mw && m_mw->poroMaterialAt(idx).useFormula)
    {
        this->_plotFormulaMaterial(idx);
        return;
    }
    _plotMaterial(idx);
}

void PageMaterial::_plotEmpty(const QString& tip)
{
    m_plot->clearGraphs();
    m_plot->clearItems();
    m_plot->legend->setVisible(false);

    auto *t = new QCPItemText(m_plot);
    t->setPositionAlignment(Qt::AlignCenter);
    t->position->setType(QCPItemPosition::ptAxisRectRatio);
    t->position->setCoords(0.5, 0.5);
    t->setText(tip);
    t->setColor(QColor(140, 140, 140));
    m_plot->replot();
}

void PageMaterial::_plotMaterial(int libIndex)
{
    m_plot->clearGraphs();
    m_plot->clearItems();
    m_plot->legend->setVisible(true);

    if(!m_mw) { m_plot->replot(); return; }
    const PoroMaterial mat = m_mw->poroMaterialAt(libIndex);

    int gi = 0;

    // 每个厚度
    for(const PoroCurve& c : mat.curves)
    {
        QVector<double> xs, ys;
        for(const QPointF& p : c.pts)
        {
            xs << p.y();
            ys << p.x();
        }   // X=P(%), Y=Δrel(dB)

        if(xs.isEmpty()) continue;

        auto *g = m_plot->addGraph();
        g->setData(xs, ys);
        g->setPen(QPen(QColor::fromHsv((gi * 47) % 360, 190, 190), 2));
        g->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssCircle, 5));
        g->setName(QStringLiteral("%1 mm").arg(c.h, 0, 'g', 4));
        ++gi;
    }
    rescaleWithMargin(m_plot);
    m_plot->replot();
}

void PageMaterial::_plotFormulaMaterial(int libIndex)
{
    Q_UNUSED(libIndex)

    m_plot->clearGraphs();
    m_plot->clearItems();
    m_plot->legend->setVisible(true);

    const PoroCurveParams& p = m_curveParams;

    if(p.A0 <= 0.0 || p.K0 <= 0.0 ||
            p.slopeLow <= 0.0 || p.thresholdQ <= 0.0)
    {
        _plotEmpty(QStringLiteral("默认（曲线参数无效）"));
        return;
    }

    // MUT-1 结果偏置：主路径 +Dl；部分分支再 +Dh
    const double offset = p.Dl + (p.useDh ? p.Dh : 0.0);

    // 由横轴上限 pMax 反推 qMax
    const double pKnee = p.slopeLow * p.thresholdQ + p.interceptLow + offset;
    double qMax = 0.0;
    if(p.pMax <= pKnee)
        qMax = (p.pMax - p.interceptLow - offset) / p.slopeLow;
    else
        qMax = p.pMax + p.interceptHigh - offset;   // P = q - interceptHigh + offset
    if(qMax <= 0.0)
        qMax = p.thresholdQ;

    const int N = 300;
    QVector<double> xs, ys;             // X = P%，Y = 相对衰减 Δ(dB)
    xs.reserve(N + 1);
    ys.reserve(N + 1);

    // att = Δ + 20lg(K0) − K1  ⇒  Δ = att − 20lg(K0) + K1
    const double kLog = 20.0 * std::log10(p.K0);

    for(int i = 0; i <= N; ++i)
    {
        const double q = qMax * i / N;

        // MUT-1：Vc = q<=thresholdQ ? slopeLow*q+interceptLow : q-interceptHigh
        //       再 +Dl(+Dh)
        double P = (q <= p.thresholdQ)
                ? (p.slopeLow * q + p.interceptLow + offset)
                : (q - p.interceptHigh + offset);
        if(P < 0.0) P = 0.0;        // 与 MUT-1 的下限保护一致

        const double att   = 2.0 * p.A0 * q;          // MUT-1 内部 att
        const double delta = att - kLog + p.K1;       // 原始 Δ = 20lg(Iw/Bw)

        xs << P;
        ys << delta;
    }

    auto *g = m_plot->addGraph();
    g->setData(xs, ys);
    g->setPen(QPen(QColor(60, 160, 60), 2, Qt::DashLine));
    g->setName(QStringLiteral("MUT-1"));

    rescaleWithMargin(m_plot);
    m_plot->replot();
}

void PageMaterial::_loadCurveParams()
{
    const QString path = QCoreApplication::applicationDirPath()
            + QStringLiteral("/data/porosity_curve_params.json");

    QFile f(path);

    if(!f.exists())
    {
        QMessageBox::warning(
                    this,
                    QStringLiteral("参数文件缺失"),
                    QStringLiteral("未找到孔隙率曲线参数文件：\n%1\n\n"
                                   "本次将使用程序内置默认参数。\n"
                                   "请把文件放到该目录后，重新打开向导。").arg(path));
        return;
    }

    if(!f.open(QIODevice::ReadOnly))
    {
        QMessageBox::warning(
                    this,
                    QStringLiteral("参数文件读取失败"),
                    QStringLiteral("无法读取：\n%1\n\n%2").arg(path, f.errorString()));
        return;
    }

    const QByteArray data = f.readAll();
    f.close();

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    const QJsonObject o = doc.object();

    if(err.error != QJsonParseError::NoError || o.isEmpty())
    {
        QMessageBox::warning(
                    this,
                    QStringLiteral("参数文件格式错误"),
                    QStringLiteral("文件不是有效的 JSON 对象：\n%1\n\n%2")
                    .arg(path, err.errorString()));
        return;
    }

    m_curveParams = poroCurveParamsFromJson(o);
}

bool PageMaterial::validatePage()
{
    QTreeWidgetItem *it = m_tree->currentItem();
    if(!it)
    {
        QMessageBox::warning(this, QStringLiteral("请选择材料"),
                             QStringLiteral("请在材料库中选择一个材料，或点「新建材料」。"));
        return false;
    }
    auto *w = static_cast<PorosityWizard*>(wizard());
    w->setMaterialName(it->text(0));
    w->setLibMaterial(!it->data(0, Qt::UserRole + 1).toBool());   // 新建 ⇒ false
    return true;
}

int PageMaterial::nextId() const
{
    return PorosityWizard::IdStructure;            // Step 1 恒定进入 Step 2
}

#pragma endregion }

// ============================ Step 2/5：结构工艺 ============================
#pragma region Step 2/5: 结构工艺 {

PageStructure::PageStructure(QWidget *parent) : QWizardPage(parent)
{
    auto *left = new QVBoxLayout;

    // 1.工件结构
    left->addWidget(new QLabel(QStringLiteral("工件结构"), this));
    static const QStringList structs = {
        QStringLiteral("平板"),
        QStringLiteral("变厚度"),
        QStringLiteral("R区"),
        QStringLiteral("板板胶接"),
        QStringLiteral("板芯胶接"),
        QStringLiteral("混叠铺层")
    };
    m_structGroup = new QButtonGroup(this);
    for(int i = 0; i < structs.size(); ++i)
    {
        auto *r = new QRadioButton(structs[i], this);
        if(i == 0) r->setChecked(true);
        m_structGroup->addButton(r, i);
        left->addWidget(r);
        connect(r, &QRadioButton::toggled, this, &PageStructure::onStructureChanged);
    }

    // 2.成型工艺
    left->addSpacing(14);
    left->addWidget(new QLabel(QStringLiteral("成型工艺"), this));
    static const QStringList procs = {
        QStringLiteral("热压罐"),
        QStringLiteral("模压"),
        QStringLiteral("RTM"),
        QStringLiteral("真空导入(VARI)"),
        QStringLiteral("缠绕"),
        QStringLiteral("自动铺放(ATL·AFP)"),
        QStringLiteral("其他")
    };
    auto *procGroup = new QButtonGroup(this);
    for(int i = 0; i < procs.size(); ++i)
    {
        auto *r = new QRadioButton(procs[i], this);
        if(i == 0) r->setChecked(true);
        procGroup->addButton(r, i);
        left->addWidget(r);
    }
    left->addStretch();

    // 右侧：结构示意图
    m_diagram = new QLabel(this);
    m_diagram->setAlignment(Qt::AlignCenter);
    m_diagram->setWordWrap(true);
    m_diagram->setFrameShape(QFrame::StyledPanel);
    m_diagram->setMinimumSize(260, 260);

    auto *lay = new QHBoxLayout(this);
    lay->addLayout(left, kLeftStretch);
    lay->addSpacing(kMiddleSpace);
    lay->addWidget(m_diagram, kRightStretch);

    onStructureChanged();
}

void PageStructure::onStructureChanged()
{
    auto *b = m_structGroup ? m_structGroup->checkedButton() : nullptr;
    m_diagram->setText(QStringLiteral("【结构示意图占位】\n\n%1\n\n(W6 换成实图)")
                       .arg(b ? b->text() : QString()));
}

int PageStructure::nextId() const
{
    auto *w = static_cast<PorosityWizard*>(wizard());

    return w->isLibMaterial() ?             // 已有材料？
                -1 :                        // 没有下一步，完成
                PorosityWizard::IdSpeed;    // 下一步
}

#pragma endregion }

// ============================ Step 3/5：声速标定（W2） ============================
#pragma region Step 3/5: 声速标定 {

PageSpeed::PageSpeed(MainWindow *mw, QWidget *parent)
    : QWizardPage(parent), m_mw(mw)
{
    // 左侧控件区****
    auto *left = new QVBoxLayout;

    // 实时数据放最上面
    m_lblLive = new QLabel(QStringLiteral("当前𝛥𝑡:--"), this);
    m_lblLive->setWordWrap(true);
    QFont liveFont = m_lblLive->font();
    liveFont.setFamily(QStringLiteral("Times New Roman"));
    m_lblLive->setFont(liveFont);
    left->addWidget(m_lblLive);

    m_lblFit = new QLabel(this);
    m_lblFit->setWordWrap(true);
    m_lblFit->setTextFormat(Qt::PlainText);
    m_lblFit->setFont(liveFont);
    left->addWidget(m_lblFit);

    // 实时数据与方法选择之间的分割线
    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    left->addWidget(line);

    // 方法1：由厚度标定声速（单选框）
    m_radioCalib = new QRadioButton(QStringLiteral("方法1：由厚度标定声速"), this);
    left->addWidget(m_radioCalib);

    auto *hThk = new QHBoxLayout;
    hThk->addWidget(new QLabel(QStringLiteral("实测厚度："), this));
    m_dSpinThk = new QDoubleSpinBox(this);
    m_dSpinThk->setRange(0.1, 500.0);
    m_dSpinThk->setDecimals(1);
    m_dSpinThk->setSingleStep(0.1);
    m_dSpinThk->setValue(5.0);
    m_dSpinThk->setSuffix(QStringLiteral("mm"));
    m_dSpinThk->setFixedWidth(100);
    hThk->addWidget(m_dSpinThk, 1);
    m_btnCapture = new QPushButton(QStringLiteral("采样"), this);
    m_btnCapture->setFixedWidth(100);
    hThk->addWidget(m_btnCapture);
    left->addLayout(hThk);

    // 采样表格
    m_table = new QTableWidget(0, 4, this);
    m_table->setHorizontalHeaderLabels({QStringLiteral("No."),
                                        QStringLiteral("h (mm)"),
                                        QStringLiteral("Δt (µs)"),
                                        QStringLiteral("c (m/s)")});

    QFont headerFont(QStringLiteral("Times New Roman"));
    headerFont.setPointSize(8);
    headerFont.setItalic(false);
    for(int i = 0; i <= 3; ++i)          // 包含 No. 列
    {
        if(QTableWidgetItem *it = m_table->horizontalHeaderItem(i))
        {
            it->setFont(headerFont);
            it->setTextAlignment(Qt::AlignCenter);
        }
    }

    m_table->setFont(QFont(QStringLiteral("Times New Roman"), 8));
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 40);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(20);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setMinimumWidth(0);
    m_table->horizontalHeader()->setMinimumSectionSize(24);
    left->addWidget(m_table, 1);

    auto *hBtn = new QHBoxLayout;
    m_btnDel   = new QPushButton(QStringLiteral("删除选中"), this);
    m_btnClear = new QPushButton(QStringLiteral("清空"), this);
    m_btnDel->setFixedWidth(100);
    m_btnClear->setFixedWidth(100);
    hBtn->addStretch();
    hBtn->addWidget(m_btnDel);
    hBtn->addWidget(m_btnClear);
    left->addLayout(hBtn);

    // 方法2：直接输入声速（单选框）
    m_radioManual = new QRadioButton(QStringLiteral("方法2：直接输入声速"), this);
    left->addWidget(m_radioManual);

    auto *speedMethodGroup = new QButtonGroup(this);
    speedMethodGroup->addButton(m_radioCalib);
    speedMethodGroup->addButton(m_radioManual);
    m_radioCalib->setChecked(true);          // 默认方法1

    auto *hMan = new QHBoxLayout;
    hMan->addWidget(new QLabel(QStringLiteral("输入声速："), this));

    m_dSpinManual = new QDoubleSpinBox(this);
    m_dSpinManual->setRange(1000.0, 10000.0);
    m_dSpinManual->setDecimals(0);
    m_dSpinManual->setSingleStep(10.0);
    m_dSpinManual->setValue(3000.0);
    m_dSpinManual->setFixedWidth(100);
    m_dSpinManual->setSuffix(QStringLiteral("m/s"));
    hMan->addWidget(m_dSpinManual);
    left->addLayout(hMan);

    // 右侧曲线图****
    m_plot = makePlot(QStringLiteral("Δt (µs)"), QStringLiteral("h (mm)"));

    // 刻度数字：Times New Roman 正体
    QFont tickFont(QStringLiteral("Times New Roman"));
    tickFont.setPointSize(9);
    m_plot->xAxis->setTickLabelFont(tickFont);
    m_plot->yAxis->setTickLabelFont(tickFont);
    m_plot->xAxis2->setTickLabelFont(tickFont);
    m_plot->yAxis2->setTickLabelFont(tickFont);

    // 轴标题：Times New Roman
    QFont labelFont = tickFont;
    labelFont.setItalic(false);
    m_plot->xAxis->setLabelFont(labelFont);
    m_plot->yAxis->setLabelFont(labelFont);
    m_plot->axisRect()->insetLayout()->setInsetAlignment(0, Qt::AlignBottom | Qt::AlignRight);
    auto *lay = new QHBoxLayout(this);
    lay->addLayout(left, kLeftStretch);
    lay->addSpacing(kMiddleSpace);
    lay->addWidget(m_plot, kRightStretch);

    connect(m_btnCapture, &QPushButton::clicked, this, &PageSpeed::onCapture);
    connect(m_btnDel,     &QPushButton::clicked, this, &PageSpeed::onDeleteRow);
    connect(m_btnClear,   &QPushButton::clicked, this, &PageSpeed::onClearRows);
    connect(m_radioManual, &QRadioButton::toggled,this, &PageSpeed::onSpeedMethodChanged);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &PageSpeed::_updatePlot);

    m_liveTimer = new QTimer(this);
    m_liveTimer->setInterval(200);
    connect(m_liveTimer, &QTimer::timeout, this, &PageSpeed::onLiveTick);
    m_liveTimer->start();

    onSpeedMethodChanged();      // 初始化方法1/2的控件状态
    _refreshFit();
}

void PageSpeed::onLiveTick()
{
    // 计时器刷新
    double dt = 0.0;
    if(m_mw && m_mw->poroTimeDiff(dt))
    {
        // 已设置闸门
        m_lblLive->setText(QStringLiteral("当前 𝛥𝑡: %1 µs").arg(dt, 0, 'f', 3));
    }
    else
    {
        m_lblLive->setText(QStringLiteral("当前 𝛥𝑡: --（设置界波、底波闸门）"));
    }

    _updateSpeedLabel();         // 声速 c 实时刷新
}

void PageSpeed::onCapture()
{
    double dt = 0.0;
    if(!m_mw || !m_mw->poroTimeDiff(dt))
    {
        QMessageBox::warning(this, QStringLiteral("采样失败"),
                             QStringLiteral("未取到 𝛥𝑡：\n请确认界波(F)、底波(B)两个闸门"
                                            "都已套住回波，且底波时刻晚于界波。"));
        return;
    }

    const double h = m_dSpinThk->value();   // 输入实测厚度，千分尺等
    if(h <= 0.0) return;

    const double ci = 2000.0 * h / dt;
    if(ci < 1000.0 || ci > 10000.0)
    {
        QMessageBox::warning(this, QStringLiteral("声速不合理"),
                             QStringLiteral("本次计算 c = %1 m/s，超出 1000~10000 m/s。\n"
                                            "请确认闸门是否套住回波，需调整后重新采样。")
                             .arg(ci, 0, 'f', 0));
        return;
    }

    m_pts.append(QPointF(h, dt));       // (h mm, Δt µs)
    _refreshFit();
}

void PageSpeed::onDeleteRow()
{
    const int r = m_table->currentRow();
    if(r < 0 || r >= m_pts.size()) return;
    m_pts.remove(r);
    _refreshFit();
}

void PageSpeed::onClearRows()
{
    m_pts.clear();
    _refreshFit();
}

double PageSpeed::_fitSpeed(bool* ok) const
{
    if(ok) *ok = false;
    if(m_pts.isEmpty()) return 0.0;

    double sxy = 0.0, sxx = 0.0;
    for(const QPointF& p : m_pts)
    {
        const double h  = p.x();
        const double dt = p.y();
        sxy += h * dt;
        sxx += dt * dt;
    }
    if(sxx <= 0.0) return 0.0;

    if(ok) *ok = true;

    // c [m/s] = 2 × h[mm] × 10⁻³ / (Δt[µs] × 10⁻⁶)
    //         = 2 × h/Δt × 10³
    //         = 2000 × h / Δt
    return 2000.0 * (sxy / sxx);
}

void PageSpeed::_refreshFit()
{
    m_table->setRowCount(m_pts.size());
    for(int i = 0; i < m_pts.size(); ++i)
    {
        const double h  = m_pts[i].x();
        const double dt = m_pts[i].y();
        m_table->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));                   // No.
        m_table->setItem(i, 1, new QTableWidgetItem(QString::number(h,  'f', 3)));              // h
        m_table->setItem(i, 2, new QTableWidgetItem(QString::number(dt, 'f', 3)));              // Δt
        m_table->setItem(i, 3, new QTableWidgetItem(QString::number(2000.0 * h / dt, 'f', 0))); // 单点声速c
    }

    // 所有单元格居中
    for(int row = 0; row < m_table->rowCount(); ++row)
    {
        for(int col = 0; col < m_table->columnCount(); ++col)
        {
            if(QTableWidgetItem *it = m_table->item(row, col))
                it->setTextAlignment(Qt::AlignCenter);
        }
    }

    _updateSpeedLabel();
    _updatePlot();
}

void PageSpeed::onSpeedMethodChanged()
{
    const bool byCalib = m_radioCalib->isChecked();

    // 方法1：采样/表格可用，手输禁用
    m_dSpinThk->setEnabled(byCalib);
    m_btnCapture->setEnabled(byCalib);
    m_table->setEnabled(byCalib);
    m_btnDel->setEnabled(byCalib);
    m_btnClear->setEnabled(byCalib);

    // 方法2：只能手输
    m_dSpinManual->setEnabled(!byCalib);

    _updateSpeedLabel();
}

void PageSpeed::_updateSpeedLabel()
{
    if(m_radioManual->isChecked())
    {
        m_lblFit->setText(QStringLiteral("声速 c: %1 m/s")
                          .arg(m_dSpinManual->value(), 0, 'f', 0));
        return;
    }

    bool ok = false;
    const double c = _fitSpeed(&ok);
    m_lblFit->setText(ok ? QStringLiteral("声速 c: %1 m/s").arg(c, 0, 'f', 0)
                         : QStringLiteral("声速 c: --"));
}

void PageSpeed::_updatePlot()
{
    m_plot->clearGraphs();
    if(m_pts.isEmpty()) { m_plot->replot(); return; }

    QVector<double> xs, ys;             // X=Δt, Y=h
    for(const QPointF& p : m_pts) { xs << p.y(); ys << p.x(); }

    // 散点图
    auto *gp = m_plot->addGraph();
    gp->setPen(QPen(Qt::NoPen));
    gp->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc,
                                        QColor(200, 60, 60),
                                        QColor(200, 60, 60), 6));
    gp->setData(xs, ys);
    gp->setName(QStringLiteral("实测点"));

    bool ok = false;
    const double c = _fitSpeed(&ok);

    // 拟合曲线
    if(ok && c > 0.0)
    {
        const double xMax = *std::max_element(xs.constBegin(), xs.constEnd()) * 1.05;
        QVector<double> fx, fy;
        fx << 0.0 << xMax;
        fy << 0.0 << (c / 2000.0) * xMax;

        auto *gf = m_plot->addGraph();
        gf->setPen(QPen(QColor(60, 160, 60), 2));
        gf->setData(fx, fy);
        gf->setName(QStringLiteral("声速拟合"));
    }

    // 表格选中行高亮
    const int row = m_table->currentRow();
    if(row >= 0 && row < xs.size())
    {
        auto *gh = m_plot->addGraph();
        gh->setPen(QPen(QColor(255, 200, 0), 2));
        gh->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc, QColor(255, 200, 0), QColor(255, 255, 0), 12));
        gh->setData(QVector<double>() << xs[row], QVector<double>() << ys[row]);
        gh->removeFromLegend();          // 不增加图例项
    }

    rescaleWithMargin(m_plot);
    m_plot->replot();
}

bool PageSpeed::validatePage()
{
    double c = 0.0;

    if(m_radioManual->isChecked())
    {
        c = m_dSpinManual->value();          // 方法2：手输
    }
    else
    {
        bool ok = false;
        c = _fitSpeed(&ok);                  // 方法1：拟合
        if(!ok)
        {
            QMessageBox::warning(this, QStringLiteral("声速标定"),
                                 QStringLiteral("请先采样至少 1 个厚度点，"
                                                "或改用方法2手输声速。"));
            return false;
        }
    }

    // 声速不合理
    if(c < 1000.0 || c > 10000.0)
    {
        QMessageBox::warning(this, QStringLiteral("声速不合理"),
                             QStringLiteral("𝑐 = %1 m/s 超出 1000~10000 m/s，"
                                            "请检查闸门或输入。").arg(c, 0, 'f', 0));
        return false;
    }

    auto *w = static_cast<PorosityWizard*>(wizard());
    w->setSpeedCalib(m_pts, c);
    return true;
}

int PageSpeed::nextId() const
{
    return PorosityWizard::IdBaseline;
}

#pragma endregion }

// ============================ Step 4/5：零孔隙标定（W3） ============================
#pragma region Step 4/5: 零孔隙标定 {

PageBaseline::PageBaseline(MainWindow *mw, QWidget *parent)
    : QWizardPage(parent), m_mw(mw)
{
    auto *left = new QVBoxLayout;

    // 1. 实时数值：三个独立 label，上下排列
    m_lblDelta = new QLabel(QStringLiteral("相对衰减 Δ: --"), this);
    m_lblF     = new QLabel(QStringLiteral("界波幅值 F: --"), this);
    m_lblB     = new QLabel(QStringLiteral("底波幅值 B: --"), this);

    // 字体与 W2 的“当前Δt”一致
    QFont liveFont = m_lblDelta->font();
    liveFont.setFamily(QStringLiteral("Times New Roman"));
    m_lblDelta->setFont(liveFont);
    m_lblF->setFont(liveFont);
    m_lblB->setFont(liveFont);

    left->addWidget(m_lblDelta);
    left->addWidget(m_lblF);
    left->addWidget(m_lblB);

    // 实时数据与方法选择之间的分割线
    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    left->addWidget(line);

    // 2. 方法1：基于声速
    m_radioSpeed = new QRadioButton(QStringLiteral("方法1：基于声速"), this);
    left->addWidget(m_radioSpeed);

    // 3. 方法2：基于厚度 + 厚度输入框同一行
    auto *hThk = new QHBoxLayout;
    m_radioThk = new QRadioButton(QStringLiteral("方法2：基于厚度"), this);
    hThk->addWidget(m_radioThk);

    m_dSpinThk = new QDoubleSpinBox(this);
    m_dSpinThk->setRange(0.1, 500.0);
    m_dSpinThk->setDecimals(1);
    m_dSpinThk->setSingleStep(0.1);
    m_dSpinThk->setValue(5.0);
    m_dSpinThk->setSuffix(QStringLiteral("mm"));
    m_dSpinThk->setFixedWidth(100);
    hThk->addWidget(m_dSpinThk, 1);
    left->addLayout(hThk);

    // 4. 两个方法互斥，默认方法1
    auto *methodGroup = new QButtonGroup(this);
    methodGroup->addButton(m_radioSpeed);
    methodGroup->addButton(m_radioThk);
    m_radioSpeed->setChecked(true);

    // 5. 采样按钮单独一行，靠右
    auto *hCap = new QHBoxLayout;
    hCap->addStretch();
    m_btnCapture = new QPushButton(QStringLiteral("采样"), this);
    m_btnCapture->setFixedWidth(100);
    hCap->addWidget(m_btnCapture);
    left->addLayout(hCap);

//    auto *hMethod = new QHBoxLayout;

//    m_radioThk   = new QRadioButton(QStringLiteral("方法1：基于厚度"), this);
//    m_radioSpeed = new QRadioButton(QStringLiteral("方法2：基于声速"), this);
//    m_radioThk->setChecked(true);

//    auto *methodGroup = new QButtonGroup(this);
//    methodGroup->addButton(m_radioThk);
//    methodGroup->addButton(m_radioSpeed);

//    hMethod->addWidget(m_radioThk);
//    hMethod->addWidget(m_radioSpeed);
//    hMethod->addStretch();
//    left->addLayout(hMethod);

//    m_lblLive = new QLabel(QStringLiteral("当前 Δ：--"), this);
//    m_lblLive->setWordWrap(true);
//    left->addWidget(m_lblLive);

//    auto *hThk = new QHBoxLayout;
//    hThk->addWidget(new QLabel(QStringLiteral("基于厚度："), this));
//    m_dSpinThk = new QDoubleSpinBox(this);
//    m_dSpinThk->setRange(0.1, 500.0);
//    m_dSpinThk->setDecimals(1);
//    m_dSpinThk->setSingleStep(0.1);
//    m_dSpinThk->setValue(5.0);
//    m_dSpinThk->setSuffix(QStringLiteral("mm"));
//    m_dSpinThk->setFixedWidth(100);
//    hThk->addWidget(m_dSpinThk, 1);

//    m_btnCapture = new QPushButton(QStringLiteral("采样"), this);
//    m_btnCapture->setFixedWidth(100);
//    hThk->addWidget(m_btnCapture);
//    left->addLayout(hThk);

    m_table = new QTableWidget(0, 5, this);
    m_table->setHorizontalHeaderLabels({QStringLiteral("No."),
                                        QStringLiteral("h (mm)"),
                                        QStringLiteral("Δ (dB)"),
                                        QStringLiteral("F (%)"),
                                        QStringLiteral("B (%)")});

    // 表头字体与声速标定页一致
    QFont headerFont(QStringLiteral("Times New Roman"));
    headerFont.setPointSize(8);
    headerFont.setItalic(false);
    for(int i = 0; i <= 4; ++i)          // 包含 No. 列
    {
        if(QTableWidgetItem *it = m_table->horizontalHeaderItem(i))
        {
            it->setFont(headerFont);
            it->setTextAlignment(Qt::AlignCenter);
        }
    }

    m_table->setFont(QFont(QStringLiteral("Times New Roman"), 8));

    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 40);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(20);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setMinimumWidth(0);
    m_table->setMaximumHeight(160);
    m_table->horizontalHeader()->setMinimumSectionSize(24);
    left->addWidget(m_table, 1);

    auto *hBtn = new QHBoxLayout;
    m_btnDel   = new QPushButton(QStringLiteral("删除选中"), this);
    m_btnClear = new QPushButton(QStringLiteral("清空"), this);
    m_btnDel->setFixedWidth(100);
    m_btnClear->setFixedWidth(100);
    hBtn->addStretch();
    hBtn->addWidget(m_btnDel);
    hBtn->addWidget(m_btnClear);
    left->addLayout(hBtn);
    left->addStretch();

//    m_lblFit = new QLabel(this);
//    m_lblFit->setWordWrap(true);
//    left->addWidget(m_lblFit);

    m_plot = makePlot(QStringLiteral("h (mm)"), QStringLiteral("Δ (dB)"));
    m_plot->axisRect()->insetLayout()->setInsetAlignment(
                0, Qt::AlignBottom | Qt::AlignRight);

    auto *lay = new QHBoxLayout(this);
    lay->addLayout(left, kLeftStretch);
    lay->addSpacing(kMiddleSpace);
    lay->addWidget(m_plot, kRightStretch);

    connect(m_btnCapture, &QPushButton::clicked, this, &PageBaseline::onCapture);
    connect(m_btnDel,     &QPushButton::clicked, this, &PageBaseline::onDeleteRow);
    connect(m_btnClear,   &QPushButton::clicked, this, &PageBaseline::onClearRows);
    connect(m_radioSpeed, &QRadioButton::toggled, this, &PageBaseline::onMethodChanged);

    m_liveTimer = new QTimer(this);
    m_liveTimer->setInterval(200);
    connect(m_liveTimer, &QTimer::timeout, this, &PageBaseline::onLiveTick);
    m_liveTimer->start();

    onMethodChanged();      // 设置方法1/2的初始控件状态
    _refreshPlot();
}

void PageBaseline::onLiveTick()
{
    double delta = 0.0, aF = 0.0, aB = 0.0;
    if(m_mw && m_mw->poroAttenuation(delta, aF, aB))
    {
        m_lblDelta->setText(QStringLiteral("相对衰减 Δ: %1 dB")
                            .arg(delta, 0, 'f', 2));
        m_lblF->setText(QStringLiteral("界波幅值 F: %1%")
                        .arg(aF * 100.0 / 2048.0, 0, 'f', 1));
        m_lblB->setText(QStringLiteral("底波幅值 B: %1%")
                        .arg(aB * 100.0 / 2048.0, 0, 'f', 1));
    }
    else
    {
        m_lblDelta->setText(QStringLiteral("相对衰减 Δ: --"));
        m_lblF->setText(QStringLiteral("界波幅值 F: --"));
        m_lblB->setText(QStringLiteral("底波幅值 B: --"));
    }

    if(m_radioSpeed->isChecked())
        _updateThicknessFromSpeed();
}

void PageBaseline::onMethodChanged()
{
    const bool byThickness = m_radioThk->isChecked();

    // 方法2：厚度自动计算，不允许手改
    m_dSpinThk->setEnabled(byThickness);

    if(!byThickness)
        _updateThicknessFromSpeed();
}

void PageBaseline::onCapture()
{
    double delta = 0.0, aF = 0.0, aB = 0.0;
    if(!m_mw || !m_mw->poroAttenuation(delta, aF, aB))
    {
        QMessageBox::warning(this, QStringLiteral("采点失败"),
                             QStringLiteral("未取到界/底波幅值：\n"
                                            "请确认界波(F)、底波(B)闸门都已套住回波。"));
        return;
    }

    // 限幅检查
    const double FS = 2048.0;
    const double clipLevel = FS * 0.995;      // ≈ 2037.8，12位实际最大值2047
    if(aF >= clipLevel || aB >= clipLevel)
    {
        QMessageBox::warning(this, QStringLiteral("幅值超量限"),
                             QStringLiteral("界波或底波幅值已达到满量程（100%）。\n"
                                            "请降低 dB 后重新采样。"));
        return;
    }

    // 厚度取值
    double h;
    if(m_radioSpeed->isChecked())
    {
        double dt = 0.0;
        if(!m_mw || !m_mw->poroTimeDiff(dt))
        {
            QMessageBox::warning(this, QStringLiteral("采点失败"),
                                 QStringLiteral("未取到 Δt，无法按声速计算厚度。"));
            return;
        }

        auto *w = static_cast<PorosityWizard*>(wizard());
        h = w->soundSpeed() * dt / 2000.0;
        m_dSpinThk->setValue(h);
    }
    else
    {
        h = m_dSpinThk->value();
    }
    if(h <= 0.0) return;

    BasePt p;
    p.h     = h;
    p.delta = delta;
    p.aF    = aF;
    p.aB    = aB;
    m_pts.append(p);
    _refreshPlot();
}

void PageBaseline::onDeleteRow()
{
    const int r = m_table->currentRow();
    if(r < 0 || r >= m_pts.size()) return;
    m_pts.remove(r);
    _refreshPlot();
}

void PageBaseline::onClearRows()
{
    m_pts.clear();
    _refreshPlot();
}

void PageBaseline::_fitLine(bool* ok, double& a, double& b) const
{
    if(ok) *ok = false;
    if(m_pts.size() < 2) return;

    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    for(const BasePt& p : m_pts)
    {
        sx  += p.h;
        sy  += p.delta;
        sxx += p.h * p.h;
        sxy += p.h * p.delta;
    }

    const double n   = m_pts.size();
    const double den = n * sxx - sx * sx;
    if(qAbs(den) < 1e-12) return;

    a = (n * sxy - sx * sy) / den;
    b = (sy - a * sx) / n;
    if(ok) *ok = true;
}

void PageBaseline::_updateThicknessFromSpeed()
{
    auto *w = static_cast<PorosityWizard*>(wizard());
    if(!w || !m_mw) return;

    double dt = 0.0;
    if(!m_mw->poroTimeDiff(dt) || dt <= 0.0) return;

    // h = c·Δt/2000，c 来自 W2
    const double h = w->soundSpeed() * dt / 2000.0;
    if(h > 0.0)
        m_dSpinThk->setValue(h);
}

void PageBaseline::_refreshPlot()
{
    m_table->setRowCount(m_pts.size());
    for(int i = 0; i < m_pts.size(); ++i)
    {
        const BasePt& p = m_pts[i];
        m_table->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
        m_table->setItem(i, 1, new QTableWidgetItem(QString::number(p.h, 'f', 2)));
        m_table->setItem(i, 2, new QTableWidgetItem(QString::number(p.delta, 'f', 2)));
        m_table->setItem(i, 3, new QTableWidgetItem(QString::number(p.aF * 100.0 / 2048.0, 'f', 1)));
        m_table->setItem(i, 4, new QTableWidgetItem(QString::number(p.aB * 100.0 / 2048.0, 'f', 1)));
    }

    // 所有单元格居中
    for(int row = 0; row < m_table->rowCount(); ++row)
    {
        for(int col = 0; col < m_table->columnCount(); ++col)
        {
            if(QTableWidgetItem *it = m_table->item(row, col))
                it->setTextAlignment(Qt::AlignCenter);
        }
    }

    m_plot->clearGraphs();
    if(m_pts.isEmpty()) { m_plot->replot(); return; }

    QVector<double> xs, ys;
    for(const BasePt& p : m_pts) { xs << p.h; ys << p.delta; }

    // Y 轴范围：统计采样点的 min/max，0 也纳入参考
    double yMin = 0.0;
    double yMax = 0.0;
    for(double v : ys)
    {
        yMin = qMin(yMin, v);
        yMax = qMax(yMax, v);
    }

    auto *gp = m_plot->addGraph();
    gp->setPen(QPen(Qt::NoPen));
    gp->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc,
                                        QColor(200, 60, 60),
                                        QColor(200, 60, 60), 6));
    gp->setData(xs, ys);
    gp->setName(QStringLiteral("实测点"));

    if(xs.size() >= 2)
    {
        bool ok = false;
        double a = 0.0, b = 0.0;
        _fitLine(&ok, a, b);
        if(ok)
        {
            const double hmin = *std::min_element(xs.constBegin(), xs.constEnd());
            const double hmax = *std::max_element(xs.constBegin(), xs.constEnd());

            QVector<double> fx, fy;
            fx << hmin << hmax;
            fy << a * hmin + b << a * hmax + b;

            // 趋势线端点也纳入 Y 范围
            yMin = qMin(yMin, fy[0]);
            yMin = qMin(yMin, fy[1]);
            yMax = qMax(yMax, fy[0]);
            yMax = qMax(yMax, fy[1]);

            auto *gf = m_plot->addGraph();
            gf->setPen(QPen(QColor(60, 160, 60), 2));
            gf->setData(fx, fy);
            gf->setName(QStringLiteral("参考趋势线"));
        }
    }

    rescaleWithMargin(m_plot);

    // X 轴从 0 开始，上界覆盖最大采样厚度并留余量
    const double xMax = *std::max_element(xs.constBegin(), xs.constEnd());
    const double xUpper = (xMax > 0.0) ? (xMax + qMax(1.0, xMax * 0.10)) : 1.0;

    // Y 轴按实际范围，允许负值；聚焦探头声束影响，底波可能高于界波
    const double yRange = yMax - yMin;
    const double yPad   = qMax(0.5, yRange * 0.10);

    m_plot->xAxis->setRange(0.0, xUpper);
    m_plot->yAxis->setRange(yMin - yPad, yMax + yPad);
    m_plot->replot();
}

bool PageBaseline::validatePage()
{
    if(m_pts.size() < 2)
    {
        QMessageBox::warning(this, QStringLiteral("零孔隙标定"),
                             QStringLiteral("请至少采集 2 个厚度点，"
                                            "才能建立 Δ₀(h) 插值基线。"));
        return false;
    }

    // 用副本排序，保持 m_pts 与表格行号一致
    QVector<BasePt> sorted = m_pts;
    std::sort(sorted.begin(), sorted.end(),
              [](const BasePt& a, const BasePt& b){ return a.h < b.h; });

    QVector<QPointF> pts;
    pts.reserve(sorted.size());
    for(const BasePt& p : sorted)
        pts.append(QPointF(p.h, p.delta));

    bool ok = false;
    double a = 0.0, b = 0.0;
    _fitLine(&ok, a, b);

    auto *w = static_cast<PorosityWizard*>(wizard());
    w->setBaseline(pts, ok ? a : 0.0, ok ? b : 0.0);
    return true;
}

int PageBaseline::nextId() const
{
    return PorosityWizard::IdCurve;
}
#pragma endregion }

// ============================ Step 5/5：孔隙率曲线（W4） ============================
#pragma region Step 5/5: 孔隙率曲线 {

PageCurve::PageCurve(QWidget *parent) : QWizardPage(parent)
{
    auto *left = new QVBoxLayout;
    auto *lbl = new QLabel(
                QStringLiteral("【W4 待实现】\n按厚度分组，采集对比试块 → 构建 (Δrel, P) 曲线 → 存入材料库。"), this);
    lbl->setWordWrap(true);
    left->addWidget(lbl);
    left->addStretch();

    m_plot = makePlot(QStringLiteral("孔隙率 P (%)"), QStringLiteral("衰减 Δrel (dB)"));

    auto *lay = new QHBoxLayout(this);
    lay->addLayout(left, kLeftStretch);
    lay->addSpacing(kMiddleSpace);
    lay->addWidget(m_plot, kRightStretch);
}

int PageCurve::nextId() const
{
    return -1;
}

#pragma endregion }
