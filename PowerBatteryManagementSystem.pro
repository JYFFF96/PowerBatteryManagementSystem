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
    src/telemetry.h \
    src/csvwriter.h \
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

    # Use the project's original USBCAN-II ControlCAN.dll only.
    DLL_PATH = $$PWD/libs/ControlCAN.dll
    exists($$DLL_PATH) {
        QMAKE_POST_LINK += $$QMAKE_COPY $$shell_path($$DLL_PATH) $$shell_path($$DESTDIR/ControlCAN.dll) $$escape_expand(\\n)
    }
}
