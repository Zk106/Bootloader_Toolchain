# Firmware Uploader — STM32 IAP 上位机工具

**AI 辅助开发（Vibecoding）**：本工具通过 AI 对话生成（Claude/ChatGPT），人工审核修改后完成。

## 功能

- 串口自动扫描与连接（支持 USB-TTL / HC-06 蓝牙）
- 固件文件选择（.bin），自动添加包头（版本/加密/CRC32）
- YModem 协议发送，实时进度条
- 固件信息显示（版本号、大小、校验值）
- 操作日志输出

## 依赖

- Qt 5.15+ / Qt 6.x
- Qt SerialPort 模块
- CMake 3.16+ 或 Qt Creator

## 构建

```bash
# 方法1：Qt Creator
# 打开 FirmwareUploader.pro → 构建运行

# 方法2：CMake
mkdir build && cd build
cmake .. -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build .
```

## 操作流程

```
1. 选择串口 → 点击连接
2. 选择 .bin 固件文件
3. 填写版本号（可选，默认 v1.0.0）
4. 选择加密方式（None / XOR）
5. 点击「发送固件」
6. 观察进度条和日志输出
7. 传输完成 → 设备自动重启运行新固件
```

## 文件结构

```
PC_Host_Tool/
├── FirmwareUploader.pro     # Qt 项目文件
├── src/
│   ├── main.cpp             # 入口
│   ├── MainWindow.h/cpp     # 主窗口（UI 布局+事件）
│   ├── FirmwarePacker.h/cpp # 固件打包（添加包头+加密+CRC32）
│   ├── YModemSender.h/cpp   # YModem 协议发送端
│   └── SerialPort.h/cpp     # 串口管理
```

## Vibecoding 说明

| 模块 | AI 生成 | 人工修改 |
|------|---------|---------|
| UI 布局 | 90%（布局+控件） | 调整间距、颜色 |
| YModem 协议 | 80%（帧格式+校验） | 修复超时逻辑 |
| 串口管理 | 70%（枚举+读写） | 添加错误处理 |
| 固件打包 | 60%（包头格式） | 补充分区适配 |
