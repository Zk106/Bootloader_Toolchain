#include <QApplication>
#include "MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName("STM32 Firmware Uploader");
    app.setApplicationVersion("2.0.0");
    app.setStyle("Fusion");

    MainWindow w;
    w.show();
    return app.exec();
}
