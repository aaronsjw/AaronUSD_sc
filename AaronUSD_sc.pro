QT += core gui
QT += printsupport
QT += serialport
QT += datavisualization     ##扫描显示，FIXME: 未来删掉
QT += multimedia            ##音频采集
QT += network               ##AI问答
QT += concurrent            ## 并行推理



greaterThan(QT_MAJOR_VERSION, 4): QT += widgets


# 让MSVC以UTF-8编码编译所有源文件，外部HDF5头文件报C4819警告
win32 {
    QMAKE_CXXFLAGS += /utf-8
    QMAKE_CXXFLAGS += /std:c++17    # ONNX Runtime 1.32, 头文件要求C++17
}


# ONNX Runtime 1.32, 头文件要求C++17
CONFIG += c++17

DEFINES += QT_DEPRECATED_WARNINGS

# AaronUSD_sc：以 AaronUSD_ai 为基础，采集层由 libusb(AaronUSB) 换成
# Cinch 双串口 AT 指令（见 cinchdevice.h）。界面/算法/AI/孔隙率/3D 等功能保留。
TARGET = AaronUSD_sc

SOURCES += \
    SerialWorker.cpp \
    UltraController.cpp \
    UltraWorker.cpp \
    aichat.cpp \
    audiocapture.cpp \
    cinchdevice.cpp \
    defines.cpp \
    doubleslider.cpp \
    helpwindow.cpp \
    largecurvature.cpp \
    main.cpp \
    mainwindow.cpp \
    onnxmodels.cpp \
    porositywizard.cpp \
    qcustomplot.cpp \
    qvtkwidget.cpp \
    scan3dwidget.cpp \
    scanShowWidget.cpp \
    settingswindow.cpp \
    specimenDialog.cpp \
    surfacegraph.cpp \
    wavegate.cpp

HEADERS += \
    SerialWorker.h \
    UltraController.h \
    UltraWorker.h \
    aichat.h \
    ascanbuffer.h \
    audiocapture.h \
    cinchdevice.h \
    defines.h \
    doubleslider.h \
    helpwindow.h \
    largecurvature.h \
    mainwindow.h \
    onnxmodels.h \
    porositymaterial.h \
    porositywizard.h \
    qcustomplot.h \
    qvtkwidget.h \
    scan3dwidget.h \
    scanShowWidget.h \
    settingswindow.h \
    specimenDialog.h \
    surfacegraph.h \
    wavegate.h

DISTFILES += \
    README \
    settings.ini

FORMS += \
    helpwindow.ui \
    mainwindow.ui \
    settingswindow.ui

RESOURCES += \
    res/serial_port_plotter.qrc

#设置应用程序图标
RC_ICONS = res/icons/onepiece.ico


# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target



######################## 第三方库 ###########################

# 注：原工程的 libusb / AaronUSB 已移除（采集改走串口）。

####第三方库vtk
win32:CONFIG(debug, debug|release){
    INCLUDEPATH += E:\VTK_9.2.6\install_prefix_vs2019_x64_debug\include\vtk-9.2
    LIBS += E:\VTK_9.2.6\install_prefix_vs2019_x64_debug\lib\vtk*-9.2d.lib
}else:win32:CONFIG(release, debug|release){
    INCLUDEPATH += E:\VTK_9.2.6\install_prefix_vs2019_x64_release\include\vtk-9.2
    LIBS += E:\VTK_9.2.6\install_prefix_vs2019_x64_release\lib\vtk*-9.2.lib
}

#linux中不区分debug和release
unix:CONFIG(debug, debug|release){
    INCLUDEPATH += /usr/local/include/vtk-9.2/
    LIBS += /usr/local/lib/libvtk*-9.2.so
}else:unix:CONFIG(release, debug|release){
    INCLUDEPATH += /usr/local/include/vtk-9.2/
    LIBS += /usr/local/lib/libvtk*-9.2.so
}


######################## 第三方库：HDF5 2026/5/19 ###########################

# 1. 宏定义 & 头文件路径
DEFINES += H5_BUILT_AS_DYNAMIC_LIB      # 使用动态库时必须定义此宏

win32 {
    INCLUDEPATH += E:\MySoftWare\HDF_Group\HDF5\2.1.1\include
}
unix {
    # Linux: 自动处理，通常无需额外配置
}

# 2. 库文件链接
win32 {
    HDF5_LIB_PATH = E:\MySoftWare\HDF_Group\HDF5\2.1.1\lib
    LIBS += -L$${HDF5_LIB_PATH} -lhdf5_cpp -lhdf5 -lhdf5_hl_cpp -lhdf5_hl -llibszaec -lzlib-static
}
unix {
    CONFIG += link_pkgconfig
    PKGCONFIG += hdf5_cpp
}


#### 第三方库：ONNX 2026/11/17 ####
win32 {
    INCLUDEPATH += $$PWD/onnxruntime/win-x64/include
    LIBS += -L$$PWD/onnxruntime/win-x64/lib -lonnxruntime
    ORT_DLL = $$shell_path($$PWD/onnxruntime/win-x64/lib/onnxruntime.dll)
    ORT_BIN = $$shell_path($$OUT_PWD)
    ORT_BIN_REL = $$shell_path($$OUT_PWD/release)
    ORT_BIN_DBG = $$shell_path($$OUT_PWD/debug)
    QMAKE_POST_LINK += $$QMAKE_COPY \"$$ORT_DLL\" \"$$ORT_BIN\" $$escape_expand(\n\t)
    QMAKE_POST_LINK += if exist \"$$ORT_BIN_REL\" $$QMAKE_COPY \"$$ORT_DLL\" \"$$ORT_BIN_REL\" $$escape_expand(\n\t)
    QMAKE_POST_LINK += if exist \"$$ORT_BIN_DBG\" $$QMAKE_COPY \"$$ORT_DLL\" \"$$ORT_BIN_DBG\" $$escape_expand(\n\t)
}
unix {
    INCLUDEPATH += $$PWD/onnxruntime/linux-aarch64/include
    LIBS += $$PWD/onnxruntime/linux-aarch64/lib/libonnxruntime.so.1
    QMAKE_RPATHDIR += $$PWD/onnxruntime/linux-aarch64/lib
}
