#include "SerialPort.h"

SerialPort::SerialPort(QObject *parent)
    : QObject(parent), m_port(new QSerialPort(this))
{
    connect(m_port, &QSerialPort::readyRead, this, &SerialPort::onReadyRead);
    connect(m_port, &QSerialPort::errorOccurred, this, &SerialPort::onError);
}

SerialPort::~SerialPort() { close(); }

QStringList SerialPort::enumerate()
{
    QStringList ports;
    for (const auto &info : QSerialPortInfo::availablePorts())
        ports << info.portName();
    return ports;
}

bool SerialPort::open(const QString &portName, qint32 baudRate)
{
    if (m_port->isOpen())
        m_port->close();

    m_port->setPortName(portName);
    m_port->setBaudRate(baudRate);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);

    if (!m_port->open(QIODevice::ReadWrite)) {
        emit errorOccurred(m_port->errorString());
        return false;
    }
    emit connected();
    return true;
}

void SerialPort::close()
{
    if (m_port->isOpen()) {
        m_port->close();
        emit disconnected();
    }
}

bool SerialPort::isOpen() const { return m_port->isOpen(); }

qint64 SerialPort::write(const QByteArray &data) { return m_port->write(data); }

void SerialPort::onReadyRead() { emit dataReceived(m_port->readAll()); }

void SerialPort::onError(QSerialPort::SerialPortError error)
{
    if (error != QSerialPort::NoError)
        emit errorOccurred(m_port->errorString());
}
