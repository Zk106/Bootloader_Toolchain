# Bootloader Toolchain — 技术详解与代码分析

> 本文档对 PC_Host_Tool (Qt/C++17) 和 Bootloader_FW (C/STM32F103) 进行逐模块、逐文件的代码级详解，包含核心算法、协议实现、状态机设计等技术要点。

---

## 目录

1. [项目整体架构](#1-项目整体架构)
2. [PC_Host_Tool 上位机详解](#2-pc_host_tool-上位机详解)
   - 2.1 [入口 (main.cpp)](#21-入口-maincpp)
   - 2.2 [串口管理 (SerialPort)](#22-串口管理-serialport)
   - 2.3 [固件打包 (FirmwarePacker)](#23-固件打包-firmwarepacker)
   - 2.4 [YModem 发送 (YModemSender)](#24-ymodem-发送-ymodemsender)
   - 2.5 [UI 主窗口 (MainWindow)](#25-ui-主窗口-mainwindow)
3. [Bootloader_FW 详解](#3-bootloader_fw-详解)
   - 3.1 [包头定义 (fw_header.h)](#31-包头定义-fw_headerh)
   - 3.2 [XOR 加解密 (crypto.c)](#32-xor-加解密-cryptoc)
   - 3.3 [Bootloader 主逻辑 (boot_main.c)](#33-bootloader-主逻辑-boot_mainc)
   - 3.4 [YModem 接收 (ymodem.c)](#34-ymodem-接收-ymodemc)
4. [YModem 协议深度分析](#4-ymodem-协议深度分析)
5. [Flash 分区与安全机制](#5-flash-分区与安全机制)

---

## 1. 项目整体架构

```
┌──────────────────────────────────────────────────────────────────────────┐
│                         PC_Host_Tool (Qt/C++17)                          │
│                                                                          │
│  main.cpp ──→ MainWindow ──→ FirmwarePacker ──→ YModemSender            │
│  入口           UI             包头/CRC32/加密       状态机/发送        │
│                                ↓                          ↑             │
│                          SerialPort ───────────────────────┘             │
│                          (枚举/连接/读写)                                 │
├─────────────────────────────────── 串口 ─────────────────────────────────┤
│                         Bootloader_FW (C/STM32F103)                      │
│                                                                          │
│  boot_main.c ──→ ymodem.c ──→ flash_if.c ──→ JumpToApp()               │
│  主逻辑          YModem接收     Flash写入       跳转                      │
│     ↑                ↑              ↑                                    │
│  crypto.c        fw_header.h    flash_if.h                               │
│  XOR解密          包头定义       Flash分区                                │
└──────────────────────────────────────────────────────────────────────────┘
```

### 通信流程

```
PC 上位机 (YModem Sender)              STM32 Bootloader (YModem Receiver)
───────────────────────────             ───────────────────────────────────
  1. 等待接收方 'C' 握手          ←→    1. 发送 'C' (CRC 模式请求)
  2. 发送文件名包 (SOH+seq+data)  ──→    2. 接收文件名包 → ACK
  3. 等待 ACK                     ←──    3. 发送 ACK
  4. 发送数据包 (seq=1,2,3...)    ──→    4. 接收数据 → CRC校验 → ACK
  5. 等待 ACK                     ←──    5. 发送 ACK
  6. ... 循环直到数据发完 ...
  7. 发送 EOT                     ──→    6. 接收 EOT → NAK (确认)
  8. 等待 NAK                     ←──    7. 发送 NAK
  9. 发送 EOT                     ──→    8. 接收 EOT → ACK → 发 'C'
  10. 等待 ACK + 'C'              ←──    9. 发送 ACK + 'C'
  11. 发送空包 (结束)             ──→    10. 接收空包 → ACK
  12. 等待 ACK                    ←──    11. 发送 ACK → 完成
  13. 成功收尾
```

---

## 2. PC_Host_Tool 上位机详解

### 2.1 入口 (main.cpp)

```cpp
#include <QApplication>
#include "MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName("STM32 Firmware Uploader");
    app.setApplicationVersion("2.0.0");
    app.setStyle("Fusion");                  // 跨平台统一风格

    MainWindow w;
    w.show();
    return app.exec();
}
```

**要点**：
- `setStyle("Fusion")` 使 Windows/Linux/macOS 下的 UI 风格一致
- ApplicationName 和 ApplicationVersion 用于 QSettings 和系统托盘

### 2.2 串口管理 (SerialPort)

**SerialPort.h** — 基于 QSerialPort 的 RAII 封装：

```cpp
class SerialPort : public QObject {
    Q_OBJECT
public:
    static QStringList enumerate();           // 扫描可用串口
    bool open(const QString &portName, qint32 baudRate = 115200);
    void close();
    qint64 write(const QByteArray &data);     // 发送数据

signals:
    void dataReceived(const QByteArray &data); // 收到数据上行
    void errorOccurred(const QString &error);
    void connected();
    void disconnected();
};
```

**SerialPort.cpp** — 关键实现：

```cpp
bool SerialPort::open(const QString &portName, qint32 baudRate)
{
    if (m_port->isOpen()) m_port->close();    // 先关再开，避免重复

    m_port->setPortName(portName);
    m_port->setBaudRate(baudRate);
    m_port->setDataBits(QSerialPort::Data8);  // 8 位数据
    m_port->setParity(QSerialPort::NoParity); // 无校验
    m_port->setStopBits(QSerialPort::OneStop); // 1 位停止

    if (!m_port->open(QIODevice::ReadWrite)) {
        emit errorOccurred(m_port->errorString());
        return false;
    }
    emit connected();
    return true;
}
```

**设计考量**：
- 串口参数固定为 115200-8N1，与 Bootloader 匹配
- `dataReceived` 信号将原始字节转发给 YModemSender
- `errorOccurred` 转发给 MainWindow 显示日志

### 2.3 固件打包 (FirmwarePacker)

**FirmwarePacker.h** — 纯静态类，无状态：

```cpp
class FirmwarePacker {
public:
    #pragma pack(push, 1)
    struct Header {
        uint32_t magic;      // FW_MAGIC = 0xA5A5A5A5
        uint32_t version;    // (major<<16)|(minor<<8)|patch
        uint32_t size;       // 负载大小 (不含包头)
        uint32_t crc32;      // 负载 CRC32
        uint8_t  encryption; // 0=None, 1=XOR
        uint8_t  reserved[15]; // 填充到 32 字节
    };
    #pragma pack(pop)

    static QByteArray pack(const QByteArray &firmware,
                           const QString &version,
                           Encryption enc);
    static uint32_t calcCRC32(const QByteArray &data);
    static void     xorScramble(QByteArray &data, uint8_t key);
};
```

**为什么需要 `#pragma pack(1)`？**

Header 结构体需要与 Bootloader 端的 `__attribute__((packed))` 二进制兼容。不加 pack 时，编译器会在字段间插入 padding（尤其在 uint8_t 之前），导致 `sizeof(Header)` 与预期不符，Bootloader 解析时会读到错误偏移。

#### CRC32 查表法实现

```cpp
uint32_t FirmwarePacker::calcCRC32(const QByteArray &data)
{
    static uint32_t table[256];       // 静态表，只初始化一次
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
```

**算法说明**：
- 多项式 `0xEDB88320` 是标准 CRC-32/IEEE 802.3 的**反射形式**
- `static` 局部变量使得表只需在首次调用时初始化一次
- 查表法比逐位计算快约 8 倍（用空间换时间：256 字 × 4 字节 = 1KB 表空间）

#### XOR 加密（与 Bootloader 对称）

```cpp
void FirmwarePacker::xorScramble(QByteArray &data, uint8_t key)
{
    for (int i = 0; i < data.size(); i++)
        data[i] = data[i] ^ (key + static_cast<uint8_t>(i & 0xFF));
}
```

**与 Bootloader 的对称关系**：

| 端 | 函数 | 操作 |
|----|------|------|
| 上位机 | `xorScramble(data, 0x5A)` | `data[i] ^= (0x5A + i)` |
| Bootloader | `Crypto_XOR_Scramble_WithOffset(data, len, XOR_KEY, offset)` | `data[i] ^= (0x5A + offset + i)` |

两个函数使用相同的 `key + offset` 算法，因此加密和解密是同一操作（XOR 对称性，两次 XOR 恢复原值）。

#### 打包函数

```cpp
QByteArray FirmwarePacker::pack(const QByteArray &firmware,
                                 const QString &version,
                                 Encryption enc)
{
    QByteArray payload = firmware;
    uint32_t crc = calcCRC32(payload);     // 1. 计算原始 CRC32

    if (enc == XOR_Simple)
        xorScramble(payload, 0x5A);        // 2. 加密负载

    Header hdr;                            // 3. 构造包头
    std::memset(&hdr, 0, sizeof(hdr));
    hdr.magic      = FW_MAGIC;
    hdr.version    = parseVersion(version);
    hdr.size       = payload.size();
    hdr.crc32      = crc;
    hdr.encryption = (uint8_t)enc;

    QByteArray result;
    result.append(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    result.append(payload);                // 4. 包头 + 负载拼接
    return result;
}
```

**打包后的固件布局**：

```
┌─────────────────────────────────────────────────────────┐
│ FW_Header (32 bytes)                                     │
│ ┌──────┬─────────┬──────┬───────┬──────────┬──────────┐ │
│ │Magic │ Version │ Size │ CRC32 │Encrypt(1)│ Reserved │ │
│ │4字节 │  4字节  │4字节 │ 4字节 │  1字节   │ 15字节   │ │
│ └──────┴─────────┴──────┴───────┴──────────┴──────────┘ │
├─────────────────────────────────────────────────────────┤
│ Firmware Payload (N bytes, 可能已 XOR 加密)              │
└─────────────────────────────────────────────────────────┘
```

### 2.4 YModem 发送 (YModemSender)

**YModemSender 状态机** — 最复杂的模块，使用**事件驱动状态机**模式：

```
                  ┌──────────┐
                  │   IDLE   │
                  └────┬─────┘
                       │ send() 被调用
                       ↓
                  ┌──────────┐    收到 'C'
                  │WAIT_START│────────────┐
                  └──────────┘            │
                                          ↓
                                   ┌─────────────┐     ACK
                                   │WAIT_FILE_ACK │──────────┐
                                   └─────────────┘          │
                                        ↑    │              ↓
                                        │    │ NAK      ┌──────────┐
                                        └────┘          │DATA_SEND │
                                                         └────┬─────┘
                                                              │
                                                         ┌─────────────┐
                                                    ┌───│WAIT_DATA_ACK│
                                                    │   └─────────────┘
                                                    │    ACK & 还有数据
                                                    └──────────────────┘
                                                    ACK & 数据发完
                                                         ↓
                                                    ┌──────────┐
                                                    │ EOT_SENT │
                                                    └────┬─────┘
                                                         │
                                                    ┌─────────────┐
                                            ┌──────│WAIT_EOT_RESP│
                                            │      └─────────────┘
                                            │  ACK+│  'C'
                                            │      ↓
                                            │ ┌───────────┐
                                            │ │NULL_SENT  │
                                            │ └─────┬─────┘
                                            │       │
                                            │  ┌─────────────┐
                                            └─→│WAIT_NULL_ACK│── ACK → DONE
                                               └─────────────┘
```

#### CRC16-CCITT 实现

```cpp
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
```

**CRC16-CCITT 参数**：
- 多项式：`0x1021` (`x^16 + x^12 + x^5 + 1`)
- 初始值：`0x0000`
- 异或输出：`0x0000`（不移位）
- 每个 YModem 数据包独立校验，128 字节数据 → 2 字节 CRC

#### 打包一个 YModem 帧

```cpp
QByteArray YModemSender::makePacket(int seq, const QByteArray &data, int size)
{
    QByteArray block = data;
    if (block.size() < size)
        block.append(QByteArray(size - block.size(), '\0'));

    QByteArray pkt;
    pkt.resize(3 + size + 2);
    pkt[0] = 0x01;                            // SOH (128 字节包)
    pkt[1] = static_cast<char>(seq & 0xFF);   // 序列号
    pkt[2] = static_cast<char>((~seq) & 0xFF); // 补码 (校验用)

    memcpy(pkt.data() + 3, block.constData(), size);  // 数据块

    uint16_t crc = crc16(...);
    pkt[3 + size]     = static_cast<char>((crc >> 8) & 0xFF);  // CRC 高字节
    pkt[3 + size + 1] = static_cast<char>((crc & 0xFF));       // CRC 低字节
    return pkt;
}
```

**YModem 帧格式**：
```
┌──────┬───────┬───────┬──────────────────────────────────┬──────────────┐
│ SOH  │  Seq  │ ~Seq  │  Data (128 bytes)                │ CRC16 (2B)   │
│ 0x01 │ 0..FF │~0..FF │  实际数据不足时补 \0             │  Big-endian  │
└──────┴───────┴───────┴──────────────────────────────────┴──────────────┘
```

#### 状态机核心 — 数据分发

```cpp
void YModemSender::onDataReceived(const QByteArray &data)
{
    for (int i = 0; i < data.size(); i++) {
        uint8_t b = static_cast<uint8_t>(data[i]);
        if (m_cancelled) return;

        switch (m_state) {
        case WAIT_START:
            if (b == 'C') {                     // 握手信号
                sendFilePacket();
                m_state = WAIT_FILE_ACK;
            }
            break;

        case WAIT_FILE_ACK:
            if (b == 0x06) {                    // ACK
                m_curPacket = 0;
                sendDataPacket();               // 开始发数据
            } else if (b == 0x15) {             // NAK → 重传文件名
                if (++m_retries >= MAX_RETRIES) fail("...");
                sendFilePacket();
            }
            break;

        case WAIT_DATA_ACK:
            if (b == 0x06) {                    // ACK
                m_curPacket++;
                if (m_curPacket >= m_totalPackets)
                    sendEOT();                  // 数据全部确认 → EOT
                else
                    sendDataPacket();           // 继续下一包
            } else if (b == 0x15) {             // NAK → 重传当前包
                sendDataPacket();
            }
            break;

        case WAIT_EOT_RESP:                     // EOT 后等待响应
            if (b == 0x15) sendEOT();           // NAK → 重发 EOT
            else if (b == 0x06) m_eotAcked = true; // ACK → 等 'C'
            else if (b == 'C') sendNullPacket();   // 'C' → 结束
            break;

        case WAIT_NULL_ACK:
            if (b == 0x06) {                    // 最终 ACK → 完成
                m_state = DONE;
                emit finished(true, "Transfer completed!");
            }
            break;
        }
    }
}
```

**超时处理**：

```cpp
void YModemSender::onTimeout()
{
    if (++m_retries >= MAX_RETRIES) {           // 最多重试 5 次
        fail("Timeout — no response from target");
        return;
    }
    switch (m_state) {
    case WAIT_FILE_ACK: sendFilePacket();       break;
    case WAIT_DATA_ACK: sendDataPacket();        break;
    case WAIT_EOT_RESP: sendEOT();              break;
    case WAIT_NULL_ACK: sendNullPacket();        break;
    }
}
```

**设计要点**：
- 每一个 "wait" 状态都有对应的超时处理
- 超时和 NAK 都计入 `m_retries`，任一方向达到上限即终止
- 发送函数 (如 `sendDataPacket()`) 内部设置 `m_state = WAIT_DATA_ACK`，保证状态一致性

### 2.5 UI 主窗口 (MainWindow)

**MainWindow.h** — UI 组件一览：

```cpp
class MainWindow : public QMainWindow {
    /* UI 控件 */
    QComboBox       *m_portCombo;     // 串口选择
    QComboBox       *m_baudCombo;     // 波特率
    QPushButton     *m_connectBtn;    // 连接/断开
    QLineEdit       *m_filePath;      // 固件路径
    QLineEdit       *m_versionEdit;   // 版本号
    QComboBox       *m_encCombo;      // 加密方式
    QPushButton     *m_sendBtn;       // 发送
    QPushButton     *m_cancelBtn;     // 取消
    QProgressBar    *m_progressBar;   // 进度条
    QPlainTextEdit  *m_logView;       // 日志
};
```

**UI 布局**（`setupUI()` 的层次结构）：

```
MainWindow (560×640)
├── QGroupBox "Serial Port"
│   └── [COM3 ▾] [115200 ▾] [Refresh] [Connect]
├── QGroupBox "Firmware"
│   └── [firmware.bin ________________] [Browse...]
├── QGroupBox "Options"
│   ├── Version: [v1.0.0    ]
│   └── Encryption: [None ▾]
├── QGroupBox "Transfer"
│   ├── [████████████████░░░░░░░░░░░░] 45%
│   └── [Send Firmware] [Cancel]
├── QGroupBox "Log"
│   └── [14:30:00] Tool ready...
└── StatusBar: "AI-Assisted Development | Vibecoding Project"
```

**发送流程** (`onSend()`)：

```cpp
void MainWindow::onSend()
{
    // 1. 前置检查
    if (!m_connected) { QMessageBox::warning(...); return; }
    if (m_filePath->text().isEmpty()) { ... return; }

    // 2. 读取二进制文件
    QFile f(m_filePath->text());
    f.open(QIODevice::ReadOnly);
    QByteArray raw = f.readAll();

    // 3. FirmwarePacker 打包
    QString version = m_versionEdit->text().trimmed();
    auto enc = static_cast<FirmwarePacker::Encryption>(
                   m_encCombo->currentData().toInt());
    m_packedData = FirmwarePacker::pack(raw, version, enc);

    // 4. 启动 YModem 传输
    setTransferEnabled(false);           // 禁用 UI 防止误操作
    m_ymodem->send(m_packedData, "firmware.bin");
}
```

**信号连接**：

```cpp
// MainWindow 构造函数中:
connect(m_serial, &SerialPort::connected,    ...);    // 更新连接状态
connect(m_serial, &SerialPort::errorOccurred, this, &MainWindow::onSerialError);
connect(m_ymodem, &YModemSender::progress,   m_progressBar, &QProgressBar::setValue);
connect(m_ymodem, &YModemSender::logMessage, this, &MainWindow::onLog);
connect(m_ymodem, &YModemSender::finished,   this, &MainWindow::onTransferFinished);
```

---

## 3. Bootloader_FW 详解

### 3.1 包头定义 (fw_header.h)

```c
#ifndef __FW_HEADER_H
#define __FW_HEADER_H

#define FW_MAGIC            0xA5A5A5A5UL    // 防误刷魔数
#define FW_HEADER_SIZE      32              // 包头固定 32 字节

#define FW_ENC_NONE         0               // 无加密
#define FW_ENC_XOR_SIMPLE   1               // XOR 加密

#define FW_VERSION(major, minor, patch) \
    (((major) << 16) | ((minor) << 8) | (patch))

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;         // 魔数 0xA5A5A5A5
    uint32_t version;       // 版本号 (major<<16|minor<<8|patch)
    uint32_t size;          // 固件负载大小 (字节)
    uint32_t crc32;         // 固件 CRC32 校验值
    uint8_t  encryption;    // 加密类型
    uint8_t  reserved[15];  // 保留字节
} FW_Header;
#pragma pack(pop)

#define XOR_KEY             0x5A

#endif
```

**为什么 magic 是 0xA5A5A5A5？**

- 0xA5 = 0b10100101，交替的比特模式，不易与随机数据或全 0xFF（擦除态）混淆
- ARM Cortex-M 的 Flash 擦除后为 0xFFFFFFFF，写入 0xA5A5A5A5 可以明确区分"空"和"已写入"
- 4 字节的 magic 误匹配概率为 1/2^32 ≈ 23 亿分之一

### 3.2 XOR 加解密 (crypto.c)

```c
void Crypto_XOR_Scramble_WithOffset(uint8_t *data, uint32_t len,
                                    uint8_t key, uint32_t start_offset)
{
    for (uint32_t i = 0; i < len; i++)
        data[i] ^= (key + (uint8_t)((start_offset + i) & 0xFF));
}
```

**加密强度分析**：

| 方案 | 加密 | 模式可见性 |
|------|------|-----------|
| 固定 XOR | `data[i] ^= 0x5A` | 每 256 字节出现重复模式 |
| 偏移 XOR（本项目） | `data[i] ^= (0x5A + i)` | 每个位置不同，无重复模式 |
| AES-128 | 分组加密 | 无统计特征 |

- 偏移 XOR 比固定 XOR 更难通过统计方法破解
- 不适用于真正的安全场景，但能防止"串口监听者直接用烧录器读出"
- 如需更高安全：升级到 AES，但需要评估 STM32F103 的性能开销

### 3.3 Bootloader 主逻辑 (boot_main.c)

#### 三段式 Flash 写入 (带实时解密)

```c
static uint32_t write_offset = 0;
static uint8_t  fw_encryption = FW_ENC_NONE;

static int bl_write(const uint8_t *data, uint32_t len)
{
    if (write_offset == 0) {
        if (Flash_EraseApp() != 0) return -1;  // 首次写入前擦除 App 区
    }

    /* 实时解密：跳过包头部分，只对负载解密 */
    if (fw_encryption == FW_ENC_XOR_SIMPLE
        && write_offset >= FW_HEADER_SIZE) {
        uint8_t *dec = (uint8_t *)data;
        Crypto_XOR_Scramble_WithOffset(dec, len, XOR_KEY,
                                       write_offset - FW_HEADER_SIZE);
        data = dec;
    }

    int ret = Flash_Write(ADDR_APP + write_offset, data, len);
    if (ret == 0) write_offset += len;
    return ret;
}
```

**实时解密的设计考量**：
- 不能先解密整包再写入：RAM 有限（64KB）
- 不能解密后写回原缓冲：YModem 数据包可能为 const 指针
- 每次 `write_offset >= FW_HEADER_SIZE` 后开始解密，确保包头不被破坏

#### 包头验证

```c
static int ValidateHeader(FW_Header *hdr)
{
    if (hdr->magic != FW_MAGIC)          return -1;  // 魔数错误
    if (hdr->encryption != FW_ENC_NONE
        && hdr->encryption != FW_ENC_XOR_SIMPLE)
                                         return -1;  // 未知加密类型
    if (hdr->size == 0
        || hdr->size > SIZE_APP - FW_HEADER_SIZE)
                                         return -1;  // 大小越界
    return 0;
}
```

**校验层次**：
1. Magic 校验 — 拒绝非固件数据
2. Encryption 校验 — 拒绝无法处理的加密类型
3. Size 校验 — 拒绝超出 App 分区容量的数据

#### App 跳转

```c
#define APP_BASE  (ADDR_APP + FW_HEADER_SIZE)  // App 实际起始地址

static void JumpToApp(void)
{
    __disable_irq();                             // 1. 关中断
    SCB_VTOR = APP_BASE;                        // 2. 重映射向量表
    uint32_t sp = *(volatile uint32_t *)APP_BASE;       // 3. 取栈顶
    uint32_t pc = *(volatile uint32_t *)(APP_BASE + 4); // 4. 取复位向量
    __set_MSP(sp);                               // 5. 设栈指针
    ((void (*)(void))pc)();                      // 6. 跳转
}

static int IsAppValid(void)
{
    uint32_t sp = *(volatile uint32_t *)APP_BASE;
    return (sp >= 0x20000000 && sp < 0x20020000) ? 1 : 0;
}
```

**向量表重映射详解**：

Cortex-M3 复位后从 `0x00000000` 取向量，但通过 `SCB->VTOR` 重映射后：

```
Flash 物理布局:
0x08000000: Bootloader 向量表 (32KB)
0x08008000: FW_Header (32B)
0x08008020: App 向量表 ← SCB->VTOR 指向这里
0x08008024: App 复位向量
  ...

中断响应流程 (重映射后):
1. 外设触发中断
2. CPU 从 SCB->VTOR + (IRQn × 4) 取中断向量
3. → 实际从 0x08008020 + (IRQn × 4) 读取
4. → 跳转到 App 的中断服务函数
```

**为什么跳转前必须关中断？**

跳转过程中：
1. 关中断 → 旧向量表仍可用
2. 改 VTOR → 新向量表生效
3. 读 SP/PC → 准备栈和入口
4. 设 SP → 栈切换
5. 跳转 → App 开始
6. App 的 `SystemInit()` 中开中断

如果跳转过程中有中断触发 → 此时 VTOR 已指向 App 区域，但 SP 还是 Bootloader 的 → 中断压栈到错误位置 → HardFault

#### 双通道升级调度

**硬件连接**：

```
HC-06 蓝牙模块               STM32F103ZET6
VCC  ─────────────────────  3.3V/5V
GND  ─────────────────────  GND
TXD  ─────────────────────  PA3  (USART2_RX)
RXD  ─────────────────────  PA2  (USART2_TX)

CH340G USB-TTL              STM32F103ZET6
TXD  ─────────────────────  PB11 (USART3_RX)
RXD  ─────────────────────  PB10 (USART3_TX)
GND  ─────────────────────  GND (必须共地)
```

**HC-06 蓝牙模块的工作原理**：

HC-06 实现的是**透明串口桥**——它把蓝牙无线信号和 UART 串口信号互相转换：

```
手机/电脑 ←[蓝牙空中包]→ HC-06 ←[UART TX/RX 电平]→ STM32 USART2
```

在 MCU 看来，HC-06 和 USB-TTL 都是串口。区别只在于：
- USB-TTL（USART3）：115200 波特率，有线直连，几乎无延迟
- HC-06 BT（USART2）：出厂默认 9600 波特率，蓝牙空口传输，延迟稍大

**双通道检测代码**：

```c
int DoUpgrade(void)
{
    // 1. 定义两个通道：封装了收发函数和名称
    Chan chs[2] = {
        { UART3_SendByte, UART_RecvByte,    "USB-TTL"  },  // USART3 + CH340G
        { UART_BT_SendByte, UART_BT_RecvByte, "HC-06 BT" }, // USART2 + HC-06
    };

    // 2. 轮询两路
    Chan *active = NULL;
    for (int i = 0; i < 2; i++) {
        chs[i].send('C');                    // 发 YModem 握手
        uint8_t dummy;
        if (chs[i].recv(&dummy, 1000) == 0) { // 等 1 秒
            active = &chs[i];                 // 谁先回谁激活
            break;
        }
    }
    ...
    // 3. 激活通道用于后续全部 YModem 通信
    YModem_IO ym = { active->send, active->recv, bl_write_callback };
    YModem_Receive(&ym, &total);
}
```

**为什么用函数指针？** — YModem 协议不关心底层是蓝牙还是有线。它调用 `send()` 发字节，调用 `recv()` 收字节。如果将来加 ESP8266 WiFi 升级，只需要增加 `Chan chs[3]`，YModem 代码一行不改。

**PC 端操作蓝牙升级的完整步骤**：

```
1. 电脑蓝牙搜索 HC-06 → 配对（密码 1234）
2. 电脑上出现虚拟 COM 口（如 COM8）
3. 上位机选 COM8 → Connect
4. 按 STM32 KEY2 上电 → Bootloader 检测到蓝牙通道
5. 上位机 Send Firmware → YModem 传输
6. 升级完成 → STM32 跳转运行新固件
```

### 3.4 YModem 接收 (ymodem.c)

Bootloader 端的 YModem 接收是整个系统的核心—它必须正确解析 PC 端发来的每一帧。

**YModem 接收状态机**：

```
IDLE → 发 'C' → WAIT_SOH → 收到 SOH → PARSE_FILENAME → ACK → WAIT_SOH
                                                               ↓
                                                   收到 STX/SOH → PARSE_DATA
                                                                    ↓
                                                          CRC16 校验 → ACK/NAK
                                                                         ↓
                                                             收到 EOT → ACK → 完成
```

**YModem 数据结构**：

```c
typedef struct {
    void (*send)(uint8_t);                    // UART 发送函数
    int  (*recv)(uint8_t *, uint32_t);        // UART 接收函数 (带超时)
    int  (*write)(const uint8_t *, uint32_t); // Flash 写入回调
} YModem_IO;
```

这种函数指针结构实现了**IO 层与协议层的解耦**—YModem 协议不需要知道底层是 USB 还是蓝牙。

---

## 4. YModem 协议深度分析

### 4.1 协议对比

| 协议 | 数据包大小 | 文件名传输 | 批量 | 校验 | 适用场景 |
|------|-----------|-----------|------|------|---------|
| XModem | 128 B | ❌ | ❌ | CRC16(可选) | 简单数据传输 |
| **YModem** | 128/1024 B | ✅ | ✅ | **CRC16(强制)** | **固件升级** |
| ZModem | 可变 | ✅ | ✅ | CRC32/CRC16 | 大文件传输 |

**YModem 的核心优势**：
1. 文件名和大小在第一包传输 → 接收方可预分配空间
2. CRC16 是强制校验（XModem 可选）→ 可靠性保证
3. 支持批量传输 → 可一次发送多个文件

### 4.2 帧格式详解

```
文件名包 (Packet 0, 128 bytes):
┌──────┬──────┬──────┬────────────────────────────────────────┬──────────────┐
│ SOH  │ 0x00 │ 0xFF │ filename.bin\0 123456\0 [pad 0x00]   │ CRC16 (2B)   │
│ 1B   │ 1B   │ 1B   │    124 bytes max                      │              │
└──────┴──────┴──────┴────────────────────────────────────────┴──────────────┘

数据包 (seq >= 1, 128 bytes):
┌──────┬──────┬──────┬────────────────────────────────────────┬──────────────┐
│ SOH  │ seq  │~seq  │    Firmware data (128 bytes)           │ CRC16 (2B)   │
│ 0x01 │ 1B   │ 1B   │     最多 128 字节，不足补 \0           │              │
└──────┴──────┴──────┴────────────────────────────────────────┴──────────────┘

结束包:
┌──────┐
│ EOT  │
│ 0x04 │
└──────┘

空包 (表示无后续文件):
┌──────┬──────┬──────┬────────────────────────────────────────┬──────────────┐
│ SOH  │ 0x00 │ 0xFF │  128 bytes of 0x00                    │ CRC16 (2B)   │
└──────┴──────┴──────┴────────────────────────────────────────┴──────────────┘
```

### 4.3 握手信号选择

| 信号 | 含义 | 优劣势 |
|------|------|--------|
| NAK (0x15) | 校验和模式 | 兼容老版本, 8 位校验较弱 |
| 'C' (0x43) | CRC 模式（本项目使用） | CRC16 校验强, 现代标准 |

### 4.4 重传策略

```
接收方发现 CRC16 错误 → 发送 NAK
发送方收到 NAK → 重传当前包 (最多 5 次)
发送方 3 秒内未收到任何响应 → 超时重传 (最多 5 次)
5 次都失败 → 终止传输, 报告错误
```

**为什么是 5 次？**
- 3 次过少：一次电磁干扰 + 一次临界时序 = 3 次用完
- 10 次过多：如果通信链路本身有问题，10 次重试只是浪费时间
- 5 次是 X/Y/ZModem 协议族的通用默认值

---

## 5. Flash 分区与安全机制

### 5.1 Flash 分区 (STM32F103ZET6, 512KB)

```
地址范围             分区        大小       用途
─────────────────────────────────────────────────
0x08000000 - 0x08007FFF  Bootloader   32 KB     引导代码
0x08008000 - 0x08087FFF  App 区       512 KB    固件 (Header + Binary)
0x08088000 - 0x080FFFFF  备份区       480 KB    固件备份/回滚
```

**Flash 特性限制**：
- 最小擦除单位：2KB (Page)
- 写入前必须擦除（写 1 变 0，擦除恢复为 1）
- 写入宽度：16-bit (halfword) 或 32-bit (word)
- 典型写入时间：~1ms per 16-bit halfword

### 5.2 安全机制总览

| 层次 | 机制 | 目的 |
|------|------|------|
| 链路 | YModem CRC16 | 防止传输过程单 bit 翻转 |
| 文件 | FW_Header CRC32 | 防止固件被篡改或损坏 |
| 验证 | Magic 0xA5A5A5A5 | 防止非固件数据被误执行 |
| 加密 | XOR 位置偏移 | 防止固件被直接读出逆向 |
| 版本 | Version 字段 | 防止旧版本固件回刷（可扩展） |

### 5.3 固件生命周期

```
开发阶段:
  编写代码 → 编译 → .bin
                  ↓
PC 上位机:
  .bin → FirmwarePacker::pack() → [Header(32B) + EncryptedPayload]
                                   ↓
                              YModemSender → 串口 → YModem 帧
                                                       ↓
Bootloader:
  YModem 接收 → 验证 Header → 实时解密 → Flash 写入
                                              ↓
                                          CRC32 比对 (or 跳过)
                                              ↓
                                          JumpToApp()
                                              ↓
App 运行:
  SystemInit → VTOR 已指向 APP_BASE → main()
```

---

## 附：各文件代码统计

| 文件 | 行数 | 职责 |
|------|------|------|
| `PC_Host_Tool/src/main.cpp` | 14 | Qt 入口 |
| `PC_Host_Tool/src/MainWindow.h` | 63 | UI 声明 |
| `PC_Host_Tool/src/MainWindow.cpp` | 291 | UI 实现 |
| `PC_Host_Tool/src/SerialPort.h` | 36 | 串口封装声明 |
| `PC_Host_Tool/src/SerialPort.cpp` | 58 | 串口封装实现 |
| `PC_Host_Tool/src/FirmwarePacker.h` | 36 | 固件打包声明 |
| `PC_Host_Tool/src/FirmwarePacker.cpp` | 63 | CRC32, Header, XOR |
| `PC_Host_Tool/src/YModemSender.h` | 64 | YModem 状态机声明 |
| `PC_Host_Tool/src/YModemSender.cpp` | 283 | YModem 状态机实现 |
| `Bootloader_FW/Security/fw_header.h` | 42 | 包头结构定义 |
| `Bootloader_FW/Security/crypto.h` | 18 | 加密接口 |
| `Bootloader_FW/Security/crypto.c` | 22 | XOR 加解密 |
| `Bootloader_FW/Core/boot_main.c` | 197 | Bootloader 主逻辑 |
| **合计 (两项目)** | **~1200** | |

> 关联项目 — SmartCar_Control (智能车闭环控制): ~2465 行 C 代码，独立文档
>
> 保存时间：2026-05-28
