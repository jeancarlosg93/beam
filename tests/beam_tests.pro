QT += core gui quick quickcontrols2 testlib dbus network
CONFIG += c++17 testcase
TARGET = beam_tests
INCLUDEPATH += ../src
HEADERS += ../src/mpris.h ../src/backend.h ../src/theme.h ../src/translator.h
SOURCES += beam_tests.cpp ../src/mpris.cpp ../src/backend.cpp ../src/theme.cpp ../src/translator.cpp
RESOURCES += ../src/resources.qrc

HEADERS += ../src/queue.h
SOURCES += ../src/queue.cpp

HEADERS += ../src/outputdriver.h ../src/castoutput.h ../src/castprep.h
SOURCES += ../src/castoutput.cpp ../src/castprep.cpp

# The controller's monitors play through libmpv, shipped with mpv itself.
CONFIG += link_pkgconfig
PKGCONFIG += mpv
HEADERS += ../src/mpvview.h
SOURCES += ../src/mpvview.cpp
