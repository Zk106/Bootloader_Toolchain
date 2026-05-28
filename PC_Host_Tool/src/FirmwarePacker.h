#ifndef FIRMWAREPACKER_H
#define FIRMWAREPACKER_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <cstdint>

class FirmwarePacker {
public:
    #pragma pack(push, 1)
    struct Header {
        uint32_t magic;
        uint32_t version;
        uint32_t size;
        uint32_t crc32;
        uint8_t  encryption;
        uint8_t  reserved[15];
    };
    #pragma pack(pop)

    enum Encryption { None = 0, XOR_Simple = 1 };

    static const uint32_t FW_MAGIC     = 0xA5A5A5A5UL;
    static const uint32_t HEADER_SIZE  = 32;

    static QByteArray pack(const QByteArray &firmware,
                           const QString &version,
                           Encryption enc);
    static uint32_t calcCRC32(const QByteArray &data);
    static void     xorScramble(QByteArray &data, uint8_t key);

private:
    static uint32_t parseVersion(const QString &version);
};

#endif // FIRMWAREPACKER_H
