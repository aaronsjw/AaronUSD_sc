#include "defines.h"
#include <QDebug>

uint32_t crc_crc32(uint32_t crc, const uint8_t *buf, uint32_t size)
{
    for (uint32_t i=0; i<size; i++)
    {
//        qDebug() << i << ": " << QString("%1").arg(buf[i], 2,16,QLatin1Char('0'))
//                 << ", " << QString("%1").arg(crc, 8,16,QLatin1Char('0'));
        crc = crc32_tab[(crc ^ buf[i]) & 0xff] ^ (crc >> 8);
//        qDebug() << i << ": " << QString("%1").arg(buf[i], 2,16,QLatin1Char('0'))
//                 << ", " << QString("%1").arg(crc, 8,16,QLatin1Char('0'));
    }
    crc = crc ^ 0xffffffff;

    return crc;
}


