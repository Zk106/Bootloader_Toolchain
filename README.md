# Bootloader Toolchain — STM32 IAP 远程固件升级方案

## 项目概述

一套完整的 STM32 IAP (In-Application Programming) 固件升级工具链，包含 PC 端 Qt 上位机 + MCU 端 Bootloader 固件。

### 两项目关系

```
┌──────────────────────────────────────────────────────────────────┐
│ SmartCar_Control (智能车控制)    Bootloader_Toolchain (升级工具链) │
│                                  ← 为其提供远程升级能力          │
│ ┌─────────────────────────────┐  ┌─────────────────────────┐    │
│ │ 三轮 PID 控制              │  │ PC_Host_Tool (Qt 上位机) │    │
│ │ 串级方向环                 │  │ · 固件打包+加密+CRC32    │    │
│ │ 蓝牙遥控                   │  │ · YModem 协议发送        │    │
│ │ ≈ 2465 行 C 代码           │  │ ≈ 906 行 C++17 代码      │    │
│ └─────────────────────────────┘  └─────────────────────────┘    │
│                                    ↓ 串口/USB-TTL/HC-06         │
│                                   ┌─────────────────────────┐    │
│                                   │ Bootloader_FW (STM32)   │    │
│                                   │ · 双通道升级            │    │
│                                   │ · 包头校验+XOR解密      │    │
│                                   │ · YModem 接收+Flash写入 │    │
│                                   └─────────────────────────┘    │
└──────────────────────────────────────────────────────────────────┘
```

## 技术栈

| 层级 | 技术 | 代码量 |
|------|------|--------|
| PC 上位机 | Qt 5.15+ / C++17 / QSerialPort | ~906 行 |
| MCU Bootloader | C / STM32F103 / Register-level | ~200 行 |
| 通信协议 | YModem (CRC-16/CCITT) / UART 115200-8N1 | — |
| 安全 | FW_Header Magic + CRC32 + XOR 位置偏移加密 | — |
| AI 辅助 | Claude Vibecoding (上位机 UI + 协议骨架) | — |

## 文件结构

```
Bootloader_Toolchain/
├── PC_Host_Tool/              # Qt 上位机 (AI Vibecoding)
│   ├── FirmwareUploader.pro   # Qt 项目文件
│   ├── src/                   # 源码 (906 lines)
│   ├── resources/             # 资源文件
│   └── README.md              # 上位机文档 (含 Vibecoding 贡献表)
├── Bootloader_FW/             # Bootloader 固件
│   ├── Core/boot_main.c       # 主逻辑
│   └── Security/              # 包头定义 + XOR 加密
└── Doc/
    ├── project_description.md # 项目详细描述
    └── interview_prep.md      # 面试准备文档
```

## 快速构建

**上位机**:
```bash
cd PC_Host_Tool
qmake FirmwareUploader.pro
make          # or: nmake / mingw32-make
```

**Bootloader 固件**: 使用 STM32CubeIDE 或 Keil MDK 导入 Bootloader_FW 目录编译。

## 简历亮点

- 完整 IAP 工具链开发 (上位机 + Bootloader + 通信协议)
- 固件安全：包头校验 + CRC32 + XOR 加密
- AI 工具熟练应用 (Claude/LLM 辅助生成 Qt UI 和协议骨架)
- 双通道升级 (USB 有线 + HC-06 蓝牙无线)
