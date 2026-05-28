# Project 2: IAP Bootloader Toolchain — 项目描述

## 概述

**IAP Bootloader Toolchain** 是一套完整的固件远程升级解决方案，包含：
- **PC 上位机** (Qt / C++17) — 固件打包 + YModem 发送 + 串口管理
- **Bootloader 固件** (STM32F103 / C) — 双通道检测 + 包头校验 + 实时解密 + 安全跳转

> **AI 辅助开发 (Vibecoding)**：本项目上位机部分通过 AI 对话生成 (Claude)，人工审核修改后完成，展现了 AI 工具在嵌入式工具链开发中的实际应用能力。

---

## 项目结构

```
Bootloader_Toolchain/
├── PC_Host_Tool/                # Qt 上位机 (AI Vibecoding)
│   ├── src/
│   │   ├── main.cpp             # 入口
│   │   ├── MainWindow.h/cpp     # 主窗口 UI + 事件
│   │   ├── SerialPort.h/cpp     # 串口管理 (枚举/连接/读写)
│   │   ├── FirmwarePacker.h/cpp # 固件打包 (包头/CRC32/XOR加密)
│   │   └── YModemSender.h/cpp   # YModem 协议发送端
│   └── README.md                # Vibecoding 贡献表
│
├── Bootloader_FW/               # STM32 Bootloader 固件
│   ├── Core/
│   │   └── boot_main.c          # 主逻辑 (双通道/包头验证/跳转)
│   └── Security/
│       ├── fw_header.h          # 固件包头定义
│       ├── crypto.h             # XOR 加密接口
│       └── crypto.c             # XOR 加解密实现
│
└── Doc/
    ├── project_description.md   # 本文件
    └── interview_prep.md        # 面试准备
```

---

## 技术架构

### 分层设计

```
┌─────────────────────────────────────────────────────┐
│  PC_Host_Tool (Qt/C++17) — AI Vibecoding            │
│  ┌──────────┐ ┌──────────────┐ ┌──────────────────┐ │
│  │SerialPort│ │FirmwarePacker│ │ YModemSender     │ │
│  │ · 枚举   │ │ · FW_Header  │ │ · SOH/STX帧     │ │
│  │ · 连接   │ │ · CRC32校验 │ │ · CRC16-CCITT   │ │
│  │ · 读写   │ │ · XOR加密    │ │ · ACK/NAK重传   │ │
│  └──────────┘ └──────────────┘ └──────────────────┘ │
├─────────────────────── 串口/USB-TTL ─────────────────┤
│  Bootloader_FW (C/STM32F103)                        │
│  ┌──────────┐ ┌──────────────┐ ┌──────────────────┐ │
│  │双通道检测│ │ 包头验证     │ │ YModem接收      │ │
│  │USB-TTL   │ │ Magic+Version│ │ · 实时解密       │ │
│  │HC-06 BT  │ │ Size+CRC32  │ │ · 逐包写入Flash  │ │
│  └──────────┘ └──────────────┘ └──────────────────┘ │
└─────────────────────────────────────────────────────┘
```

### 固件升级流程

```
PC 上位机                            STM32 Bootloader
──────────                          ─────────────────
  1. 选择串口 → 连接                 等待 'C' 握手
  2. 选择 .bin 文件
  3. 填写版本号 + 选择加密
  4. 点击发送
  5. FirmwarePacker:
     - 添加 FW_Header (32 bytes)
     - CRC32 计算
     - XOR 加密 (可选)
  6. YModemSender:            →→    7. 收到 'C'，开始接收
     - 发送文件名包                   8. 解析 Header
     - 发送数据包 (128-byte)           验证 Magic/版本/大小
     - CRC16-CCITT 校验              9. 擦除 App 区
     - ACK/NAK 重传                   实时 XOR 解密
  8. 发送 EOT                       10. 写入 Flash
  9. 发送结束包                      11. CRC32 校验
                                   12. 跳转到 App
```

---

## 核心技术点

### 1. 固件包头 (FW_Header)

```c
typedef struct __attribute__((packed)) {
    uint32_t magic;      // 0xA5A5A5A5 — 包头标识
    uint32_t version;    // (major<<16)|(minor<<8)|patch
    uint32_t size;       // 固件负载大小 (不含包头)
    uint32_t crc32;      // 负载 CRC32 校验值
    uint8_t  encryption; // 0=None, 1=XOR
    uint8_t  reserved[11];
} FW_Header;  // 共 32 字节
```

**设计要点**：
- Magic 防止误刷非固件数据
- Version 支持版本控制（可扩展降级拒绝）
- CRC32 保证固件完整性
- Encryption 标志让 Bootloader 知道如何解密

### 2. YModem 协议

| 符号 | 值 | 含义 |
|------|-----|------|
| SOH | 0x01 | 128 字节数据包 |
| STX | 0x02 | 1024 字节数据包 |
| EOT | 0x04 | 传输结束 |
| ACK | 0x06 | 确认 |
| NAK | 0x15 | 拒绝/重传请求 |
| 'C' | 0x43 | CRC 模式握手 |

**发送流程**：
```
Receiver → 'C' → Sender (握手)
Sender → SOH+00+FF+filename+size → Receiver (文件名包)
Receiver → ACK
Sender → SOH+01+FE+data[128] → Receiver (数据包 seq=1)
Receiver → ACK
...
Sender → EOT → Receiver (结束)
Receiver → NAK → Sender (确认)
Sender → EOT → Receiver
Receiver → ACK + 'C' → Sender (准备下一文件)
Sender → SOH+00+FF+null → Receiver (无后续文件)
Receiver → ACK (结束)
```

### 3. XOR 加密 (对称)

```c
void Crypto_XOR_Scramble_WithOffset(uint8_t *data, uint32_t len,
                                    uint8_t key, uint32_t start_offset);
```

- 对称加密：加密和解密是同一操作
- 位置相关：`output[i] = input[i] ^ key ^ (offset + i)`
- 避免简单 XOR 的重复模式
- Bootloader 在 YModem 写入时实时解密

### 4. 双通道升级

```
通道 1: USB-TTL (USART3) — 有线连接，稳定高速
通道 2: HC-06 蓝牙 (USART2) — 无线连接，方便远程升级

检测策略: 轮询发送 'C'，先应答者作为升级通道
```

### 5. Flash 安全写入

```
┌─────────────────┐ 0x08000000 — Bootloader (32KB)
│ Bootloader      │
├─────────────────┤ 0x08008000 — App 区起始
│ App Firmware    │
│  (Header + Payload)
├─────────────────┤ 0x08088000 — 备份区
│ Backup          │
└─────────────────┘ 0x08100000 — Flash 结束
```

---

## AI Vibecoding 明细

### 上位机部分 (PC_Host_Tool)

| 模块 | AI 生成度 | 人工修改 |
|------|----------|---------|
| SerialPort 封装 | 80% | 添加错误信号连接 |
| FirmwarePacker (CRC32/Header) | 70% | 修正字节序、加密逻辑 |
| YModemSender 状态机 | 75% | 修复 ACK/NAK 超时处理 |
| MainWindow UI 布局 | 90% | 调整 layout 间距 |
| 整体集成调试 | — | 串口时序验证、边界测试 |

### Bootloader 部分 (Bootloader_FW)

| 模块 | 说明 |
|------|------|
| 双通道检测 | 手动设计，参考 HC-06 数据手册 |
| 包头解析/验证 | 手动设计 |
| 实时解密 | 手动实现，与上位机 XOR 对称 |
| YModem 接收 | 参考标准实现 |

---

## 开发环境

- **上位机**: Qt 5.15+ / Qt 6.x, C++17, Qt SerialPort
- **固件**: STM32CubeIDE / Keil MDK, ARM GCC
- **硬件**: STM32F103ZET6, USB-TTL (CH340G), HC-06 蓝牙模块
- **协议**: YModem (CRC-16/CCITT), UART 115200-8N1

---

## 简历亮点

1. **嵌入式工具链开发**: 设计并实现从 PC 工具到 MCU Bootloader 的完整 IAP 方案
2. **安全升级机制**: 固件包头校验 + CRC32 完整性 + XOR 加密传输
3. **AI 工具应用**: 使用 AI (Claude) 辅助开发 Qt 上位机，显著缩短开发周期
4. **实时操作系统思维**: 状态机驱动的 YModem 协议实现，超时/重试/异常处理
5. **双通道架构**: 同时支持有线和无线升级，提高现场灵活性
