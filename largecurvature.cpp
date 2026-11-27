#include "largecurvature.h"

#include <QDebug>
#include <QFile>
#include <QTextStream>
#include <QTextCodec>
#include <QFileInfo>
#include <QRegularExpression>

LargeCurvature::LargeCurvature()
{

}

void LargeCurvature::postProcess_src(const QString &src_file_path) const
{
    // 建立文件名
    QFileInfo fileInfo(src_file_path);
    QString new_file_path = fileInfo.path() + "/" + fileInfo.baseName() + "_new.src";

    QFile srcFile(src_file_path);
    if (!srcFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qDebug() << "无法打开源文件：" << srcFile.errorString();
        return;
    }

    QFile newFile(new_file_path);
    if (!newFile.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        qDebug() << "无法创建中间文件：" << newFile.errorString();
        newFile.close();
        return;
    }

    QTextStream in(&srcFile);
    QTextStream out(&newFile);
    in.setCodec(QTextCodec::codecForLocale());
    out.setCodec(QTextCodec::codecForLocale());

    // 3.处理
    int lineCnt = 0;
    int lineCntSrc = this->countFileLines(src_file_path);
    QString line;
    QString templine;
    QString newline;
    while (!in.atEnd())
    {
        line = in.readLine();
        lineCnt++;

        if(lineCnt < 5)
        {
            newline = line + "\n";
        }
        if(lineCnt == 5)
        {
            //;FOLD LIN Tag0 CONT Vel= 0.5 m/s CPDAT1 Tool[1]:末端.1.Tool1 Base[0]    ;%{PE}%R 4.1.5,%MKUKATPBASIS,%CMOVE,%VLIN,%P 1:LIN, 2:Tag0, 3:C_VEL, 5:0.5, 7:CPDAT1
            //;FOLD LIN Tag0 CONT Vel= 0.5 m/s CPDAT1 Tool[1] Base[1]                ;%{PE}%R 4.1.5,%MKUKATPBASIS,%CMOVE,%VLIN,%P 1:LIN, 2:Tag0, 3:C_VEL, 5:0.5, 7:CPDAT1

            templine = line.replace(QRegularExpression("Tool\\[(\\d+)\\]:[^B]+Base\\[(\\d+)\\]"), "Tool[\\1] Base[1]");
            newline =
                    "DECL INT RET\n"
                    ";FOLD INI;%{PE}\n"
                    ";FOLD BASISTECH INI\n"
                    "GLOBAL INTERRUPT DECL 3 WHEN $STOPMESS==TRUE DO IR_STOPM ( )\n"
                    "INTERRUPT ON 3\n"
                    "BAS (#INITMOV,0 )\n"
                    ";ENDFOLD (BASISTECH INI)\n"
                    ";FOLD USER INI\n"
                    ";Make your modifications here\n"
                    "\n"
                    ";ENDFOLD (USER INI)\n"
                    ";ENDFOLD (INI)\n"
                    "\n"
                    "$OUT[100]=FALSE\n"
                    ";FOLD PTP HOME Vel=100 % DEFAULT;%{PE}%R 8.3.44,%MKUKATPBASIS,%CMOVE,%VPTP,%P 1:PTP, 2:HOME, 3:, 5:100, 7:DEFAULT\n"
                    "$BWDSTART=FALSE\n"
                    "PDAT_ACT=PDEFAULT\n"
                    "FDAT_ACT=FHOME\n"
                    "BAS(#PTP_PARAMS,100)\n"
                    "$H_POS=XHOME\n"
                    "PTP XHOME\n"
                    ";ENDFOLD\n"
                    "\n"
                    +templine+"\n";

        }
        if(lineCnt >= 6 && lineCnt <= 13)
        {
            newline = line + "\n";
        }
        if(lineCnt == 14)
        {
            //;FOLD LIN Tag1 CONT Vel= 0.5 m/s CPDAT1 Tool[1]:末端.1.Tool1  Base[0];%{PE}%R 4.1.5,%MKUKATPBASIS,%CMOVE,%VLIN,%P 1:LIN, 2:Tag1, 3:C_VEL, 5:0.5, 7:CPDAT1
            //;FOLD LIN Tag1 CONT Vel= 0.5 m/s CPDAT1 Tool[1]              Base[1];%{PE}%R 4.1.5,%MKUKATPBASIS,%CMOVE,%VLIN,%P 1:LIN, 2:Tag1, 3:C_VEL, 5:0.5, 7:CPDAT1
            templine = line.replace(QRegularExpression("Tool\\[(\\d+)\\]:[^B]+Base\\[(\\d+)\\]"), "Tool[\\1] Base[1]");
            newline =
                    "CONTID = 1\n"
                    "RET = RSI_CREATE(\"RSI_Ethernet\", CONTID, TRUE)\n"
                    "IF(RET <> RSIOK) THEN\n"
                    " HALT\n"
                    "ENDIF\n"
                    "RET = RSI_ON(#RELATIVE)\n"
                    "IF(RET <> RSIOK) THEN\n"
                    "HALT\n"
                    "ENDIF\n"
                    +templine+"\n";
        }
        if(lineCnt > 14 && lineCnt != lineCntSrc && (lineCnt - 5) % 9 != 0)
        {
            newline = line + "\n";
        }
        if(lineCnt > 14 && lineCnt != lineCntSrc && (lineCnt - 5) % 9 == 0)
        {
            templine = line.replace(QRegularExpression("Tool\\[(\\d+)\\]:[^B]+Base\\[(\\d+)\\]"), "Tool[\\1] Base[1]");
            newline = templine + "\n";
        }
        if(lineCnt == lineCntSrc)
        {
            newline =
                    "\n"
                    "RET = RSI_OFF()\n"
                    "IF(RET <> RSIOK) THEN\n"
                    "HALT\n"
                    "ENDIF\n"
                    "$OUT[100]=TRUE\n"
                    "END\n";
        }

        out << newline;
    }

    srcFile.close();
    newFile.close();
}

void LargeCurvature::postProcess_dat(const QString &dat_file_path) const
{
    // 建立文件名
    QFileInfo fileInfo(dat_file_path);
    QString media_file_path = fileInfo.path() + "/" + fileInfo.baseName() + "_media.dat";
    QString new_file_path = fileInfo.path() + "/" + fileInfo.baseName() + "_new.dat";

    //******* dat-->media *****
    if(true)
    {
        // 1. 读取源文件 (使用系统本地编码)
        QFile dateFile(dat_file_path);
        if (!dateFile.open(QIODevice::ReadOnly | QIODevice::Text))
        {
            qDebug() << "无法打开源文件：" << dateFile.errorString();
            return;
        }

        QFile mediaFile(media_file_path);
        if (!mediaFile.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            qDebug() << "无法创建中间文件：" << mediaFile.errorString();
            dateFile.close();
            return;
        }

        QTextStream in(&dateFile);
        QTextStream out(&mediaFile);
        in.setCodec(QTextCodec::codecForLocale());
        out.setCodec(QTextCodec::codecForLocale());

        // 3.处理
        int lineCnt = 0;
        QString line;
        QString newline;
        while (!in.atEnd())
        {
            line = in.readLine();
            lineCnt++;

            if(lineCnt == 5)
            {
                newline =
                    ";FOLD EXTERNAL DECLARATIONS;%{PE}%MKUKATPBASIS,%CEXT,%VCOMMON,%P\n"
                    ";FOLD BASISTECH EXT;%{PE}%MKUKATPBASIS,%CEXT,%VEXT,%P\n"
                    "EXT BAS (BAS_COMMAND :IN,REAL :IN )\n"
                    "DECL INT SUCCESS\n"
                    ";ENDFOLD (BASISTECH EXT)\n"
                    ";FOLD USER EXT;%{E}%MKUKATPUSER,%CEXT,%VEXT,%P\n"
                    ";Make your modifications here\n"
                    "\n"
                    ";ENDFOLD (USER EXT)\n"
                    ";ENDFOLD (EXTERNAL DECLARATIONS)\n"
                    + line + "\n"; // 原第 5 行内容
            }
            else
            {
                newline = line + "\n";
            }

            out << newline;
        }

        dateFile.close();
        mediaFile.close();
    }


    //********** media-->new ******
    if(true)
    {
        QFile mediaFile(media_file_path);
        if (!mediaFile.open(QIODevice::ReadOnly | QIODevice::Text))
        {
            qDebug() << "无法打开源文件：" << mediaFile.errorString();
            return;
        }

        QFile newFile(new_file_path);
        if (!newFile.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            qDebug() << "无法创建中间文件：" << newFile.errorString();
            mediaFile.close();
            return;
        }

        QTextStream in(&mediaFile);
        QTextStream out(&newFile);
        in.setCodec(QTextCodec::codecForLocale());
        out.setCodec(QTextCodec::codecForLocale());

        int lineCnt = 0;
        QString line;
        QString newline;
        while (!in.atEnd())
        {
            line = in.readLine();
            lineCnt++;

            if(lineCnt < 15)
            {
                newline = line + "\n";
            }
            if(lineCnt == 15)
            {
                //DECL E6POS XTag0={x 858.5000155,y 1145.805275,z 1847.461602,a 89.8841209,b 0.9845883,c 173.2872348,s ,t 19,e1 0.0,e2 0.0,e3 0.0,e4 0.0,e5 0.0,e6 0.0}
                //DECL E6POS XTag0={x 858.5000155,y 1145.805275,z 1847.461602,a 89.8841209,b 0.9845883,c 173.2872348,s 0,t 19,e1 0.0,e2 0.0,e3 0.0,e4 0.0,e5 0.0,e6 0.0}
                newline = line.replace(",s ,t", ",s 0,t") + "\n";
            }
            if(lineCnt == 16)
            {
                //DECL FDAT FTag0={TOOL_NO 1,BASE_NO 0,IPO_FRAME #BASE}
                //DECL FDAT FTag0={TOOL_NO 1,BASE_NO 1,IPO_FRAME #BASE}
                newline = line.replace(QRegularExpression("TOOL_NO \\d,BASE_NO \\d,"), "TOOL_NO 1,BASE_NO 1,") + "\n";
            }
            if(lineCnt == 17)
            {
                newline = line + "\n";
            }
            if(lineCnt > 17 && lineCnt % 2 == 0)
            {
                // 与15相同
                newline = line.replace(",s ,t", ",s 0,t") + "\n";
            }
            if(lineCnt > 17 && lineCnt % 2 != 0)
            {
                // 与16相同
                newline = line.replace(QRegularExpression("TOOL_NO \\d,BASE_NO \\d,"), "TOOL_NO 1,BASE_NO 1,") + "\n";
            }

            out << newline;
        }

        mediaFile.close();
        newFile.close();
    }
}



int LargeCurvature::countFileLines(const QString &fileName) const
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qDebug() << "无法打开文件：" << fileName;
        return -1;          // 返回 -1 表示错误
    }

    QTextStream in(&file);
    int lineCount = 0;
    while (!in.atEnd())
    {
        in.readLine();      // 逐行读取（不存储内容）
        lineCount++;
    }

    file.close();
    return lineCount;
}









