# 项目二：Bootloader_Toolchain — 完整阐述

> 保存时间：2026-05-28
> 适用场景：面试自我介绍、项目介绍、简历补充说明

---

## 一、项目背景与动机

项目一 SmartCar_Control 是一辆基于 STM32F103 的智能车。比赛和调试中遇到一个实际问题：**车体底盘封闭后，插拔 ST-Link 烧录器非常麻烦**，每次改 PID 参数或修 bug 都要拆底盘。

解决方案就是 IAP（In-Application Programming）远程升级——给智能车配一个 Bootloader，通过蓝牙或串口直接刷固件，不用拆机。

由此自然衍生出两个组成部分：
1. **MCU 端 Bootloader** — 接收固件、校验、写入 Flash、跳转
2. **PC 端工具** — 把 .bin 固件打包、加密、通过 YModem 协议发送出去

项目二 = Bootloader_FW（MCU 端）+ PC_Host_Tool（PC 端）。

---

## 二、整体架构

```
┌────────────────────────────────────────────────────────────────┐
│  PC_Host_Tool (Qt 5.15+ / C++17 / 922 lines)                   │
│                                                                │
│  用户交互层:  MainWindow (UI 布局 + 事件响应)                    │
│       ↓                                                        │
│  协议层:      YModemSender (状态机: SOH/ACK/NAK/EOT)            │
│       ↓                                                        │
│  数据层:      FirmwarePacker (FW_Header + CRC32 + XOR)          │
│       ↓                                                        │
│  硬件层:      SerialPort (QSerialPort 封装, 枚举/连接/读写)      │
└─────────────────────────────────── 串口线/蓝牙 ─────────────────┘
                                    │
┌───────────────────────────────────┴────────────────────────────────┐
│  Bootloader_FW (C / STM32F103 / ~280 lines)                       │
│                                                                    │
│  入口:        boot_main.c (KEY 检测 + 双通道轮询 + 升级调度)       │
│  协议:        ymodem.c (YModem 接收: SOH/STX/CRC16/EOT)           │
│  Flash:       flash_if.c (擦除/写入/分区管理)                      │
│  安全:        crypto.c (XOR 实时解密) + fw_header.h (包头校验)     │
└────────────────────────────────────────────────────────────────────┘
```

**两者通信链路**：UART 115200-8-N-1，通过 USB-TTL（CH340G）或 HC-06 蓝牙模块连接。

---

## 三、PC_Host_Tool 逐模块详解

### 3.1 SerialPort — 串口抽象层

唯一职责：封装 QSerialPort 的细节，对外提供简洁接口。

```
对外暴露:
  enumerate()        → 扫描系统可用串口列表
  open(name, baud)   → 打开串口 (配置 8N1)
  write(data)        → 发送字节
  dataReceived 信号  → 收到数据时触发
  errorOccurred 信号  → 错误时触发
```

为什么需要这个封装层？因为 YModemSender 和 MainWindow 都不应该直接操作 QSerialPort。MainWindow 只管 UI 事件，YModemSender 只管协议状态机，SerialPort 做中间人转发数据。

### 3.2 FirmwarePacker — 固件打包

把原始 .bin 文件转成 Bootloader 能识别的格式。

**输入**：原始 .bin 文件（纯二进制，比如 100KB）
**输出**：带包头的打包固件

```
打包后的内存布局:
┌──────────────────────────────────────────────────────┐
│  0: FW_Header (32 bytes)                              │
│     - magic:      0xA5A5A5A5  (4B, 魔数防误刷)        │
│     - version:    0x00010000  (4B, v1.0.0 编码)      │
│     - size:       102400      (4B, 负载大小)          │
│     - crc32:      0xDEADBEEF  (4B, 负载校验值)        │
│     - encryption: 0x00        (1B, 0=None, 1=XOR)    │
│     - reserved:               (15B, 保留/填充)        │
├──────────────────────────────────────────────────────┤
│  32: 固件负载 (N bytes, 已 XOR 加密或明文)             │
└──────────────────────────────────────────────────────┘
```

**版本号编码**：用户输入 `v1.2.3` → 内部转成 `(1<<16)|(2<<8)|3 = 0x00010203`

**CRC32 计算时机**：在加密**之前**对原始固件计算 CRC32。这样即使加密传输，Bootloader 解密后仍能用 CRC32 验证完整性。

**XOR 加密算法**：
```c
data[i] ^= (0x5A + i)  // 位置相关，每字节都用不同密钥
```

和 Bootloader 端的解密函数完全对称。用加法而不是单纯的 XOR 做偏移，避免了每 256 字节重复的统计模式。

### 3.3 YModemSender — 协议发送状态机

项目中最复杂的模块（283 行）。难点在于：YModem 是**异步协议**——发一个包，等对方回复，再决定下一步。而且串口数据是流式的，可能断断续续到达。

**解决方式**：事件驱动状态机。

**全部状态**：

| 状态 | 含义 | 做什么 |
|------|------|--------|
| IDLE | 空闲 | — |
| WAIT_START | 等握手 | 等对方发 'C' (0x43) |
| WAIT_FILE_ACK | 等文件名确认 | 等 ACK(0x06) 或 NAK(0x15) |
| WAIT_DATA_ACK | 等数据确认 | 等 ACK 后发下一包或 EOT |
| WAIT_EOT_RESP | 等 EOT 应答 | 等 NAK/ACK/'C' |
| WAIT_NULL_ACK | 等结束包确认 | 等 ACK 后完成 |
| DONE | 完成 | 发射 finished(true) |
| ERROR | 错误 | 发射 finished(false) |

**典型一次传输的字节流**（PC → MCU 方向）：

```
PC → MCU:  (等待, 不主动发)
MCU → PC:  'C' (43)
[握手成功]
PC → MCU:  SOH 00 FF firmware.bin\0 102400\0 [pad][CRC16]  (文件名包)
MCU → PC:  ACK (06)
[循环开始]
PC → MCU:  SOH 01 FE [128 bytes data][CRC16]  (数据包 #1)
MCU → PC:  ACK
PC → MCU:  SOH 02 FD [128 bytes data][CRC16]  (数据包 #2)
MCU → PC:  ACK
... (重复 ~800 次，100KB 固件)
PC → MCU:  EOT (04)
MCU → PC:  NAK (15)
PC → MCU:  EOT (04)
MCU → PC:  ACK (06) + 'C' (43)
PC → MCU:  SOH 00 FF [128 bytes of 0x00][CRC16]  (空包, 结束)
MCU → PC:  ACK (06)
[传输完成]
```

**超时机制**：每个 wait 状态都设了 3 秒定时器。超时了重发当前包（最多 5 次）。5 次全失败则终止并报错。

**字节 vs 信号**：串口数据是流式的，YModem 是包状的。怎么对齐？状态机逐字节扫描，关键字节（ACK/NAK/'C'）触发状态迁移，其他字节忽略。

### 3.4 MainWindow — UI

纯 Qt Widgets 搭建，没有用 QML。

布局（从上到下）：
1. **串口选择行**：端口下拉框 + 波特率下拉框 + 刷新按钮 + 连接按钮
2. **文件选择行**：路径文本框 + 浏览按钮
3. **选项行**：版本号输入 + 加密方式选择
4. **传输行**：进度条 + 发送按钮 + 取消按钮
5. **日志框**：只读 QPlainTextEdit，显示时间戳日志

**信号连接拓扑**：

```
SerialPort::dataReceived ──→ YModemSender::onDataReceived
YModemSender::progress    ──→ QProgressBar::setValue
YModemSender::logMessage  ──→ MainWindow::onLog
YModemSender::finished    ──→ MainWindow::onTransferFinished
SerialPort::errorOccurred ──→ MainWindow::onSerialError
```

MainWindow 不直接调用 YModemSender 的协议方法，也不直接操作串口。它只连接信号和更新 UI。

**状态互锁**：发送时禁用端口选择和浏览按钮，防止用户中途误操作。取消按钮在传输期间激活，点一下终止传输并恢复 UI。

---

## 四、Bootloader_FW 逐模块详解

### 4.1 启动流程 (boot_main.c)

```
MCU 复位
  ↓
SystemInit + HAL_Init
  ↓
打印 "=== IAP Bootloader v2.0 ==="
  ↓
检测 KEY2 (PE1) 是否按下
 ├─ 否 → IsAppValid()? → 是 → JumpToApp()
 │                       → 否 → while(1) 停在 Bootloader
 └─ 是 → DoUpgrade() 进入升级模式
          ├─ 双通道轮询 (USB-TTL + BT)
          ├─ 找到激活通道 → YModem 接收
          ├─ 接收完成 → CRC32 验证
          ├─ 验证通过 → JumpToApp()
          └─ 验证失败 → 打印错误，停在 Bootloader
```

**为什么不用按键检测作为唯一条件？**

正常工作时用户不希望每次开机都按按键。默认行为是：检测到 App 区有有效固件就直接跳转，只有按了 KEY2 才进入升级模式。这样：
- 日常使用：上电即跑 App
- 需要升级：按住 KEY2 上电，进入升级模式

### 4.2 双通道与蓝牙详解

#### 为什么需要双通道？

智能车底盘封闭后，每次插拔 USB-TTL 线都要拆底盘螺丝。蓝牙无线升级让操作员站在车旁用手机/笔记本就能刷固件，无需物理接触。

**两路串口的角色分工**：

| 通道 | 外设 | 引脚 | 默认波特率 | 用途 |
|------|------|------|-----------|------|
| 有线 | USART3 | PB10(TX), PB11(RX) | 115200 | 首次烧录、近距离调试 |
| 无线 | USART2 | PA2(TX), PA3(RX) | 9600 | 远程升级、跑道上现场调参 |

#### 蓝牙模块 HC-06

```
┌──────────────────────────────────────┐
│          HC-06 蓝牙从机模块           │
│                                      │
│  ┌────────┐  ┌──────────────────┐    │
│  │蓝牙天线│  │  CSR BC417 芯片  │    │
│  └────────┘  │  Bluetooth 2.0   │    │
│              │  SPP 协议         │    │
│              │  透明串口桥       │    │
│              └──────────────────┘    │
│                                      │
│  VCC  GND  TXD  RXD  ──── 4 pin     │
└──────────────────────────────────────┘
```

**HC-06 是什么？**

HC-06 是蓝牙 2.0 SPP（Serial Port Profile）从机模块。核心特性：

1. **透明串口桥** — 这是最关键的概念。HC-06 内部做了什么？
   ```
   手机/电脑 ←[蓝牙无线]→ HC-06 ←[UART串口]→ STM32
   
   当你通过蓝牙给 HC-06 发一个字节 0x55:
   手机 → 蓝牙空中包 → HC-06 接收 → HC-06 从 TXD 脚发 0x55 → STM32 的 USART2_RX 收到
   
   反过来，STM32 从 USART2_TX 发 0xAA:
   STM32 → PA2(TXD) → HC-06 的 RXD 脚 → HC-06 打包 → 蓝牙空中包 → 手机收到
   ```

   对 MCU 来说，HC-06 就是一个普通的串口设备。你通过 USART2 发数据，对面手机/电脑就能收到。完全不需要在 MCU 上跑蓝牙协议栈。

2. **从机模式**：只能被连接，不能主动连接别人

3. **上电自动广播**：配对过的设备会自动重连

4. **AT 指令配置**：通过串口发送 AT 指令修改模块参数

**硬件接线**：

```
HC-06 模块                    STM32F103ZET6
───────                       ─────────────
VCC  ───────────────────────  3.3V 或 5V (看模块版本)
GND  ───────────────────────  GND
TXD  ───────────────────────  PA3  (USART2_RX)
RXD  ───────────────────────  PA2  (USART2_TX)
```

**⚠️ 重要：TX 接 RX，RX 接 TX**。HC-06 的 TXD 要接到 STM32 的接收脚。初次接线最容易犯的错误就是 TX 接 TX。

**USB-TTL 接线（对比）**：

```
CH340G USB-TTL                STM32F103ZET6
─────────────────             ─────────────
TXD  ───────────────────────  PB11 (USART3_RX)
RXD  ───────────────────────  PB10 (USART3_TX)
3.3V ───────────────────────  3.3V (给模块供电，可选)
GND  ───────────────────────  GND (必须共地!)
```

#### 蓝牙配对流程（PC 端）

```
Step 1: HC-06 上电
         → 模块 LED 快闪（未配对状态）

Step 2: 电脑打开蓝牙设置，搜索设备
         → 找到 "HC-06"（或自定义名称）

Step 3: 点击配对，输入密码 1234
         → LED 变为慢闪或常亮（已配对）

Step 4: 电脑上出现新 COM 口
         Windows: 设备管理器 → 端口(COM和LPT) → "HC-06" 显示为 COMx
         记下这个 COM 口号

Step 5: 上位机选择这个 COM 口，点击连接
         → 115200 波特率（或者 HC-06 配置的波特率）

Step 6: 按住 STM32 的 KEY2 上电
         → Bootloader 检测到 USART2 发来的 'C' 回复
         → 激活蓝牙通道 → 开始 YModem 升级
```

**配对后每次使用**：HC-06 上电后自动连接已配对过的设备，PC 上自动出现 COM 口，不需要重新配对。

#### AT 指令配置

HC-06 支持 AT 指令修改配置，需要**在未配对状态**下通过串口发送：

```
指令格式: AT+<参数>        (无回车换行)

常用指令:
AT           → OK          (测试连接)
AT+VERSION   → OKlinvorV1.8 (版本号)
AT+NAMEmybot → OKsetname   (改蓝牙名称为 "mybot")
AT+PIN8888   → OKsetpin    (改配对密码为 8888)
AT+BAUD4     → OK1200      (改波特率: 1=1200, 2=2400, 3=4800, 4=9600, 5=19200, 6=38400, 7=57600, 8=115200)
AT+BAUD8     → OK115200    (改为 115200，与有线通道一致)
```

**Bootloader 中的 AT 配置模式**（项目一 SmartCar 的 Driver/uart.h 中）：

```c
/// 蓝牙配置辅助函数（片段）
void UART_BT_ATCmd(const char *cmd)
{
    // 通过 USART2 发送 AT 指令
    while (*cmd) {
        while (!(USART2->SR & USART_SR_TXE));  // 等发送寄存器空
        USART2->DR = *cmd++;
    }
}
```

实际使用：按住 KEY1 上电进入 AT 透传模式，电脑串口助手直接发 AT 指令给 HC-06，不需要重新编译代码。

#### 双通道检测 — 完整代码分析

```c
int DoUpgrade(void)
{
    // 声明 USART 收发函数（定义在 Driver/uart.c 中）
    extern void UART3_SendByte(uint8_t ch);     // USART3: 有线 USB-TTL
    extern int  UART_RecvByte(uint8_t *ch, uint32_t tmo);  // USART3: 超时接收
    extern void UART_BT_SendByte(uint8_t ch);   // USART2: 蓝牙发送
    extern int  UART_BT_RecvByte(uint8_t *ch, uint32_t tmo); // USART2: 蓝牙接收

    // 定义通道结构：每个通道封装了发送、接收、名称
    typedef struct {
        void (*send)(uint8_t);          // 发一个字节
        int  (*recv)(uint8_t *, uint32_t); // 收一个字节 (带超时ms)
        const char *name;               // 通道名，仅用于日志
    } Chan;

    Chan chs[2] = {
        { UART3_SendByte, UART_RecvByte,    "USB-TTL"  },  // 通道0: 有线
        { UART_BT_SendByte, UART_BT_RecvByte, "HC-06 BT" }, // 通道1: 蓝牙
    };

    Chan *active = NULL;

    // === 核心检测逻辑 ===
    for (int i = 0; i < 2; i++) {
        chs[i].send('C');                    // 1. 发送 YModem 握手信号
        uint8_t dummy;
        if (chs[i].recv(&dummy, 1000) == 0) { // 2. 等待最多 1 秒回复
            active = &chs[i];                 // 3. 谁先回复谁激活
            break;
        }
    }

    if (!active) {
        UART_Printf("No firmware source detected.\n");
        return -1;
    }

    UART_Printf("Connected via %s\n", active->name);

    // === 激活的通道接管后续 YModem ===
    YModem_IO ym = { active->send, active->recv, bl_write_callback };
    uint32_t total = 0;
    write_offset = 0;
    fw_encryption = FW_ENC_NONE;

    active->send('C');                       // 再次发送 'C' 启动 YModem
    if (YModem_Receive(&ym, &total) == 0) {
        // YModem 接收完成 → 验证 CRC
        return 0;
    }
    return -1;
}
```

**代码如何实现"双通道"？**

关键在设计模式：**函数指针 + 通道结构体**。

```c
Chan chs[2] = {
    { USB_TTL_Send, USB_TTL_Recv, "USB-TTL" },
    { BT_Send,       BT_Recv,      "HC-06 BT" },
};
```

- Chan 结构体把"怎么发"、"怎么收"、"叫什么名字"打包成一个单元
- YModem 协议不关心底层是 USB 还是蓝牙——它只知道调用 `send()` 和 `recv()`
- 添加新通道（比如 WiFi 模块 ESP8266）只需要加一个 Chan 元素，YModem 代码不改

这就是**IO 层与协议层的解耦**。

**检测流程时序**：

```
     ┌─────────┐          ┌──────────┐          ┌──────────┐
     │Bootloader│          │USB-TTL   │          │HC-06 BT  │
     │          │          │(USART3)  │          │(USART2)  │
     ├─────────┤          ├──────────┤          ├──────────┤
时间 │ 发 'C' ─┼─────────→│          │          │          │
  ↓  │ 发 'C' ─┼────────────────────────────────→│          │
     │         │          │          │          │          │
     │ 等 1 秒 │          │ 等待     │          │ 蓝牙空口 │
     │         │          │          │          │ 延迟较大 │
     │←──ACK ──┼──────────│          │          │          │
     │         │   USB-TTL 先回复              │          │
     │ 激活    │          │          │          │          │
     │ USB-TTL │          │          │          │          │
     └─────────┘          └──────────┘          └──────────┘
```

**为什么一定轮询，而不是固定一路？**

- 如果只支持 USB-TTL：蓝牙没用，每次还得插线
- 如果只支持蓝牙：第一次烧录 Bootloader 时还没有配对，没法用蓝牙
- 轮询两路：第一次烧录用 USB-TTL，之后日常升级用蓝牙，**一个 Bootloader 兼容两种场景**

#### 两路 UART 波特率差异

```
有线 (USART3):  115200 baud  →  约 11.5 KB/s  →  100KB 固件 ≈ 9 秒传完
蓝牙 (USART2):   9600 baud  →  约 0.96 KB/s  →  100KB 固件 ≈ 104 秒传完
```

蓝牙之所以用 9600，是因为 HC-06 默认就是这个波特率。可以通过 AT+BAUD8 改为 115200 提升速度，但需要注意：
- 改之前先确保两边都支持
- Bootloader 的 USART2 初始化也要改为 115200
- 有些老版本 HC-06 在 115200 下不稳定

**实际使用**：如果 HC-06 配了 115200，可以在上位机的波特率下拉框中选 115200，不需要改固件。

#### 完整升级场景举例

**场景一：首次烧录（有线）**
```
1. USB-TTL 线连接电脑和 STM32
2. 打开上位机，选 COM3（CH340G），115200
3. 按住 KEY2，STM32 上电
4. 上位机点 "Send Firmware"
5. Bootloader 检测到 USART3 回复 → 选择有线通道
6. YModem 传输 → 完成 → 跳转 App
```

**场景二：日常调试（蓝牙无线）**
```
1. 笔记本蓝牙已配对 HC-06
2. 按住 KEY2，STM32 上电
3. 笔记本出现 HC-06 的 COM 口（如 COM8）
4. 打开上位机，选 COM8，9600
5. 点 "Send Firmware"
6. Bootloader 检测到 USART2 回复 → 选择蓝牙通道
7. YModem 传输（速度较慢）→ 完成 → 跳转 App
```

**场景三：自动启动（正常使用）**
```
1. STM32 上电，不按任何键
2. Bootloader 检测到 App 区有效 → 直接跳转
3. 智能车的 App 代码开始运行
4. 无升级发生，全程＜100ms
```

### 4.3 YModem 接收

PC 端 YModemSender 的镜像——发送方发什么格式，接收方就按什么格式解析。

接收端需要处理的帧类型：

| 帧 | 处理 |
|----|------|
| SOH + seq + ~seq + 128B + CRC16 | 校验 CRC → 写入 Flash → ACK |
| STX + seq + ~seq + 1024B + CRC16 | 同上（本版本只用 SOH） |
| EOT | ACK → 发 'C' 请求下一文件 |
| 空包 (SOH 00 FF + 128 \0) | ACK → 传输结束 |

### 4.4 实时解密 (bl_write 回调)

```c
static int bl_write(const uint8_t *data, uint32_t len)
{
    if (write_offset == 0)
        Flash_EraseApp();             // 首次写入前擦除

    if (fw_encryption == FW_ENC_XOR_SIMPLE
        && write_offset >= FW_HEADER_SIZE) {
        // 解密负载部分 (跳过包头)
        Crypto_XOR_Scramble_WithOffset(dec, len, XOR_KEY,
                                       write_offset - FW_HEADER_SIZE);
    }

    Flash_Write(ADDR_APP + write_offset, data, len);
    write_offset += len;
}
```

**为什么不在接收完再统一解密？**

RAM 只有 64KB。如果先收整包再解密，需要缓冲区。实时解密则边收边写，一次只处理 YModem 的一个包（128 字节），缓冲区只需要几百字节。

**为什么跳过头不解密？**

Header 的 encryption 字段记录着加密类型——如果把 Header 也 XOR 了，Bootloader 就读不到 encryption 字段，不知道该怎么解密后面的数据。

### 4.5 Flash 跳转

```c
#define APP_BASE  (ADDR_APP + FW_HEADER_SIZE)  // 0x08008020

static void JumpToApp(void)
{
    __disable_irq();
    SCB_VTOR = APP_BASE;                     // 告诉 CPU 新向量表位置
    uint32_t sp = *(uint32_t *)APP_BASE;      // 取 App 的栈顶指针
    uint32_t pc = *(uint32_t *)(APP_BASE + 4); // 取 App 的复位地址
    __set_MSP(sp);
    ((void (*)(void))pc)();                  // 跳转，不再返回
}
```

这 6 行代码是 IAP Bootloader 的本质工作，也是面试中最高频的考点。

**每步的作用**：
1. `__disable_irq()` — 跳转过程中如果有中断触发，而此时 VTOR 还没改好，CPU 会从旧向量表取中断服务地址去执行 App 的代码，栈还没切，会崩
2. `SCB_VTOR = APP_BASE` — 重映射。Cortex-M3 默认从 0x00000000 取向量，改 VTOR 后从 APP_BASE 取
3. 读 SP — App 编译时确定的栈顶地址，指向 SRAM 区域
4. 读 PC — App 的复位向量，即 `SystemInit` → `main` 的入口
5. `__set_MSP(sp)` — 把主栈指针切到 App 的栈空间
6. 函数指针跳转 — 从此 CPU 开始执行 App 代码

---

## 五、YModem 协议详解

为什么要用现成的 YModem 而不是自己写个简单协议？

| 自写协议 | YModem |
|---------|--------|
| 要自己设计帧格式 | 标准格式，文档齐全 |
| 要自己验证可靠性 | CRC16 强制校验 |
| 没有重传机制 | ACK/NAK + 超时重试 |
| 面试官可能不认 | 业界通用，加分项 |

**CRC16-CCITT**：多项式 0x1021，初始值 0x0000。每个 128 字节数据包独立校验。

**重传策略**：
```
正常：发 → ACK → 发 → ACK → ...
异常：发 → NAK → 重发 → ACK → ...
超时：发 → (3s 无响应) → 重发 → ACK → ...
```

最多重试 5 次，5 次全失败就终止。这个 5 次是 X/Y/ZModem 协议族通用默认值。

---

## 六、安全机制层次

```
传输层  YModem CRC16     每个包独立校验，抗单 bit 翻转
  ↓
固件层  CRC32            整个固件的完整性校验
  ↓
校验层  Magic 0xA5A5A5A5  拒绝非固件数据
  ↓
加密层  XOR 偏移         防串口抓包直接烧录
  ↓
应用层  Version 字段      可扩展降级拒绝
```

每层只解决一个问题，不相互依赖。

---

## 七、Vibecoding（AI 辅助开发）

上位机 PC_Host_Tool 通过 AI 对话生成，人工审核修改。

**AI 做了什么**：
- MainWindow 的 UI 布局代码（90%）
- YModemSender 的状态机骨架（75%）
- SerialPort 的基本封装（80%）

**人工修改了什么**：
- 修复了 YModem 状态机的 ACK 处理时序（AI 生成的状态机在收到 ACK 后没切换到 wait 状态）
- 修正了 CRC 计算的字节序
- 统一了 XOR 算法（AI 用了一种，Bootloader 用了另一种，两边不匹配）
- 加了超时容错处理

**为什么这值得写进简历**：
嵌入式岗位普遍认为 AI 代替不了嵌入式开发（因为要懂硬件、协议、时序）。但正确使用 AI 可以加速非核心逻辑（比如 UI 布局、协议骨架），把时间花在调试和验证上。这体现了**工程判断力**——知道什么可以交给 AI，什么必须自己把关。

---

## 八、简历价值

面试时可以说的三个层次：

**第一层（30 秒概括）**：
> "我开发了一套 IAP 固件升级工具链，包括一个 900 多行的 Qt 上位机和 STM32 Bootloader 固件。上位机实现固件打包、CRC32 校验、XOR 加密、YModem 协议发送。Bootloader 实现双通道检测、包头验证、实时解密、安全跳转。"

**第二层（技术点）**：
- 协议：YModem 状态机，CRC16-CCITT，ACK/NAK 重传
- 安全：Magic + CRC32 + XOR 三层防护
- 跳转：VTOR 重映射、中断关断顺序、SP/PC 取值
- 存储：三段式 Flash 分区（Boot/App/Backup）

**第三层（工程亮点）**：
- 双通道：USB 有线 + 蓝牙无线同时支持
- 实时解密：边收边解密，不用大缓冲区
- 对称加密解密：上位机和 Bootloader 用同一套算法
- Vibecoding：AI 辅助开发，体现工具链能力
