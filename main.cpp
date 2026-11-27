#if defined(_MSC_VER)
#pragma warning(disable : 4996)	// 报错：C4996, fopen
#pragma warning(disable : 4290)	// warning C4290: 忽略C++ 异常规范，但指示函数不是__declspec(nothrow)
#endif /* _MSC_VER */


#include "mainwindow.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <QPixmap>
#include <cstdio>

#include "cinchdevice.h"

#ifdef WIN32
#include <windows.h>    //禁止系统休眠和屏幕息屏
#endif

//------------------------------------------------------------------------------
// --devtest：不开界面，直接把采集层跑一遍（真机联调用）
//
//   AaronUSD_sc.exe --devtest [帧间隔ms] [点数] [电压V] [延迟us] [增益] [发射模式] [指令端COM] [接收端COM]
//   例：--devtest 10 2048 100 12 50 1            （自动识别串口）
//       --devtest 10 2048 100 12 50 1 COM13 COM12（换口号后强制指定）
//
// 走的是和正式采集完全相同的路径：自动识别串口 → 下发 11 条 AT →
// 开数据口 → AT+MWAVEFORM → 收帧 → 打印帧长/帧率/幅度范围。
// 输出走 stdout，GUI 子系统进程只要重定向到文件就能看到。
//
// 除了整体幅度，还会把一帧均分成 16 段打印每段的峰值。
// 探头有耦合时，界波/底波会在某几段里冒出来；全是几十的噪声说明没耦合上。
//------------------------------------------------------------------------------
static int runDeviceTest(int argc = 0, char **argv = nullptr)
{
    int    twMs    = 50;
    int    pts     = 2048;
    int    volt    = 100;
    double delayUs = 12.0;
    int    gain    = 50;
    int    stimu   = 1;
    if (argc > 2) twMs    = QString::fromLocal8Bit(argv[2]).toInt();
    if (argc > 3) pts     = QString::fromLocal8Bit(argv[3]).toInt();
    if (argc > 4) volt    = QString::fromLocal8Bit(argv[4]).toInt();
    if (argc > 5) delayUs = QString::fromLocal8Bit(argv[5]).toDouble();
    if (argc > 6) gain    = QString::fromLocal8Bit(argv[6]).toInt();
    if (argc > 7) stimu   = QString::fromLocal8Bit(argv[7]).toInt();

    QString cmd, dat;
    CinchDevice::detectPorts(&cmd, &dat);
    // 重新插拔 USB 后口号常变（还可能残留旧实例），自动识别会失效或选错口。
    // 最后两个参数可强制指定：... [stimu] COM13 COM12
    if (argc > 8) cmd = QString::fromLocal8Bit(argv[8]).trimmed();
    if (argc > 9) dat = QString::fromLocal8Bit(argv[9]).trimmed();
    printf("指令端: %s\n接收端: %s\n",
           cmd.isEmpty() ? "(未找到)" : cmd.toUtf8().constData(),
           dat.isEmpty() ? "(未找到)" : dat.toUtf8().constData());
    fflush(stdout);

    if (cmd.isEmpty() && dat.isEmpty()) {
        printf("没有可用的采集串口\n");
        return 1;
    }

    CinchDevice dev;
    QString err;
    if (!dev.open(cmd, dat, &err)) {
        printf("打开失败: %s\n", err.toUtf8().constData());
        return 1;
    }

    // 和 settings.ini 的默认值保持一致
    dev.setSampleFreq(25.0);
    dev.setSamplePts(unsigned(pts));
    dev.setDelayUs(delayUs);
    dev.setExcitationVoltage(uint8_t(volt));
    dev.setGain(unsigned(gain));
    dev.setTransmitMode(unsigned(stimu));
    dev.setRefreshRate(unsigned(twMs));
    printf("参数: %u 点, %.2f MHz, 帧间隔 %u ms, 延迟 %.2f us, 电压 %u V, 增益 %u, 发射模式 %u\n",
           dev.getSamplePts(), dev.getSampleFreq(), dev.getRefreshRate(),
           dev.getDelayUs(), dev.getExcitationVoltage(), dev.getGain(),
           dev.getTransmitMode());
    fflush(stdout);

    if (!dev.startStream(&err)) {
        printf("启动推流失败: %s\n", err.toUtf8().constData());
        dev.close();
        return 1;
    }
    printf("推流已启动%s%s\n", err.isEmpty() ? "" : "（", err.isEmpty() ? "" : err.toUtf8().constData());
    if (!err.isEmpty()) printf("）\n");
    fflush(stdout);

    const double usPerPts = 1000.0 / dev.getSampleFreq();   // 每点多少 ns

    int frames = 0;
    qint64 lastMs = -1;
    QElapsedTimer t;
    t.start();

    // 打印一帧的分布。tag 用来区分「首帧」和「稳定帧」——
    // 参数刚切换时设备 FIFO 里可能还有旧数据，首帧不一定可信。
    auto dumpFrame = [&](const char *tag) {
        const int16_t *s = dev.getRawSampleData();
        const size_t n = dev.m_actualPointLength;
        if (!s || n == 0) return;
        int lo = s[0], hi = s[0];
        size_t peakIdx = 0, peakAbs = 0;
        for (size_t i = 0; i < n; ++i) {
            if (s[i] < lo) lo = s[i];
            if (s[i] > hi) hi = s[i];
            const size_t a = size_t(qAbs(int(s[i])));
            if (a > peakAbs) { peakAbs = a; peakIdx = i; }
        }
        printf("%s: %u 点，原始字节 %d，幅度 %d..%d\n",
               tag, unsigned(n), dev.lastRawFrame().size(), lo, hi);
        printf("峰值 %llu 出现在第 %llu 点（约 %.2f us）\n",
               (unsigned long long)peakAbs, (unsigned long long)peakIdx,
               double(peakIdx) * usPerPts / 1000.0);

        // 发射区（前 6 us 的激励串扰/前端恢复）会把峰值吃掉，
        // 单独把「发射区之后的最强峰」找出来，才是真正的回波位置。
        const size_t skip = size_t(6000.0 / usPerPts);   // 6 us 对应多少点
        size_t echoIdx = 0, echoAbs = 0;
        for (size_t i = skip; i < n; ++i) {
            const size_t a = size_t(qAbs(int(s[i])));
            if (a > echoAbs) { echoAbs = a; echoIdx = i; }
        }
        printf("发射区(前6us)之后最强峰: 第 %llu 点（窗口内 %.2f us）幅度 %llu\n",
               (unsigned long long)echoIdx,
               double(echoIdx) * usPerPts / 1000.0,
               (unsigned long long)echoAbs);
        if (n < 16) return;
        const size_t seg = n / 16;
        printf("分段峰值（每段 %llu 点 = %.1f us）:\n",
               (unsigned long long)seg, double(seg) * usPerPts / 1000.0);
        for (int k = 0; k < 16; ++k) {
            size_t mx = 0;
            for (size_t i = size_t(k) * seg; i < size_t(k + 1) * seg && i < n; ++i) {
                const size_t a = size_t(qAbs(int(s[i])));
                if (a > mx) mx = a;
            }
            printf("  [%2d] %7.1f us  %5llu  %s\n",
                   k, double(size_t(k) * seg) * usPerPts / 1000.0,
                   (unsigned long long)mx,
                   QByteArray(int(qMin<size_t>(mx, 60)), '#').constData());
        }
        fflush(stdout);
    };

    while (t.elapsed() < 4000) {
        if (dev.pollFrame(50)) {
            ++frames;
            const qint64 now = t.elapsed();
            if (frames <= 8)
                printf("  帧%2d @%5lld ms，间隔 %lld ms\n", frames, now,
                       lastMs < 0 ? 0LL : now - lastMs);
            lastMs = now;
            if (frames == 1)  dumpFrame("首帧");
            if (frames == 40) dumpFrame("第40帧(稳定后)");
        }
    }

    printf("4 秒内收到 %d 帧，约 %.1f fps，帧长 %d 点，收到字节 %llu（%.1f KB/s）\n",
           frames, frames / 4.0, dev.calibratedPoints(),
           (unsigned long long)dev.bytesTotal(),
           double(dev.bytesTotal()) / 4.0 / 1024.0);
    fflush(stdout);

    dev.stopStream();
    dev.close();
    return frames > 0 ? 0 : 2;
}



#if 1 /////////////////////////////////////////////// 测试vtk的example
int main(int argc, char *argv[])
{
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == QStringLiteral("--devtest"))
        return runDeviceTest(argc, argv);

#ifdef WIN32    // bug #11
    //禁止系统休眠和屏幕息屏
    ::SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
#endif

#if (QT_VERSION >= QT_VERSION_CHECK(5, 6, 0))
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif

#if 0
    qRegisterMetaType<uint32_t>("uint32_t");
    qRegisterMetaType<uint32_t>("uint16_t");
    qRegisterMetaType<uint32_t>("int32_t");
    qRegisterMetaType<uint32_t>("int16_t");
//    qRegisterMetaType<uint32_t>("size_t");
#else   // bug #12
    qRegisterMetaType<uint32_t>("uint32_t");
    qRegisterMetaType<uint16_t>("uint16_t");
    qRegisterMetaType<int32_t> ("int32_t");
    qRegisterMetaType<int16_t> ("int16_t");
#endif

    QApplication a(argc, argv);

    MainWindow w;
    QIcon appIcon(":/serial_port_plotter/icons/serial_port_icon.icns");
    w.setWindowIcon(appIcon);
    w.setWindowTitle(QStringLiteral(" 中国航空制造技术研究院 · 复合材料检测与评估中心"));
    w.setWindowState(Qt::WindowMaximized);
    w.show();

    // --autostart：无人值守自检，启动后自动「打开设备 → 开始采集」，
    // 用于验证按钮链路（--devtest 只测设备层，不进界面）。
    // 采集稳定后把窗口抓成 png 存到 exe 目录，然后退出。
    if (QCoreApplication::arguments().contains(QStringLiteral("--autostart")))
    {
        QTimer::singleShot(600, &w, [&w]() { w.autostartForTest(); });
        QTimer::singleShot(9000, &w, [&w]() {
            fprintf(stdout, "自检: 采集 %llu 帧，显示 %llu 帧，末帧 %d 点，峰值 %d\n",
                    (unsigned long long)w.m_dbgFrames,
                    (unsigned long long)w.drawFrames(),
                    w.m_dbgLastLen, w.m_dbgLastPeak);
            if (w.m_profN > 0) {
                const double n = double(w.m_profN) * 1.0e6;   // ns -> ms 的除数
                fprintf(stdout, "耗时分解(ms/帧): 构造 %.2f  设数据 %.2f  闸门 %.2f  排队 %.3f\n",
                        double(w.m_profVec) / n, double(w.m_profSet) / n,
                        double(w.m_profGate) / n, double(w.m_profReplot) / n);
            }
            fprintf(stdout, "同步重绘基准: %lld ms/次\n", (long long)w.plotBench(3));
            fprintf(stdout, "帧率: 采集 %.1f fps（产帧 %lld ms/帧），显示 %.1f fps（绘制 %lld ms/帧）\n",
                    w.workerGapAvg() > 0 ? 1000.0 / double(w.workerGapAvg()) : 0.0,
                    (long long)w.workerGapAvg(),
                    w.drawSpanAvg() > 0 ? 1000.0 / double(w.drawSpanAvg()) : 0.0,
                    (long long)w.drawSpanAvg());
            fprintf(stdout, "绘制间隔上限 %d ms，被节流丢 %llu 帧\n",
                    w.renderIntervalMs(), (unsigned long long)w.throttled());
            fprintf(stdout, "worker 产帧间隔: 平均 %lld ms，最大 %lld ms（应接近 AT+TW）\n",
                    (long long)w.workerGapAvg(), (long long)w.workerGapMax());
            fprintf(stdout, "slot 到达间隔: 平均 %lld ms，最大 %lld ms\n",
                    (long long)w.slotGapAvg(), (long long)w.slotGapMax());
            fprintf(stdout, "单次绘制总耗时: 平均 %lld ms，最大 %lld ms\n",
                    (long long)w.drawCostAvg(), (long long)w.drawCostMax());
            if (w.m_dbgFrames > 0)
                fprintf(stdout, "slot 单次耗时: %.3f ms\n",
                        double(w.m_slotNs) / double(w.m_dbgFrames) / 1.0e6);
            fflush(stdout);
            const QString p = QCoreApplication::applicationDirPath() + QStringLiteral("/gui_shot.png");
            const bool ok = w.grab().save(p);
            fprintf(stdout, "screenshot %s -> %s\n", ok ? "ok" : "FAILED", p.toUtf8().constData());
            fflush(stdout);
            QCoreApplication::quit();
        });
    }

    return a.exec();
}

#endif




#if 0 ////////////////////////////////////////////////////////////////////////////// 测试vtk的example
#include <algorithm>
#include <iostream>

int main()
{
    std::vector<double> v {1.0, 2.0, 3.0, 4.0, 5.0, 1.0, 2.0, 3.0, 4.0, 5.0};

    std::vector<double>::iterator biggest = std::max_element(std::begin(v), std::end(v));
    //or std::vector<double>::iterator biggest = std::max_element(v.begin(), v.end);


    std::cout << "Max element is " << *biggest<< " at position " <<std::distance(std::begin(v), biggest) << std::endl;
    //另一方面，取最大位置也可以这样来写：
    //int nPos = (int)(std::max_element(v.begin(), v.end()) - (v.begin());
    //效果和采用distance(...)函数效果一致
    //说明：max_element(v.begin(), v.end()) 返回的是vector<double>::iterator,
    //相当于指针的位置，减去初始指针的位置结果即为最大值得索引。

    auto smallest = std::min_element(std::begin(v), std::end(v));
    std::cout << "min element is " << *smallest<< " at position " <<std::distance(std::begin(v), smallest) << std::endl;
}

#endif// 测试vtk的example


#if 0// 测试HDF5
#include <QCoreApplication>
#include <QDebug>
#include <iostream>
#include <vector>

// 引入 HDF5 C++ 主头文件
#include "H5Cpp.h"

// 助手函数：读取数据集中的整数属性
int readAttributeInt(const H5::H5Object& obj, const std::string& attrName) {
    try {
        H5::Attribute attr = obj.openAttribute(attrName);
        int value;
        attr.read(H5::PredType::NATIVE_INT, &value);
        return value;
    } catch (...) {
        return 0; // 属性不存在或读取失败时返回默认值
    }
}

int main(int argc, char *argv[])
{
    QCoreApplication a(argc, argv);

    try {
        H5::H5File file("F:/Learn/learn_torch/test/ascan/write_UT_AScan/ut_ascans.nde", H5F_ACC_RDONLY); // 纯英文路径
        std::cout << "File opened successfully." << std::endl;

        // 2. 打开 A-Scan 数据集
        H5::DataSet dataset = file.openDataSet("/Public/Groups/0/Datasets/0-AScanAmplitude");
        H5::DataSpace dataspace = dataset.getSpace();

        // 3. 获取并打印数据集维度
        int rank = dataspace.getSimpleExtentNdims();
        std::vector<hsize_t> dims(rank);
        dataspace.getSimpleExtentDims(dims.data(), nullptr);
        qDebug() << QStringLiteral("数据集维度:") << rank;
        for (int i = 0; i < rank; ++i)
            qDebug() << "  维度" << i << ":" << dims[i];


    } catch (H5::Exception &e) {
        std::cerr << e.getCDetailMsg() << std::endl;
    }

//    try {
//        // 1. 打开文件（只读模式）
//        // 【重要】将此路径替换为你的 .nde 文件的实际路径
//        std::string filePath = "F:/Learn/learn_torch/test/ascan/write_UT_AScan/ut_ascans.nde";
//        H5::H5File file(filePath, H5F_ACC_RDONLY);

//        // 2. 打开 A-Scan 数据集
//        H5::DataSet dataset = file.openDataSet("/Public/Groups/0/Datasets/0-AScanAmplitude");
//        H5::DataSpace dataspace = dataset.getSpace();

//        // 3. 获取并打印数据集维度
//        int rank = dataspace.getSimpleExtentNdims();
//        std::vector<hsize_t> dims(rank);
//        dataspace.getSimpleExtentDims(dims.data(), nullptr);
//        qDebug() << "数据集维度:" << rank;
//        for (int i = 0; i < rank; ++i)
//            qDebug() << "  维度" << i << ":" << dims[i];

//        // 4. 读取全部数据并打印前几条
//        //    对于大型数据集，建议分块读取。
//        hsize_t totalElements = 1;
//        for (int i = 0; i < rank; ++i) totalElements *= dims[i];

//        std::vector<double> data(totalElements);
//        dataset.read(data.data(), H5::PredType::NATIVE_DOUBLE);

//        qDebug() << "\n前 10 个数据点:";
//        for (int i = 0; i < 10 && i < (int)data.size(); ++i)
//            qDebug() << "  " << data[i];

//        // 5. (可选) 读取 Setup JSON 字符串
//        //    如果你的 .nde 文件包含此数据集，可以这样读取。
//        H5::DataSet setupDataset = file.openDataSet("/Public/Setup");
//        H5::DataSpace setupSpace = setupDataset.getSpace();
//        hsize_t setupSize = setupSpace.getSimpleExtentNpoints();
//        std::vector<char> setupBuffer(setupSize + 1, 0);
//        setupDataset.read(setupBuffer.data(), H5::StrType(H5::PredType::C_S1, H5T_VARIABLE));
//        setupBuffer[setupSize] = '\0';
//        std::string setupString(setupBuffer.data());
//        qDebug() << "\nSetup JSON (前200个字符):" << QString::fromStdString(setupString.substr(0, 200));

//    } catch (H5::Exception &e) {
//        // 捕获 HDF5 自身的异常
//        std::cerr << "HDF5 Exception: " << e.getCDetailMsg() << std::endl;
//    } catch (std::exception &e) {
//        // 捕获其他标准库异常
//        std::cerr << "Standard Exception: " << e.what() << std::endl;
//    }

//    return 0;
}
#endif







