#include "YModemSender.h"
#include "SerialPort.h"
#include <QFileInfo>
#include <QtGlobal>

/* ------------------------------------------------------------------ */
/*  CRC16-CCITT (poly 0x1021, init 0x0000)                            */
/* ------------------------------------------------------------------ */
uint16_t YModemSender::crc16(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int j = 0; j < 8; j++)
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
    }
    return crc;
}

/* ------------------------------------------------------------------ */
/*  Build a YModem packet: SOH + seq + ~seq + data[128] + CRC16       */
/* ------------------------------------------------------------------ */
QByteArray YModemSender::makePacket(int seq, const QByteArray &data, int size)
{
    QByteArray block = data;
    if (block.size() < size)
        block.append(QByteArray(size - block.size(), '\0'));

    QByteArray pkt;
    pkt.resize(3 + size + 2);
    pkt[0] = 0x01;                            // SOH
    pkt[1] = static_cast<char>(seq & 0xFF);
    pkt[2] = static_cast<char>((~seq) & 0xFF);
    memcpy(pkt.data() + 3, block.constData(), size);

    uint16_t crc = crc16(reinterpret_cast<const uint8_t*>(block.constData()), size);
    pkt[3 + size]     = static_cast<char>((crc >> 8) & 0xFF);
    pkt[3 + size + 1] = static_cast<char>(crc & 0xFF);
    return pkt;
}

/* ------------------------------------------------------------------ */
/*  Constructor / Destructor                                           */
/* ------------------------------------------------------------------ */
YModemSender::YModemSender(SerialPort *port, QObject *parent)
    : QObject(parent), m_port(port), m_timer(new QTimer(this)),
      m_state(IDLE), m_totalPackets(0), m_curPacket(0),
      m_retries(0), m_cancelled(false), m_eotAcked(false)
{
    connect(m_port, &SerialPort::dataReceived, this, &YModemSender::onDataReceived);
    connect(m_timer, &QTimer::timeout, this, &YModemSender::onTimeout);
}

YModemSender::~YModemSender() { cancel(); }

bool YModemSender::isBusy() const
{
    return m_state != IDLE && m_state != DONE && m_state != ERROR;
}

void YModemSender::cancel()
{
    m_cancelled = true;
    m_timer->stop();
    m_state = IDLE;
}

/* ------------------------------------------------------------------ */
/*  Public: start transfer                                             */
/* ------------------------------------------------------------------ */
void YModemSender::send(const QByteArray &packedData, const QString &fileName)
{
    if (isBusy()) return;

    m_data     = packedData;
    m_fileName = QFileInfo(fileName).fileName();
    m_state    = WAIT_START;
    m_totalPackets = (m_data.size() + PACKET_128 - 1) / PACKET_128;
    m_curPacket = 0;
    m_retries   = 0;
    m_cancelled = false;
    m_eotAcked  = false;

    m_timer->start(TIMEOUT_MS);
    emit logMessage("Waiting for target handshake ('C') ...");
}

/* ------------------------------------------------------------------ */
/*  Incoming serial data → state machine                               */
/* ------------------------------------------------------------------ */
void YModemSender::onDataReceived(const QByteArray &data)
{
    for (int i = 0; i < data.size(); i++)
    {
        uint8_t b = static_cast<uint8_t>(data[i]);

        if (m_cancelled) return;

        switch (m_state)
        {
        /* ---- wait for 'C' from receiver ---- */
        case WAIT_START:
            if (b == 'C') {
                emit logMessage("Handshake received, sending filename packet ...");
                m_timer->stop();
                sendFilePacket();
                m_state = WAIT_FILE_ACK;
                m_timer->start(TIMEOUT_MS);
            }
            break;

        /* ---- wait for ACK/NAK after filename packet ---- */
        case WAIT_FILE_ACK:
            if (b == 0x06) {                        // ACK
                emit logMessage("Filename accepted, sending data ...");
                m_timer->stop();
                m_retries = 0;
                m_curPacket = 0;
                sendDataPacket();
            } else if (b == 0x15) {                 // NAK
                if (++m_retries >= MAX_RETRIES) { fail("NAK limit for filename"); return; }
                emit logMessage(QString("NAK (#%1), resend filename").arg(m_retries));
                m_timer->stop();
                sendFilePacket();
                m_timer->start(TIMEOUT_MS);
            }
            break;

        /* ---- wait for ACK/NAK after data packet ---- */
        case WAIT_DATA_ACK:
            if (b == 0x06) {                        // ACK
                m_timer->stop();
                m_retries = 0;
                m_curPacket++;
                if (m_curPacket >= m_totalPackets) {
                    emit logMessage("All data sent, sending EOT ...");
                    m_state = EOT_SENT;
                    sendEOT();
                } else {
                    sendDataPacket();
                }
            } else if (b == 0x15) {                 // NAK
                if (++m_retries >= MAX_RETRIES) { fail("NAK limit for data"); return; }
                emit logMessage(QString("NAK (#%1), resend packet %2")
                                .arg(m_retries).arg(m_curPacket + 1));
                m_timer->stop();
                sendDataPacket();
                m_timer->start(TIMEOUT_MS);
            }
            break;

        /* ---- wait for response after EOT ---- */
        case WAIT_EOT_RESP:
            if (b == 0x15) {                        // NAK → resend EOT
                if (++m_retries >= MAX_RETRIES) { fail("NAK limit for EOT"); return; }
                m_timer->stop();
                sendEOT();
            } else if (b == 0x06) {                 // ACK → mark, wait for 'C'
                m_eotAcked = true;
                emit logMessage("EOT ACKed, waiting for 'C' ...");
                m_timer->start(TIMEOUT_MS);
            } else if (b == 'C' && m_eotAcked) {    // got 'C' after ACK
                emit logMessage("Sending null packet (end) ...");
                m_timer->stop();
                m_retries = 0;
                sendNullPacket();
                m_state = WAIT_NULL_ACK;
                m_timer->start(TIMEOUT_MS);
            } else if (b == 'C') {                  // 'C' without ACK (some receivers)
                emit logMessage("Sending null packet (end) ...");
                m_timer->stop();
                m_retries = 0;
                sendNullPacket();
                m_state = WAIT_NULL_ACK;
                m_timer->start(TIMEOUT_MS);
            }
            break;

        /* ---- wait for final ACK after null packet ---- */
        case WAIT_NULL_ACK:
            if (b == 0x06) {                        // ACK → done
                m_timer->stop();
                m_state = DONE;
                emit progress(100);
                emit logMessage("Transfer completed successfully!");
                emit finished(true, "Transfer completed successfully!");
            } else if (b == 0x15) {
                if (++m_retries >= MAX_RETRIES) { fail("NAK limit for null packet"); return; }
                sendNullPacket();
            }
            break;

        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Timeout handler — retry current packet                             */
/* ------------------------------------------------------------------ */
void YModemSender::onTimeout()
{
    if (m_cancelled) return;

    if (++m_retries >= MAX_RETRIES) {
        fail("Timeout — no response from target");
        return;
    }
    emit logMessage(QString("Timeout (#%1), retrying ...").arg(m_retries));

    switch (m_state) {
    case WAIT_START:    /* receiver should be sending 'C', just re-arm timer */
        m_timer->start(TIMEOUT_MS);
        break;
    case WAIT_FILE_ACK: sendFilePacket();            break;
    case WAIT_DATA_ACK: sendDataPacket(); break;
    case WAIT_EOT_RESP: sendEOT();                   break;
    case WAIT_NULL_ACK: sendNullPacket();            break;
    default:
        m_retries--;  /* not our problem */
        break;
    }
}

/* ------------------------------------------------------------------ */
/*  Packet send helpers                                                */
/* ------------------------------------------------------------------ */
void YModemSender::sendFilePacket()
{
    QByteArray info;
    info.append(m_fileName.toUtf8());
    info.append(static_cast<char>(0));
    info.append(QByteArray::number(m_data.size()));
    info.append(static_cast<char>(0));

    QByteArray pkt = makePacket(0, info, PACKET_128);
    m_port->write(pkt);
    m_timer->start(TIMEOUT_MS);
    emit logMessage(QString("File: %1  Size: %2 bytes").arg(m_fileName).arg(m_data.size()));
}

void YModemSender::sendDataPacket()
{
    int offset = m_curPacket * PACKET_128;
    int size   = qMin(m_data.size() - offset, PACKET_128);
    QByteArray chunk = m_data.mid(offset, size);

    QByteArray pkt = makePacket(m_curPacket + 1, chunk, PACKET_128);
    m_port->write(pkt);
    m_state = WAIT_DATA_ACK;
    m_timer->start(TIMEOUT_MS);

    int pct = qMin((m_curPacket * 100) / qMax(m_totalPackets, 1), 99);
    emit progress(pct);
    emit packetSent(m_curPacket + 1, m_totalPackets);
}

void YModemSender::sendEOT()
{
    QByteArray eot(1, 0x04);
    m_port->write(eot);
    m_timer->start(TIMEOUT_MS);
    m_state = WAIT_EOT_RESP;
    emit logMessage("EOT sent");
}

void YModemSender::sendNullPacket()
{
    QByteArray empty(PACKET_128, 0x00);
    QByteArray pkt = makePacket(0, empty, PACKET_128);
    m_port->write(pkt);
    m_timer->start(TIMEOUT_MS);
    emit logMessage("Null packet sent");
}

void YModemSender::fail(const QString &msg)
{
    m_state = ERROR;
    m_timer->stop();
    emit logMessage("ERROR: " + msg);
    emit finished(false, msg);
}
