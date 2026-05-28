#include "MainWindow.h"
#include "SerialPort.h"
#include "YModemSender.h"
#include "FirmwarePacker.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>
#include <QFileDialog>
#include <QFile>
#include <QMessageBox>
#include <QDateTime>
#include <QApplication>
#include <QStyle>

/* ------------------------------------------------------------------ */
/*  Construction                                                       */
/* ------------------------------------------------------------------ */
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      m_serial(new SerialPort(this)),
      m_ymodem(new YModemSender(m_serial, this)),
      m_connected(false)
{
    setupUI();

    connect(m_serial, &SerialPort::connected,       this, [this](){ m_connected = true; });
    connect(m_serial, &SerialPort::disconnected,     this, [this](){ m_connected = false; });
    connect(m_serial, &SerialPort::errorOccurred,    this, &MainWindow::onSerialError);
    connect(m_ymodem, &YModemSender::progress,       this, &MainWindow::onProgress);
    connect(m_ymodem, &YModemSender::packetSent,     this, &MainWindow::onPacketSent);
    connect(m_ymodem, &YModemSender::finished,       this, &MainWindow::onTransferFinished);
    connect(m_ymodem, &YModemSender::logMessage,     this, &MainWindow::onLog);

    onRefreshPorts();
    log("Tool ready — select a serial port and firmware file to begin.");
    statusBar()->showMessage("AI-Assisted Development | Vibecoding Project");
}

MainWindow::~MainWindow() = default;

/* ------------------------------------------------------------------ */
/*  UI Setup                                                           */
/* ------------------------------------------------------------------ */
void MainWindow::setupUI()
{
    setWindowTitle("STM32 Firmware Uploader v2.0");
    resize(560, 640);

    auto *central = new QWidget(this);
    setCentralWidget(central);
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    /* ---- Serial Port Group ---- */
    auto *portGroup = new QGroupBox("Serial Port");
    auto *portRow   = new QHBoxLayout;

    m_portCombo   = new QComboBox;
    m_portCombo->setMinimumWidth(150);
    m_baudCombo   = new QComboBox;
    m_baudCombo->addItems({"9600", "19200", "38400", "57600", "115200", "230400", "460800"});
    m_baudCombo->setCurrentText("115200");
    m_refreshBtn  = new QPushButton("Refresh");
    m_connectBtn  = new QPushButton("Connect");

    portRow->addWidget(m_portCombo);
    portRow->addWidget(m_baudCombo);
    portRow->addWidget(m_refreshBtn);
    portRow->addWidget(m_connectBtn);
    portRow->addStretch();
    portGroup->setLayout(portRow);
    root->addWidget(portGroup);

    /* ---- Firmware File Group ---- */
    auto *fileGroup = new QGroupBox("Firmware");
    auto *fileRow   = new QHBoxLayout;

    m_filePath  = new QLineEdit;
    m_filePath->setReadOnly(true);
    m_filePath->setPlaceholderText("No file selected ...");
    m_browseBtn = new QPushButton("Browse ...");

    fileRow->addWidget(m_filePath, 1);
    fileRow->addWidget(m_browseBtn);
    fileGroup->setLayout(fileRow);
    root->addWidget(fileGroup);

    /* ---- Options Group ---- */
    auto *optGroup = new QGroupBox("Options");
    auto *optForm  = new QFormLayout;

    m_versionEdit = new QLineEdit("v1.0.0");
    m_encCombo    = new QComboBox;
    m_encCombo->addItem("None",       FirmwarePacker::None);
    m_encCombo->addItem("XOR Simple", FirmwarePacker::XOR_Simple);

    optForm->addRow("Version:",  m_versionEdit);
    optForm->addRow("Encryption:", m_encCombo);
    optGroup->setLayout(optForm);
    root->addWidget(optGroup);

    /* ---- Transfer Group ---- */
    auto *xferGroup = new QGroupBox("Transfer");
    auto *xferLayout = new QVBoxLayout;

    m_progressBar = new QProgressBar;
    m_progressBar->setValue(0);

    auto *btnRow = new QHBoxLayout;
    m_sendBtn   = new QPushButton("Send Firmware");
    m_cancelBtn = new QPushButton("Cancel");
    m_cancelBtn->setEnabled(false);
    btnRow->addWidget(m_sendBtn);
    btnRow->addWidget(m_cancelBtn);
    btnRow->addStretch();

    xferLayout->addWidget(m_progressBar);
    xferLayout->addLayout(btnRow);
    xferGroup->setLayout(xferLayout);
    root->addWidget(xferGroup);

    /* ---- Log Group ---- */
    auto *logGroup = new QGroupBox("Log");
    auto *logLayout = new QVBoxLayout;

    m_logView = new QPlainTextEdit;
    m_logView->setReadOnly(true);
    m_logView->setMaximumBlockCount(1000);
    m_logView->setFont(QFont("Consolas", 10));

    logLayout->addWidget(m_logView);
    logGroup->setLayout(logLayout);
    root->addWidget(logGroup, 1);   // stretch factor 1

    /* ---- Connections ---- */
    connect(m_refreshBtn,  &QPushButton::clicked, this, &MainWindow::onRefreshPorts);
    connect(m_connectBtn,  &QPushButton::clicked, this, &MainWindow::onConnectToggle);
    connect(m_browseBtn,   &QPushButton::clicked, this, &MainWindow::onBrowseFile);
    connect(m_sendBtn,     &QPushButton::clicked, this, &MainWindow::onSend);
    connect(m_cancelBtn,   &QPushButton::clicked, this, &MainWindow::onCancel);
}

/* ------------------------------------------------------------------ */
/*  Slots                                                              */
/* ------------------------------------------------------------------ */
void MainWindow::onRefreshPorts()
{
    m_portCombo->clear();
    for (const auto &name : SerialPort::enumerate())
        m_portCombo->addItem(name);
    log(QString("Scanned ports: %1 found").arg(m_portCombo->count()));
}

void MainWindow::onConnectToggle()
{
    if (m_connected) {
        m_serial->close();
        m_connectBtn->setText("Connect");
        log("Disconnected.");
        return;
    }

    if (m_portCombo->currentText().isEmpty()) {
        QMessageBox::warning(this, "Error", "No serial port selected.");
        return;
    }

    if (m_serial->open(m_portCombo->currentText(),
                       m_baudCombo->currentText().toInt())) {
        m_connectBtn->setText("Disconnect");
        log(QString("Connected: %1 @ %2 baud")
            .arg(m_portCombo->currentText())
            .arg(m_baudCombo->currentText()));
    }
}

void MainWindow::onBrowseFile()
{
    QString path = QFileDialog::getOpenFileName(this, "Select Firmware",
                                                 QString(), "Binary (*.bin);;All (*.*)");
    if (path.isEmpty()) return;
    m_filePath->setText(path);
    log("Selected: " + path);
}

void MainWindow::onSend()
{
    if (!m_connected) {
        QMessageBox::warning(this, "Error", "Serial port not connected.");
        return;
    }
    if (m_filePath->text().isEmpty()) {
        QMessageBox::warning(this, "Error", "No firmware file selected.");
        return;
    }

    /* Read binary */
    QFile f(m_filePath->text());
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::critical(this, "Error", "Cannot open file:\n" + f.errorString());
        return;
    }
    QByteArray raw = f.readAll();
    f.close();

    if (raw.isEmpty()) {
        QMessageBox::warning(this, "Error", "File is empty.");
        return;
    }

    /* Pack */
    QString version = m_versionEdit->text().trimmed();
    if (version.isEmpty()) version = "v1.0.0";

    auto enc = static_cast<FirmwarePacker::Encryption>(
                   m_encCombo->currentData().toInt());

    m_packedData = FirmwarePacker::pack(raw, version, enc);

    log(QString("Packed: %1 → %2 bytes | ver=%3 | enc=%4")
        .arg(m_filePath->text())
        .arg(m_packedData.size())
        .arg(version)
        .arg(m_encCombo->currentText()));

    /* Start transfer */
    setTransferEnabled(false);
    m_progressBar->setValue(0);
    m_ymodem->send(m_packedData, "firmware.bin");
}

void MainWindow::onCancel()
{
    m_ymodem->cancel();
    setTransferEnabled(true);
    m_progressBar->setValue(0);
    log("Transfer cancelled by user.");
}

void MainWindow::onProgress(int percent)
{
    m_progressBar->setValue(percent);
}

void MainWindow::onPacketSent(int current, int total)
{
    log(QString("Packet %1/%2").arg(current).arg(total));
}

void MainWindow::onTransferFinished(bool success, const QString &msg)
{
    setTransferEnabled(true);
    if (success)
        log("SUCCESS: " + msg);
    else
        log("FAILED: " + msg);
}

void MainWindow::onSerialError(const QString &err)
{
    log("SERIAL ERROR: " + err);
    m_connectBtn->setText("Connect");
    m_connected = false;
}

void MainWindow::onLog(const QString &msg)
{
    log(msg);
}

/* ------------------------------------------------------------------ */
/*  Helpers                                                            */
/* ------------------------------------------------------------------ */
void MainWindow::log(const QString &msg)
{
    QString timestamp = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_logView->appendPlainText(QString("[%1] %2").arg(timestamp, msg));
}

void MainWindow::setTransferEnabled(bool enabled)
{
    m_sendBtn->setEnabled(enabled);
    m_cancelBtn->setEnabled(!enabled);
    m_browseBtn->setEnabled(enabled);
    m_portCombo->setEnabled(enabled);
    m_connectBtn->setEnabled(enabled);
    m_refreshBtn->setEnabled(enabled);
}
