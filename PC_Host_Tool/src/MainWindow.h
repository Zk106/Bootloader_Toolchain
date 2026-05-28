#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QComboBox>
#include <QPushButton>
#include <QLineEdit>
#include <QLabel>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QStatusBar>

class SerialPort;
class YModemSender;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void onRefreshPorts();
    void onConnectToggle();
    void onBrowseFile();
    void onSend();
    void onCancel();
    void onProgress(int percent);
    void onPacketSent(int current, int total);
    void onTransferFinished(bool success, const QString &msg);
    void onLog(const QString &msg);
    void onSerialError(const QString &err);

private:
    void setupUI();
    void log(const QString &msg);
    void setTransferEnabled(bool enabled);

    /* UI widgets */
    QComboBox       *m_portCombo;
    QComboBox       *m_baudCombo;
    QPushButton     *m_refreshBtn;
    QPushButton     *m_connectBtn;
    QLineEdit       *m_filePath;
    QPushButton     *m_browseBtn;
    QLineEdit       *m_versionEdit;
    QComboBox       *m_encCombo;
    QPushButton     *m_sendBtn;
    QPushButton     *m_cancelBtn;
    QProgressBar    *m_progressBar;
    QPlainTextEdit  *m_logView;

    /* backend */
    SerialPort      *m_serial;
    YModemSender    *m_ymodem;
    QByteArray       m_packedData;
    bool             m_connected;
};

#endif // MAINWINDOW_H
