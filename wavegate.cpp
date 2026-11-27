#include "wavegate.h"

#include <QDebug>

WaveGate::WaveGate(QCustomPlot *parent)
    : QCPItemLine(parent)
{
    this->setLayer("overlay");
}

double WaveGate::anchor() const
{
    return m_anchor;
}

void WaveGate::setAnchor(double anchor)
{
    m_anchor = anchor;
}



void WaveGate::mousePressEvent(QMouseEvent *event, const QVariant &details)
{
    Q_UNUSED(details)
    if(!mParentPlot->interactions().testFlag(QCP::iRangeDrag))
    {
        event->ignore();
        return;
    }
    if(m_isFixed)
    {
        return;
    }

    if (event->buttons() & Qt::LeftButton)
    {
        m_lastPos = event->pos();

        QLineF toStart(event->pos(), this->position("start")->pixelPosition());
        QLineF toEnd(event->pos(), this->position("end")->pixelPosition());
        QLineF line(this->position("start")->pixelPosition(), this->position("end")->pixelPosition());

        const double tolerance = line.length() * 0.05f;
        if(toStart.length() < tolerance)
        {
            m_dragging_start = true;
        }
        else if(toEnd.length() < tolerance)
        {
            m_dragging_end = true;
        }
        else
        {
            m_dragging_middle = true;
        }
    }
}

void WaveGate::mouseMoveEvent(QMouseEvent *event, const QPointF &startPos)
{
    Q_UNUSED(startPos)    
    if(m_isFixed)
    {
        return;
    }

    if(m_dragging_start)
    {
        this->start->setPixelPosition(QPointF(event->pos().x(), start->pixelPosition().y()));
    }
    else if(m_dragging_end)
    {
        this->end->setPixelPosition(QPointF(event->pos().x(), end->pixelPosition().y()));
    }
    else if(m_dragging_middle)
    {
        QPointF delta = event->pos() - m_lastPos;
        this->start->setPixelPosition(start->pixelPosition() + delta);
        this->end->setPixelPosition(end->pixelPosition() + delta);
        m_lastPos = event->pos();
    }
    this->layer()->replot();
}

void WaveGate::mouseReleaseEvent(QMouseEvent *event, const QPointF &startPos)
{
    Q_UNUSED(event)
    Q_UNUSED(startPos)

    if(m_isFixed)
    {
        return;
    }

    m_dragging_start = false;
    m_dragging_end = false;
    m_dragging_middle = false;
}
