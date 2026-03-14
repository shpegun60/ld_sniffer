QT       += core gui

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++17
VERSION = 1.0.0
DEFINES += LDSNIFFER_APP_VERSION=\\\"$$VERSION\\\"

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    ldsnifferconfig.cpp \
    ldsnifferproxy.cpp \
    ldsnifferrules.cpp \
    ldsnifferrulesdialog.cpp \
    main.cpp \
    mainwindow.cpp

HEADERS += \
    ldsnifferconfig.h \
    ldsnifferproxy.h \
    ldsnifferrules.h \
    ldsnifferrulesdialog.h \
    mainwindow.h

FORMS += \
    mainwindow.ui

win32 {
    QT6CORE_DLL = $$shell_path($$clean_path($$[QT_INSTALL_BINS]/Qt6Core.dll))
    QT6GUI_DLL = $$shell_path($$clean_path($$[QT_INSTALL_BINS]/Qt6Gui.dll))
    QT6WIDGETS_DLL = $$shell_path($$clean_path($$[QT_INSTALL_BINS]/Qt6Widgets.dll))
    MINGW_BIN_DIR = $$shell_path($$clean_path($$[QT_HOST_PREFIX]/../../Tools/mingw1310_64/bin))
    MINGW_LIBGCC_DLL = $$shell_path($$clean_path($$MINGW_BIN_DIR/libgcc_s_seh-1.dll))
    MINGW_LIBSTDCPP_DLL = $$shell_path($$clean_path($$MINGW_BIN_DIR/libstdc++-6.dll))
    MINGW_LIBWINPTHREAD_DLL = $$shell_path($$clean_path($$MINGW_BIN_DIR/libwinpthread-1.dll))
    QWINDOWS_DLL = $$shell_path($$clean_path($$[QT_INSTALL_PLUGINS]/platforms/qwindows.dll))

    CONFIG(debug, debug|release) {
        DEPLOY_TARGET = $$shell_path($$OUT_PWD/debug/$${TARGET}.exe)
        DEPLOY_DIR = $$shell_path($$OUT_PWD/debug)
    } else {
        DEPLOY_TARGET = $$shell_path($$OUT_PWD/release/$${TARGET}.exe)
        DEPLOY_DIR = $$shell_path($$OUT_PWD/release)
    }

    DEPLOY_SCRIPT = $$shell_path($$clean_path($$_PRO_FILE_PWD_/deploy_wrapper_runtime.ps1))

    QMAKE_POST_LINK += C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe -NoProfile -ExecutionPolicy Bypass -File $$DEPLOY_SCRIPT -TargetExe $$DEPLOY_TARGET -QtBinDir $$shell_path($$[QT_INSTALL_BINS]) -QtPluginsDir $$shell_path($$[QT_INSTALL_PLUGINS]) -MingwBinDir $$MINGW_BIN_DIR $$escape_expand(\\n\\t)
}

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
