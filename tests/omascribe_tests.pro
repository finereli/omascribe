QT = core network testlib
CONFIG += c++17 testcase link_pkgconfig console
PKGCONFIG += webrtc-audio-processing-1
TARGET = omascribe_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/callwatcher.h ../src/transcriber.h ../src/transcript.h ../src/library.h \
    ../src/callinfo.h ../src/turns.h ../src/echocanceller.h ../src/audiosource.h
SOURCES += omascribe_tests.cpp ../src/callwatcher.cpp ../src/transcriber.cpp ../src/transcript.cpp \
    ../src/library.cpp ../src/callinfo.cpp ../src/turns.cpp ../src/echocanceller.cpp ../src/audiosource.cpp
