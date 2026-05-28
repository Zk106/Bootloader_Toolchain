#ifndef YMODEMSENDER_H
#define YMODEMSENDER_H

#include <QObject>
#include <QTimer>
#include <QByteArray>

class SerialPort;

class YModemSender : public QObject {
    Q_OBJECT
public:
    explicit YModemSender(SerialPort *port, QObject *parent = nullptr);
    ~YModemSender();

    void send(const QByteArray &packedData, const QString &fileName = "firmware.bin");
    void cancel();
    bool isBusy() const;

signals:
    void progress(int percent);
    void packetSent(int current, int total);
    void finished(bool success, const QString &message);
    void logMessage(const QString &msg);

private slots:
    void onDataReceived(const QByteArray &data);
    void onTimeout();

private:
    enum State {
        IDLE, WAIT_START, WAIT_FILE_ACK,
        DATA_SEND, WAIT_DATA_ACK,
        EOT_SENT, WAIT_EOT_RESP,
        NULL_SENT, WAIT_NULL_ACK,
        DONE, ERROR
    };

    void sendFilePacket();
    void sendDataPacket();
    void sendEOT();
    void sendNullPacket();
    void fail(const QString &msg);

    static uint16_t crc16(const uint8_t *data, uint32_t len);
    static QByteArray makePacket(int seq, const QByteArray &data, int size);

    static const int PACKET_128 = 128;
    static const int MAX_RETRIES = 5;
    static const int TIMEOUT_MS  = 3000;

    SerialPort *m_port;
    QTimer     *m_timer;
    State       m_state;
    QByteArray  m_data;
    QString     m_fileName;
    int         m_totalPackets;
    int         m_curPacket;
    int         m_retries;
    bool        m_cancelled;
    bool        m_eotAcked;   // received ACK for EOT
};

#endif // YMODEMSENDER_H
