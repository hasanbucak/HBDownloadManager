QT = core testlib
QT -= gui
CONFIG += c++17 testcase
CONFIG -= app_bundle
TEMPLATE = app
TARGET = test_pathutils

INCLUDEPATH += ../src ../src/core ../src/utils
SOURCES += test_pathutils.cpp ../src/utils/PathUtils.cpp ../src/utils/MediaHosts.cpp ../src/utils/AutoStart.cpp ../src/core/DownloadItem.cpp
HEADERS += ../src/utils/PathUtils.h ../src/utils/MediaHosts.h ../src/utils/AutoStart.h ../src/core/DownloadItem.h
