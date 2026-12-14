QT += core gui widgets printsupport

TEMPLATE = app
TARGET = PowerBatteryManagementSystem
CONFIG += c++17
CONFIG -= app_bundle

SOURCES += \
    src/main.cpp \
    src/dashboardwindow.cpp \
    src/bmsprotocol.cpp \
    src/canadapter.cpp \
    thirdparty/qcustomplot/qcustomplot.cpp

HEADERS += \
    src/dashboardwindow.h \
    src/bmslogo.h \
    src/bmsprotocol.h \
    src/canadapter.h \
    thirdparty/qcustomplot/qcustomplot.h

INCLUDEPATH += $$PWD/src $$PWD/thirdparty/qcustomplot

win32 {
    # Include Windows ICO in executable.
    RC_FILE = $$PWD/resources/app.rc

    # Keep the executable in an output folder inside each Qt Creator
    # configuration directory (Debug and Release have separate build dirs).
    DESTDIR = $$OUT_PWD/output

    # Prefer the x64 vendor SDK from ControlCAN_demo.zip when installed.
    # USBCAN-I (VCI_USBCAN1=3) requires ControlCAN.dll and the vendor
    # kerneldlls/USBCAN.dll backend in the same output directory.
    # Keep the existing legacy DLL fallback for USBCAN-II.
    SDK_DIR = $$PWD/libs/ControlCANx64
    SDK_DLL = $$SDK_DIR/ControlCAN.dll
    SDK_KERNELS = $$SDK_DIR/kerneldlls
    exists($$SDK_DLL) {
        QMAKE_POST_LINK += $$QMAKE_COPY $$shell_path($$SDK_DLL) $$shell_path($$DESTDIR/ControlCAN.dll) $$escape_expand(\\n)
        exists($$SDK_KERNELS) {
            QMAKE_POST_LINK += $$QMAKE_COPY_DIR $$shell_path($$SDK_KERNELS) $$shell_path($$DESTDIR/kerneldlls) $$escape_expand(\\n)
        }
    } else {
        DLL_PATH = $$PWD/libs/ControlCAN.dll
        exists($$DLL_PATH) {
            QMAKE_POST_LINK += $$QMAKE_COPY $$shell_path($$DLL_PATH) $$shell_path($$DESTDIR/ControlCAN.dll) $$escape_expand(\\n)
        }
    }
}
