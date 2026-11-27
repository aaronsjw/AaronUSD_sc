#ifndef LARGECURVATURE_H
#define LARGECURVATURE_H

#include <QString>

/**
 * @brief The LargeCurvature class
 * 大曲率类
 *      3D标签页-后处理-pBtn_openSrcDatFile
 */
class LargeCurvature
{
public:
    LargeCurvature();

    void postProcess_src(const QString &src_file_path) const;   // 产出一份RSI就绪的KUKA程序
    void postProcess_dat(const QString &dat_file_path) const;

private:
    int countFileLines(const QString &fileName) const;

private:
//    QString     m_srcFileName;
//    QString     m_datFileName;

};

#endif // LARGECURVATURE_H
