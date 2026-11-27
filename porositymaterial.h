#ifndef POROSITYMATERIAL_H
#define POROSITYMATERIAL_H

/*
* 孔隙率评估
*   材料与标定曲线
*   材料库：<程序目录>/data/porosity_materials.json
*   header-only
*/

#include <QString>
#include <QStringList>
#include <QVector>
#include <QPointF>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QJsonDocument>
#include <QFile>
#include <QDir>
#include <QCoreApplication>
#include <QDebug>

#include <algorithm>
#include <cmath>

/*
 * 材料体系中，同一种厚度对应的衰减曲线
 *  eg. M21-5mm-(相对衰减dB, 孔隙率%)
 *
 */
struct PoroCurve
{
    double           h   = 0.0;   // 厚度 mm
    QVector<QPointF> pts;         // (Δrel dB, P %)，首点恒为(0,0)

    // ------------------------------------------------------------
    // 输入Δrel → 输出P%
    //      在点集内做分段线性插值
    //      ok: 根据相对衰减求孔隙率是否成功
    //      返回 false 的情况：
    //     - 点少于 2 个
    //     - drel 落在点集区间外，只做内插，不做外推
    // ------------------------------------------------------------
    double pAt(double drel, bool* ok = nullptr) const
    {
        if(ok) *ok = false;
        if(pts.size() < 2) return 0.0;
        if(drel < pts.first().x() || drel > pts.last().x()) return 0.0;

        for(int i = 0; i + 1 < pts.size(); ++i)
        {
            // 遍历相邻点对
            const double x0 = pts[i].x();
            const double x1 = pts[i+1].x();
            if(drel <= x1)
            {
                const double y0 = pts[i].y();
                const double y1 = pts[i+1].y();
                if(ok) *ok = true;      // 成功标记
                return (x1 > x0) ? (y0 + (y1 - y0) * (drel - x0) / (x1 - x0)) : y0;
            }
        }
        return 0.0;
    }

    // 输入P%，插值求Δrel
    //  pts 反插值
    //  P 超出本点集端点 ⇒ false
    double drelAt(double p, bool* ok = nullptr) const
    {
        if(ok) *ok = false;
        if(pts.size() < 2) return 0.0;
        if(p < pts.first().y() || p > pts.last().y()) return 0.0;
        for(int i = 0; i + 1 < pts.size(); ++i)
        {
            const double y0 = pts[i].y(), y1 = pts[i+1].y();
            if(p <= y1)
            {
                const double x0 = pts[i].x(), x1 = pts[i+1].x();
                if(ok) *ok = true;
                return (y1 > y0) ? (x0 + (x1 - x0) * (p - y0) / (y1 - y0)) : x0;
            }
        }
        return 0.0;
    }
};


/*
 * 1个材料体系
 *
*/
struct PoroMaterial
{
    QString name;                   // 材料名称，"BA3602" / "M21-复材"
    QString fullName;               // 材料全名："GW800G/BA9918E"
    bool    builtin   = false;      // 是否内置材料
    double  soundSpeed = 3000.0;    // 默认声速，m/s

    QVector<QPointF> speedPts;          // 声速标定点(h mm, Δt µs)
    QVector<QPointF> basePts;           // 零孔基线点(h mm, Δ dB)，按h升序，在不同厚度零孔隙试块上的实测值
    bool    hasBaseline = false;        // 是否做过零孔隙标定
    double  baseA = 0.0, baseB = 0.0;   // 参考趋势线

    QVector<PoroCurve> curves;          // 厚度簇曲线，按h升序

    // 公式模式：MUT-1逆向公式
    bool    useFormula = false;     // MUT-1公式
    double  k0 = 2.4;               // att = 20·lg(k0·IW/BW) − k1
    double  k1 = 2.66;
    double  a0 = 10.0;              // 反射体标准厚度 (mm)；q = att/(2·a0)
    double  c0 = 0.0, c1 = 0.0;     // MF = c0·a0² + c1·a0^1.5 + a2·a0 + a3·a0 + a4
    double  a2 = 0.0, a3 = 0.0, a4 = 0.0;

    // Δ₀(h)：不同厚度的零孔隙基线
    //  h: 厚度
    //  d0: 当前厚度对应的零孔隙率相对衰减
    //      对实测值basePts（h, Δ）进行分段线性插值，
    //      得到不同厚度的零孔隙对应的相对衰减
    //      h 越界 ⇒ 返回 false（不外推）
    bool delta0At(double h, double& d0) const
    {
        const int n = basePts.size();
        if(n == 0) return false;
        if(h < basePts.first().x() || h > basePts.last().x()) return false;
        if(n == 1) { d0 = basePts.first().y(); return true; }
        for(int i = 0; i + 1 < n; ++i)
        {
            const double x0 = basePts[i].x(), x1 = basePts[i+1].x();
            if(h <= x1)
            {
                const double y0 = basePts[i].y(), y1 = basePts[i+1].y();
                d0 = (x1 > x0) ? (y0 + (y1 - y0) * (h - x0) / (x1 - x0)) : y0;
                return true;
            }
        }
        d0 = basePts.last().y();    // 理论上不可达
        return true;
    }

    // 入库前数据自检
    //   公式模式：只要求 a0 > 0（其余参数可以为 0）
    //   曲线模式：
    //     1. 至少一条曲线
    //     2. 每条曲线 ≥ 2 个点
    //     3. 不同厚度曲线不能交叉（同一P下，厚的Δrel应更大）
    //   返回 false 时 why 给出原因
    bool validate(QString* why = nullptr) const
    {
        auto fail = [why](const QString& s) -> bool { if(why) *why = s; return false; };

        // 公式模式：MUT-1
        if(useFormula)
        {
            if(a0 <= 0.0)
                return fail(QStringLiteral("A0（反射体标准厚度）必须 > 0。"));
            if(why)
                why->clear();
            return true;
        }

        //
        if(curves.isEmpty())
            return fail(QStringLiteral("该材料没有任何曲线。"));

        // 逐厚度
        for(const PoroCurve& c : curves)
        {
            if(c.pts.size() < 2)
                return fail(QStringLiteral("厚度%1 mm的曲线不足2个点。")
                            .arg(c.h, 0, 'g', 4));
        }

        // 曲线交叉判定
        for(int i = 0; i < curves.size(); ++i)
            for(int j = i + 1; j < curves.size(); ++j)
            {
                // 同厚度跳过
                if(qAbs(curves[i].h - curves[j].h) < 1e-6)
                    continue;


                const PoroCurve& thin  = (curves[i].h < curves[j].h) ? curves[i] : curves[j];
                const PoroCurve& thick = (curves[i].h < curves[j].h) ? curves[j] : curves[i];

                // 两条曲线 P% 的并集
                QVector<double> pList;
                for(const QPointF& q : thin.pts)  pList << q.y();
                for(const QPointF& q : thick.pts) pList << q.y();

                // 沿孔隙率P%查找
                for(double p : pList)
                {
                    // P=0 是各厚度共用的 0% 锚点，不判定
                    if(p <= 1e-9) continue;

                    bool ok1 = false, ok2 = false;
                    const double d1 = thin .drelAt(p, &ok1);    // P对应薄板的衰减
                    const double d2 = thick.drelAt(p, &ok2);    // P对应厚板的衰减

                    if(!ok1 || !ok2) continue;      // 该P不在两档重叠区间，不允许外推
                    if(d1 >= d2)
                    {
                        return fail(QStringLiteral("厚度%1mm与%2mm的曲线在P=%3%处交叉。")
                                    .arg(thin.h, 0, 'g', 4).arg(thick.h, 0, 'g', 4)
                                    .arg(p, 0, 'g', 4));
                    }
                }
            }

        if(why) why->clear();
        return true;
    }

    // MUT-1公式：根据界波、底波幅值，计算相对衰减
    //  相对衰减量 att = 20·lg(k0·IW/BW) − k1   [dB]
    //  IW/BW 用"界波幅值 / 底波幅值"代入
    double attFromFormula(double IW, double BW) const
    {
        if(IW <= 0.0 || BW <= 0.0) return 0.0;
        return 20.0 * std::log10(k0 * IW / BW) - k1;
    }

    // MUT-1公式：根据相对衰减，计算孔隙率Vc(%)
    //  往返总衰减dB:          att = 20·lg(k0·IW/BW) − k1
    //  衰减系数dB/mm:         q = att / (2·A0)   A0-厚度
    //  孔隙率%:               Vc = q ≤ 1.5 ? q·0.57 + 0.15 + MF : q − 0.5 + MF
    //  随厚度A0变化的修正项%：  MF = c0·A0² + c1·A0^1.5 + a2·A0 + a3·A0 + a4
    //
    //  默认参数：k0=2.4、k1=2.66、A0=10、MF=0
    //  当Δ=0（界波=底波）时，porosity=0.291%，厚度为10mm的零孔隙对应0.291%
    //
    double porosityFromFormula(double IW, double BW, double h_mm = 0.0, bool* ok = nullptr) const
    {
        if(ok) *ok = false;
        if(IW <= 0.0 || BW <= 0.0) return 0.0;

        const double att = attFromFormula(IW, BW);
        if(att <= 0.0) { if(ok) *ok = true; return 0.0; }

        const double A0 = (h_mm > 0.0) ? h_mm : a0;
        if(A0 <= 0.0) return 0.0;

        const double MF = c0 * A0 * A0 + c1 * std::pow(A0, 1.5) + a2 * A0 + a3 * A0 + a4;
        const double q  = att / (2.0 * A0);
        const double vc = (q <= 1.5) ? (q * 0.57 + 0.15 + MF) : (q - 0.5 + MF);

        if(ok) *ok = true;
        return (vc > 0.0) ? vc : 0.0;
    }
};


// ==================== 材料库 I/O ====================
namespace PoroLib
{

// <exe>/data创建目录
inline QString dirPath()
{
    const QString d = QCoreApplication::applicationDirPath() + QStringLiteral("/data");
    QDir().mkpath(d);
    return d;
}

// 孔隙率材料库路径：<exe>/data/porosity_materials.json
inline QString filePath()
{
    return dirPath() + QStringLiteral("/porosity_materials.json");
}

// pts点对序列 ⇄ 字符串： "x,y;x,y;..."
inline QString ptsToStr(const QVector<QPointF>& pts)
{
    QStringList sl;
    sl.reserve(pts.size());
    for(const QPointF& p : pts)
        sl << QStringLiteral("%1,%2").arg(p.x(), 0, 'g', 10).arg(p.y(), 0, 'g', 10);
    return sl.join(QLatin1Char(';'));
}

inline QVector<QPointF> strToPts(const QString& s)
{
    QVector<QPointF> out;
    const QStringList items = s.split(QLatin1Char(';'));
    for(const QString& it : items)
    {
        if(it.trimmed().isEmpty()) continue;
        const QStringList xy = it.split(QLatin1Char(','));
        if(xy.size() != 2) continue;
        bool ok1 = false, ok2 = false;
        const double x = xy[0].trimmed().toDouble(&ok1);
        const double y = xy[1].trimmed().toDouble(&ok2);
        if(ok1 && ok2) out.append(QPointF(x, y));
    }
    return out;
}

// PoroMaterial → QJsonObject
inline QJsonObject toJson(const PoroMaterial& m)
{
    QJsonObject o;
    o["name"]        = m.name;
    o["fullName"]    = m.fullName;
    o["builtin"]     = m.builtin;
    o["soundSpeed"]  = m.soundSpeed;
    o["speedPts"]    = ptsToStr(m.speedPts);
    o["basePts"]     = ptsToStr(m.basePts);
    o["hasBaseline"] = m.hasBaseline;
    o["baseA"]       = m.baseA;
    o["baseB"]       = m.baseB;

    // 公式模式参数
    o["useFormula"]  = m.useFormula;
    o["k0"]          = m.k0;
    o["k1"]          = m.k1;
    o["a0"]          = m.a0;
    o["c0"]          = m.c0;
    o["c1"]          = m.c1;
    o["a2"]          = m.a2;
    o["a3"]          = m.a3;
    o["a4"]          = m.a4;

    QJsonArray cs;      // 曲线数组：[{h: 5.0, pts: "0,0;10.8,1;..."}, ...]
    for(const PoroCurve& c : m.curves)
    {
        QJsonObject co;
        co["h"]   = c.h;
        co["pts"] = ptsToStr(c.pts);
        cs.append(co);
    }
    o["curves"] = cs;
    return o;
}

// QJsonObject → PoroMaterial
inline PoroMaterial fromJson(const QJsonObject& o)
{
    PoroMaterial m;
    m.name        = o.value(QStringLiteral("name")).toString();
    m.fullName    = o.value(QStringLiteral("fullName")).toString();
    m.builtin     = o.value(QStringLiteral("builtin")).toBool(false);
    m.soundSpeed  = o.value(QStringLiteral("soundSpeed")).toDouble(3000.0);
    m.speedPts    = strToPts(o.value(QStringLiteral("speedPts")).toString());
    m.basePts     = strToPts(o.value(QStringLiteral("basePts")).toString());
    m.hasBaseline = o.value(QStringLiteral("hasBaseline")).toBool(false) || !m.basePts.isEmpty();
    m.baseA       = o.value(QStringLiteral("baseA")).toDouble(0.0);
    m.baseB       = o.value(QStringLiteral("baseB")).toDouble(0.0);

    m.useFormula  = o.value(QStringLiteral("useFormula")).toBool(false);
    m.k0          = o.value(QStringLiteral("k0")).toDouble(2.4);
    m.k1          = o.value(QStringLiteral("k1")).toDouble(2.66);
    m.a0          = o.value(QStringLiteral("a0")).toDouble(10.0);
    m.c0          = o.value(QStringLiteral("c0")).toDouble(0.0);
    m.c1          = o.value(QStringLiteral("c1")).toDouble(0.0);
    m.a2          = o.value(QStringLiteral("a2")).toDouble(0.0);
    m.a3          = o.value(QStringLiteral("a3")).toDouble(0.0);
    m.a4          = o.value(QStringLiteral("a4")).toDouble(0.0);

    const QJsonArray cs = o.value(QStringLiteral("curves")).toArray();
    for(const QJsonValue& v : cs)
    {
        const QJsonObject co = v.toObject();
        PoroCurve c;
        c.h   = co.value(QStringLiteral("h")).toDouble();
        c.pts = strToPts(co.value(QStringLiteral("pts")).toString());
        if(!c.pts.isEmpty()) m.curves.append(c);
    }
    std::sort(m.curves.begin(), m.curves.end(),
              [](const PoroCurve& a, const PoroCurve& b){ return a.h < b.h; });
    return m;
}

// 便捷构造：把 "h|Δrel,P;Δrel,P;…" 这种紧凑字符串转成 PoroMaterial
//   rows 每项格式： "厚度|点集"
//   例："5.0|0,0;10.8,1.0;17,1.5;24.3,2.0"
inline PoroMaterial _mk(const QString& name, const QString& fullName, const QStringList& rows)
{
    PoroMaterial m;
    m.name       = name;
    m.fullName   = fullName;
    m.builtin    = true;
    m.soundSpeed = 3000.0;                 // 批准书口径；W2 标定后覆盖
    for(const QString& r : rows)
    {
        const int bar = r.indexOf(QLatin1Char('|'));
        if(bar < 0) continue;
        PoroCurve c;
        c.h   = r.left(bar).toDouble();
        c.pts = strToPts(r.mid(bar + 1));
        if(!c.pts.isEmpty()) m.curves.append(c);
    }
    std::sort(m.curves.begin(), m.curves.end(),
              [](const PoroCurve& a, const PoroCurve& b){ return a.h < b.h; });
    return m;
}

// 内置4套
inline QVector<PoroMaterial> builtinMaterials()
{
    QVector<PoroMaterial> v;

    // ---- MUT-1 ----
    {
        PoroMaterial d;
        d.name       = QStringLiteral("MUT-1");
        d.fullName   = QStringLiteral("MUT-1公式");
        d.builtin    = true;
        d.useFormula = true;
        d.k0 = 2.4;   d.k1 = 2.66;  d.a0 = 10.0;
        d.c0 = 0.0;   d.c1 = 0.0;   d.a2 = 0.0;  d.a3 = 0.0;  d.a4 = 0.0;
        v.append(d);
    }

    v.append(_mk(QStringLiteral("M21-复材"), QStringLiteral("M21/复材"), {
                     QStringLiteral("2.0|0,0;5,1.0;7,1.5;12.3,2.0"),
                     QStringLiteral("5.0|0,0;10.8,1.0;17,1.5;24.3,2.0"),
                     QStringLiteral("7.0|0,0;18.2,1.0;29,1.5"),
                     QStringLiteral("9.0|0,0;23,1.0;37,1.5"),
                     QStringLiteral("12.5|0,0;43,1.0")
                 }));

    v.append(_mk(QStringLiteral("M21-上飞"), QStringLiteral("M21/上飞"), {
                     QStringLiteral("2.0|0,0;6,1.0;10,1.5;15,2.0"),
                     QStringLiteral("4.0|0,0;9,1.0;14,1.5;20,2.0"),
                     QStringLiteral("6.0|0,0;12.2,1.0;19.6,1.5;26,2.0"),
                     QStringLiteral("8.0|0,0;17.9,1.0;29,1.5"),
                     QStringLiteral("12.0|0,0;34,1.0")
                 }));

    v.append(_mk(QStringLiteral("BA3602"), QStringLiteral("GW800G/BA9918E"), {
                     QStringLiteral("1.0|0,0;5.5,1.26;7.6,1.53;15.0,2.08"),
                     QStringLiteral("3.0|0,0;6.8,0.82;8.3,1.01;9.5,1.08;12.3,1.32;17.9,1.69;24.3,2.89"),
                     QStringLiteral("5.0|0,0;10.7,0.53;15.5,1.10;30.8,2.31"),
                     QStringLiteral("7.0|0,0;26.5,1.06;34.5,1.61;41.4,2.30"),
                     QStringLiteral("9.0|0,0;32.9,1.04;49.6,2.33"),
                     QStringLiteral("12.5|0,0;30.3,0.67;50.4,1.26")
                 }));

    v.append(_mk(QStringLiteral("QY9611"), QStringLiteral("ZT7H/QY9611"), {
                     QStringLiteral("1.0|0,0;1.0,1.11;2.75,1.95;3.4,2.66"),
                     QStringLiteral("3.0|0,0;4.95,1.22;11.1,2.85"),
                     QStringLiteral("5.0|0,0;7.0,1.24;17.175,2.70;17.425,2.80"),
                     QStringLiteral("9.0|0,0;13.95,1.44;23.775,3.00"),
                     QStringLiteral("12.5|0,0;13.0,1.20;28.875,2.50;30.0,3.20")
                 }));

    return v;
}

// 保存材料库，到json
inline bool save(const QVector<PoroMaterial>& mats)
{
    QJsonArray arr;
    for(const PoroMaterial& m : mats) arr.append(toJson(m));

    QJsonObject root;
    root[QStringLiteral("version")]   = 1;
    root[QStringLiteral("materials")] = arr;

    QFile f(filePath());
    if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        qWarning() << "材料库写入失败:" << f.fileName() << f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    f.close();
    return true;
}

// 读取材料库，到mats
inline bool load(QVector<PoroMaterial>& mats)
{
    const QString path = filePath();

    // 首次运行：没有文件，写入内置材料
    if(!QFile::exists(path))
    {
        mats = builtinMaterials();
        save(mats);
        return true;
    }

    // 文件打不开
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly))
    {
        qWarning() << "材料库读取失败:" << path;
        mats = builtinMaterials();
        return false;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    f.close();

    mats.clear();
    const QJsonArray arr = root.value(QStringLiteral("materials")).toArray();
    for(const QJsonValue& v : arr) mats.append(fromJson(v.toObject()));

    // 文件被清空：回到内置并重写
    if(mats.isEmpty())
    {
        mats = builtinMaterials();
        save(mats);
    }
    // 正常读取
    else
    {
        bool added = false;
        for(const PoroMaterial& b : builtinMaterials())
        {
            bool found = false;
            for(const PoroMaterial& m : mats)
                if(m.name == b.name) { found = true; break; }
            if(!found) { mats.append(b); added = true; }
        }
        if(added) save(mats);
    }
    return true;
}

} // namespace PoroLib

#endif // POROSITYMATERIAL_H
