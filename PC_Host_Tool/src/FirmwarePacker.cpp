#include "FirmwarePacker.h"
#include <cstring>

uint32_t FirmwarePacker::calcCRC32(const QByteArray &data)
{
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t crc = i;
            for (int j = 0; j < 8; j++)
                crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320) : (crc >> 1);
            table[i] = crc;
        }
        init = true;
    }
    uint32_t crc = 0xFFFFFFFF;
    for (int i = 0; i < data.size(); i++)
        crc = table[(crc ^ (uint8_t)data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFF;
}

void FirmwarePacker::xorScramble(QByteArray &data, uint8_t key)
{
    for (int i = 0; i < data.size(); i++)
        data[i] = data[i] ^ (key + static_cast<uint8_t>(i & 0xFF));
}

uint32_t FirmwarePacker::parseVersion(const QString &version)
{
    QString v = version;
    if (v.startsWith('v') || v.startsWith('V'))
        v = v.mid(1);
    auto parts = v.split('.');
    uint32_t major = parts.size() > 0 ? parts[0].toUInt() : 0;
    uint32_t minor = parts.size() > 1 ? parts[1].toUInt() : 0;
    uint32_t patch = parts.size() > 2 ? parts[2].toUInt() : 0;
    return (major << 16) | (minor << 8) | patch;
}

QByteArray FirmwarePacker::pack(const QByteArray &firmware,
                                 const QString &version,
                                 Encryption enc)
{
    QByteArray payload = firmware;
    uint32_t crc = calcCRC32(payload);

    if (enc == XOR_Simple)
        xorScramble(payload, 0x5A);

    Header hdr;
    std::memset(&hdr, 0, sizeof(hdr));
    hdr.magic      = FW_MAGIC;
    hdr.version    = parseVersion(version);
    hdr.size       = payload.size();
    hdr.crc32      = crc;
    hdr.encryption = (uint8_t)enc;

    QByteArray result;
    result.append(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    result.append(payload);
    return result;
}
