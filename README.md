# S32K144 BCM车身控制与UDS诊断刷写

基于JS-S32K144-0103评估板、S32 Design Studio和NXP S32 SDK的学习台架，当前版本 **2.0.1**。采用裸机协作式调度，覆盖车身控制、CAN/LIN、ISO-TP/UDS、故障持久化和A/B升级。

**已验证板内真实Flash下载/回读/确认/回退，以及EEPROM保存和软件复位重载。** 这些诊断测试通过SWD注入实际ARM服务执行；物理CAN/ISO-TP全链、LIN独立节点、真实掉电及STM32屏幕联动仍待验收。

## 功能与范围

| 模块 | 当前实现 |
|---|---|
| 车身业务 | 转向/双闪、近远光与PWM亮度、门锁脉冲、车窗目标与互锁、雨刷四种模式 |
| 调度/保护 | LPIT毫秒时基、10ms控制、跳周期统计、调度/输出故障处理及条件喂狗 |
| CAN | 经典CAN 500k、11位ID、精确接收过滤、队列、计数器/CRC8/超时及Bus-Off重初始化 |
| LIN | 9600bit/s，主调度与第二路软件模拟从节点、车窗命令和位置反馈 |
| ISO-TP | SF/FF/CF/FC，单条消息1..256字节，流控、序号、忙处理和超时 |
| UDS | 10/11/22/2E/27/19/14/31/34/36/37/3E的项目所需子功能 |
| Bootloader | 非活动槽擦写、块序号/重复块、完整CRC与向量检查、双份元数据、试启动确认和回退 |
| NVM | 实物64RP按24C64双字节寻址验证；默认参数、8类DTC及冻结帧双记录提交/回读 |
| 电脑工具 | python-can控制、诊断、分段传输和按槽选择升级包；CAN DBC |
| STM32接口 | 可移植协议模块和HAL接入示例，已有屏幕工程尚待集成 |

锁窗雨刷是逻辑输出，车窗位置来自本机另一LIN端口的软件模拟；门锁状态为脉冲后的估计。没有真实防夹/电流/雨刷停车位传感器，也没有集成AUTOSAR栈、固件数字签名或量产认证。

## 代码结构

```text
Sources/main.c       系统入口、10ms调度、Boot/APP分支与确认
include/bcm.h        请求、输出、故障与运行状态结构
src/bcm.c            与寄存器分离的车身规则、超时与记录编码
src/platform_*.c     板卡、CAN、LIN、Flash和EEPROM适配
src/isotp.c          诊断分段/重组/流控
src/diagnostic.c     UDS服务与状态/权限检查
src/boot_manager.c   双槽、元数据和回退策略
host/bcm_tool.py     电脑控制与诊断/刷写工具
network/bcm.dbc      项目业务CAN信号
examples/stm32/     STM32协议模块与接入示例
tests/               核心、存储切点、边界、假SDK与上位机测试
tools/               构建、打包、IDE配置及验证
```

初始工程复用了[ThermoGuard工程](https://github.com/rain52-lei/-UDS-ECU)的SDK、启动文件、生成配置，以及ADC、时基、串口、看门狗和ISO-TP模块；BCM业务、网关、诊断与升级在此基础上适配。按实现依赖阅读，可从`bcm.h → bcm.c → platform_board.c/main.c → platform_can.c → isotp.c/diagnostic.c → platform_nvm.c → boot_manager.c/platform_flash.c`推进。

## 关键板卡资源

| 用途 | 当前映射 |
|---|---|
| CAN0 | PTE4 RX / PTE5 TX，500k |
| USB串口 | PTC6 RX / PTC7 TX，LPUART1，115200 |
| LIN主/模拟从 | LPUART2 PTD6/7；LPUART0 PTB0/1 |
| 四路低有效LED | PTD15、PTD16、PTD0、PTD1，FTM0 |
| 五个按键 | PTC12、PTC13、PTB2、PTB3、PTC14 |
| 模拟亮度输入 | PTA6 / ADC0_SE2，板载电位器 |
| EEPROM | PTA2 SDA / PTA3 SCL，I2C地址0x50；当前双字节内部地址 |

外设拨码开关决定板内连接；LIN收发器还需相应供电。电机/门锁GPIO是控制逻辑，负载需要外部驱动。24C02板型可把`BCM_EEPROM_ADDRESS_BYTES`配置为1，当前实物配置为2；仍只用前256字节存两个记录。

## 构建与电脑检查

进入本目录后执行。默认编译器沿用本机S32DS GCC6.3和MinGW路径；换环境时可设置：

```powershell
# 示例路径，替换为本机已有安装位置；Python需要3.9或更新版本
$env:BCM_PYTHON = 'G:\tools\Python39\python.exe'
$env:S32K_GCC = 'G:\S32D\S32DS\build_tools\gcc_v6.3\gcc-6.3-arm32-eabi\bin\arm-none-eabi-gcc.exe'
$env:HOST_GCC = 'G:\S32D\S32DS\build_tools\msys32\mingw32\bin\gcc.exe'

.\tools\build.ps1 -Variant all
.\tools\test.ps1
# 包含ARM构建、打包、C/Python测试和产物检查
.\tools\verify.ps1
```

电脑工具需要`host/requirements.txt`中的python-can。可运行`.\tools\setup-host.ps1`，其虚拟环境和下载缓存放在本目录的`build/`内；工程位于G盘时这些文件也留在G盘。构建不会自动安装编译器。

| 输出 | 用途 |
|---|---|
| `build/release/bcm_factory.hex` | 首装：Boot + APP A + 初始元数据 |
| `build/release/initial_flash.jlink` | 首装J-Link脚本，全片擦除后使用noreset写入并回读 |
| `build/release/manifest.json`及两个APP BIN | 后续升级，电脑工具按非活动槽选择BIN |
| `build/boot/bcm_boot.elf` | Boot符号 |
| `build/app_a/bcm_app_a.elf`、`build/app_b/bcm_app_b.elf` | 对应槽的APP符号 |

首次烧录会擦除已有固件，先保留需要的备份。按脚本要求在`build/release`目录执行；没有把单独APP当作完整首装文件。

S32DS导入本目录后，用下列命令生成调试配置：

```powershell
& $env:BCM_PYTHON -B .\tools\configure_ide.py
```

三个J-Link配置只加载对应ELF符号，默认不重新烧录。先通过首装/升级安排正确镜像，再选对应Boot、APP A或APP B调试。生成的调试配置与本机缓存不提交。

## 应用消息与诊断入口

业务请求ID：0x100车况、0x110灯光、0x120锁窗、0x130雨刷。业务帧8字节：前6字节数据，字节6计数器，字节7 CRC-8/SAE-J1850。状态ID为0x200/210/220，心跳0x300；信号布局见[bcm.dbc](network/bcm.dbc)。坏帧不刷新接收时间；每个通道独立检查计数与500ms超时。

诊断请求0x7E0、响应0x7E8，采用ISO-TP，不使用上述业务CRC。常用负载：`22 F1 80`版本、`22 F1 90`演示VIN、`22 F1 A0`车身状态、`22 F1 A1`默认参数。参数写入先返回78，EEPROM提交/回读成功后才返回6E。27是教学seed/key，校验清单不等同数字签名。

```powershell
# 以下是PCAN接口命令示例，具体驱动/通道须与适配器匹配
& $env:BCM_PYTHON -B host/bcm_tool.py --interface pcan --channel PCAN_USBBUS1 smoke
& $env:BCM_PYTHON -B host/bcm_tool.py --interface pcan --channel PCAN_USBBUS1 body --turn 1 --seconds 10
& $env:BCM_PYTHON -B host/bcm_tool.py --interface pcan --channel PCAN_USBBUS1 flash build/release/manifest.json
```

## A/B与启动选择

Boot预留64KB；A从0x10000开始，B从0x44000开始，每槽208KB；元数据占0x78000/0x79000两个4KB扇区。同一APP源码分别链接到A/B，BIN需要匹配目标槽。

`编程会话/解锁 → 31擦除非活动槽 → 34登记 → 多次36 → 37收齐 → 31校验 → pending → 试启动 → 健康确认 → active`。

每扇区4KB，逐扇区擦除；每个36最多128字节有效固件，底层按8字节编程对齐。tried在跳转前持久化，未确认重启会回旧槽。APP至少运行500ms、完成30次控制任务、无调度/输出/NVM故障、有效记录已加载且没有待保存数据才确认；1500ms仍未满足就复位。关键Flash命令在RAM中执行，擦写期间暂停相应中断，不承诺升级时继续运行车身业务。

## 版本2.0.1的验证与待办

| 检查 | 已记录结果 |
|---|---|
| ARM与电脑回归 | 三个镜像构建，核心63269次断言、两种EEPROM各131个切点、41项边界、52项假SDK CAN平台和9个Python测试方法通过 |
| 板内Flash | 43156字节、338块，真实擦写/回读、活动槽保持、坏CRC拒绝、未确认回退及健康确认通过 |
| NVM与健康 | 保存40%亮度、最终6E、软件复位仍为40%，再恢复70%；RAM注入NVM不可用时拒绝确认并回退 |
| 待验收 | 物理CAN/ISO-TP/UDS与实际Bus-Off、LIN独立节点、Flash/EEPROM真实断电、STM32既有屏幕接入 |

板内诊断请求由SWD注入，不覆盖真实CAN运输；重复试启动使用已有校验镜像，故障是RAM注入，不能计作拔芯片或物理断电测试。断言数量包含随机循环。镜像绑定摘要见[hardware_evidence.json](Documentation/hardware_evidence.json)，原始本机日志不随源码发布。

当前版本修正了EEPROM内部地址字节数、Flash无回调哨兵、试启动过早确认、编程过程状态检查、CAN错误处理及上位机应答/超时等问题。

自有源码和说明使用UTF-8；保留SDK原版权/许可声明。源码发布排除个人学习笔记、原始对话/需求、本机日志、缓存、虚拟环境、调试生成文件和编译产物。
