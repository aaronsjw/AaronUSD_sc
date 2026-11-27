#ifndef ASCANBUFFER_H
#define ASCANBUFFER_H

#include <QVector>
#include <QtGlobal>
#include <cstring>

/*
 * 64帧*2000采样点，Ascan波形滑动窗口（环形存储）
 *
 */
class AScanBuffer
{
public:
    static constexpr int Rows = 64;     // 64帧
    static constexpr int Cols = 4000;   // 采样点，默认2000，160MHz对应4000

    AScanBuffer() : m_data(Rows * Cols, 0){}

    // 重置数据滑动窗口
    //  开始/停止采集、设备断开、采样长度变化
    void reset()
    {
        m_data.fill(0);
        m_head = 0;
        m_count = 0;
        m_lastLen = 0;
        ++m_generation;
    }

    // 添加一帧AScan，长度len
    void append(const qint16 *pts, uint len)
    {
        if(!pts || len == 0)
            return;

        // 采样点实际长度n<4000
        const int n = qMin<int>(static_cast<int>(len), Cols);

        // 当前帧长度 ≠ 上一帧长度：改变采样频率MHz，清空环
        if(m_count > 0 && n != m_lastLen)
            reset();

        qint16 *row = m_data.data() + m_head * Cols;
        std::memcpy(row, pts, n * sizeof(qint16));
        if(n < Cols)
        {
            std::memset(row + n, 0, (Cols -n) * sizeof(qint16));
        }

        m_lastLen = n;
        m_head = (m_head + 1) % Rows;
        if(m_count < Rows)
            ++m_count;
    }

    // 返回连续的64帧AScan
    QVector<qint16> toOrderedAScan() const
    {
        // 缺陷判定时，回调，1秒推理1次，1Hz
        QVector<qint16> out(Rows * Cols, 0);

        const int start = (m_count >= Rows) ? m_head : 0;
        for(int i = 0; i < m_count; ++i)
        {
            const int src = (start + i) % Rows;
            std::memcpy(out.data() + i * Cols,
                        m_data.constData() + src * Cols,
                        sizeof (qint16) * Cols);
        }
        return out;     // 64*4000*qint16 = 512KB
    }

    // getter
    bool isFull() const     { return m_count >= Rows; }     // 是否满64帧
    int count() const       { return m_count; }
    int lastLength() const  { return m_lastLen; }
    int generation() const  { return m_generation; }

private:
    QVector<qint16> m_data;
    int m_head = 0;             // 滑动窗起点
    int m_count = 0;            // 当前有效帧数，0~64
    int m_lastLen = 0;          // 最后一帧长度
    int m_generation = 0;       // reset()计数

};

#endif // ASCANBUFFER_H
