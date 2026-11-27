#ifndef WAVEGATE_H
#define WAVEGATE_H

#include "qcustomplot.h"

/*
 * 闸门类
 * TODO:鼠标响应
 */
class WaveGate : public QCPItemLine
{
    Q_OBJECT
public:
    explicit WaveGate(QCustomPlot *parent = nullptr);
    double anchor() const;
    void setAnchor(double anchor);

private:
    virtual void mousePressEvent (QMouseEvent *event, const QVariant &  details) override;
    virtual void mouseMoveEvent(QMouseEvent *event, const QPointF &startPos) override;
    virtual void mouseReleaseEvent(QMouseEvent *event, const QPointF &startPos) override;


signals:

private:
    bool        m_dragging_start = false;
    bool        m_dragging_end = false;
    bool        m_dragging_middle = false;
    QPointF     m_lastPos;
    double      m_anchor = 0.0;   // 最大锚点的key位置

public:
    bool        m_isFixed = false;

};


#endif // WAVEGATE_H
