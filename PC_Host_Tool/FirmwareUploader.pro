QT       += core gui serialport widgets
CONFIG   += c++17
TARGET    = FirmwareUploader
TEMPLATE  = app

SOURCES += \
    src/main.cpp \
    src/MainWindow.cpp \
    src/FirmwarePacker.cpp \
    src/YModemSender.cpp \
    src/SerialPort.cpp

HEADERS += \
    src/MainWindow.h \
    src/FirmwarePacker.h \
    src/YModemSender.h \
    src/SerialPort.h

RESOURCES += resources/resources.qrc
