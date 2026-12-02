# 电机预测性维护终端（PdM Edge Node）

基于 STM32U575 + 端侧 AI 的电机轴承故障预测系统。通过振动+温度信号实时监测电机健康状态，**自适应学习每台设备的正常基线**，在故障发生前提前预警并给出维护建议，实现"不停机、不降速、提前备备件"。

## 核心特性

- **自适应基线学习**：开机 50 秒自动学习当前设备的正常振动特征，无需手动调参
- **z-score 异常检测**：用偏离倍数（而非固定阈值）判断异常，适配不同电机/转速/传感器
- **RUL 剩余寿命预测**：基于退化趋势线性回归，预测还能运行多少小时
- **分级维护建议**：关注 → 预警（备备件）→ 紧急（安排停机）→ 失效（自动停机保护）
- **端侧 AI 推理**：1D-CNN 模型在 STM32 上直接运行，Flash 仅占 5.6%

## 硬件清单

| 模块 | 型号 | 数量 |
|---|---|---|
| 主控 | NUCLEO-U575ZI-Q (STM32U575ZIT6Q) | 1 |
| 振动传感器 | ADXL345（三轴加速度计，±16g） | 1 |
| 温度传感器 | DS18B20 | 1 |
| 继电器模块 | 5V 光耦隔离 | 1 |
| 蜂鸣器 | 有源 5V | 1 |

## 接线表

| STM32 引脚 | 功能 | 连接对象 |
|---|---|---|
| PB10 | SPI2_SCK | ADXL345 SCLK |
| PC1 | SPI2_MOSI | ADXL345 SDA |
| PC2 | SPI2_MISO | ADXL345 SDO |
| PC3 | GPIO Output (CS) | ADXL345 CS |
| PA0 | GPIO Output OD | DS18B20 DQ |
| PA4 | DAC1_OUT1 | 调速信号输出（备用） |
| PA6 | TIM3_CH1 输入捕获 | 电机转速脉冲 |
| PB1 | GPIO Output | 继电器控制 |
| PC6 | GPIO Output | 蜂鸣器控制 |
| PA9/PA10 | USART1 | ST-LINK VCP 串口调试 |

## 算法流程

```
ADXL345(4kHz采样) → 分帧(1024点) → 特征提取(RMS/峭度)
                                    ↓
              ┌─────────────────────────────────────────┐
              │  自适应基线学习(前50秒) → z-score检测    │  → 健康等级 + RUL
              └─────────────────────────────────────────┘
                                    ↓
              ┌─────────────────────────────────────────┐
              │  1D-CNN 推理(z-score归一化 → 4分类)      │  → 故障类型 + 置信度
              │  Normal / IR(内圈) / Ball(滚动体) / OR(外圈) │
              └─────────────────────────────────────────┘
                                    ↓
              ┌──────────────────────────────────────┐
              │ z<2  正常                            │
              │ z 2-3  关注(MONITOR)                 │
              │ z 3-5  预警(PREPARE + 备件提醒)       │
              │ z 5-8  紧急(SCHEDULE + 备件提醒)       │
              │ z>8   失效(继电器断电 + 蜂鸣器)        │
              └──────────────────────────────────────┘
                                         ↓
                          RUL 预测(线性拟合退化趋势)
```

## 编译

使用 CLion 或 CMake + arm-none-eabi-gcc（在仓库根目录下执行）：

```powershell
mkdir build ; cd build
cmake -DCMAKE_TOOLCHAIN_FILE=../cmake/gcc-arm-none-eabi.cmake ..
make -j
```

或直接在 CLion 中打开工程，点小锤子编译。

## 烧录

```powershell
.\flash.ps1
```

## 串口输出

```powershell
.\serial_monitor.ps1 -Port COMx -Baud 115200
```

示例输出：
```
ADXL345 DEVID = 0xE5, init = OK
DS18B20 init = OK
AI model init = OK
LEARNING... RMS= 180.2 (1/200)
...
RMS=  185.3 z= 0.3 T=42.1C | H=0 RUL=9999uh --- | AI=Normal(98%)
RMS=  450.3 z= 4.2 T=50.1C | H=2 RUL= 320uh PREPARE [SPARE] | AI=IR(87%)
```

## 项目结构

```
blink_demo/
├── Core/
│   ├── Inc/          # 头文件
│   └── Src/          # 源代码
│       ├── main.c           # 主程序
│       ├── adxl345.c        # ADXL345 振动驱动
│       ├── ds18b20.c        # DS18B20 温度驱动
│       ├── features.c       # 特征提取(RMS/峭度)
│       ├── state_machine.c  # 自适应检测+RUL预测
│       ├── control.c        # DAC调速+转速测量
│       └── ai_model.c       # 1D-CNN 故障分类推理
├── Drivers/          # STM32 HAL 库
├── Middlewares/ST/AI # X-CUBE-AI 运行时库
├── X-CUBE-AI/App     # AI 模型 C 代码
├── training/         # 模型训练与导出(可复现全链路,见下方)
├── blink_demo.ioc    # CubeMX 配置
└── flash.ps1         # 烧录脚本
```

## 模型训练与复现

端侧部署的 1D-CNN 模型可完整复现,训练→导出→部署全链路见 [`training/`](training/README.md):

```
CWRU 数据 → 训练 (best_model.pt) → 导出 ONNX → X-CUBE-AI 生成 C 代码 → 板端推理
```

- 训练代码:`training/train.py`(支持 CWRU 真实数据 / 合成数据兜底验证闭环)
- 模型结构:3×Conv1d + GAP + Linear,参数量 ≈25.8K(与端侧权重 103KB 对齐)
- 导出:`training/export.py` 生成 ONNX,用 STM32Cube.AI 导入即可生成与现有 `X-CUBE-AI/` 一致的 C 代码
- 预处理:训练与端侧均采用每帧独立 z-score 归一化,保证分布一致

## 资源占用（含 AI 模型）

| 资源 | 用量 | 占比 |
|---|---|---|
| Flash (ROM) | 168.3 KB | 8.0% |
| RAM | 31.1 KB | 4.0% |

其中 AI 模型占：权重 103 KB（Flash）、激活缓冲 20.9 KB（RAM）。

## 开发工具

- STM32CubeMX 6.x（外设配置）
- X-CUBE-AI 10.2.1（AI 模型部署）
- CLion 2026（IDE）
- arm-none-eabi-gcc 13.3.1（编译器）
- OpenOCD 0.12（烧录调试）

## micro-ROS 接入（进阶）

本仓库已预置 micro-ROS 接入层，让边缘节点通过 ROS 2 与机械臂/上位机通信。

### Ubuntu 端环境准备

micro-ROS 工具链**必须在 Ubuntu 下运行**（官方不支持 Windows 原生）：

```bash
# 1. 安装 ROS 2 Humble（Ubuntu 22.04 或 24.04）
#    官方步骤: https://docs.ros.org/en/humble/Installation/Ubuntu-Install-Debians.html
sudo apt install ros-humble-desktop

# 2. 安装 micro-ROS agent + 构建工具
sudo apt install python3-pip
pip3 install micro-ros-agent

# 3. 安装 arm-none-eabi-gcc 交叉编译器
sudo apt install arm-none-eabi-gcc

# 4. 克隆 stm32-utils 生成库
cd ~
git clone https://github.com/micro-ROS/stm32_utils.git
cd stm32_utils
bash setup.sh
bash install.sh
```

### Ubuntu 生成 micro-ROS 静态库

```bash
cd ~/stm32_utils
export ROS_DISTRO=humble
bash build.sh
# 生成物: ~/stm32_utils/build/libmicroros.a
#         ~/stm32_utils/build/include/micro_ros_utilities/transport/micro_ros_transport_serial.h
```

### Windows 端：CubeMX Generate FreeRTOS

仓库已通过 `tools/enable_freertos.py` 修改 `.ioc` 注入 FreeRTOS。首次接入需要：

1. STM32CubeMX 打开 `blink_demo.ioc`
2. **Middleware → FREERTOS → FREERTOS → CMSIS_V2**（已预置，直接 Generate）
3. 检查 **Tasks and Queues**：`micro_ros_task`（1024 B 栈，Normal 优先级）
4. **Generate Code** → 自动生成 `Core/Src/freertos.c` + `Core/Inc/cmsis_os2.h` + Middlewares
5. 把 Ubuntu 生成的库拷贝到 `Middlewares/micro-ros/`（`libmicroros.a` + `include/`）

### 编译

```bash
cd Bearing-flaw-detection-and-prediction
mkdir build && cd build
cmake ..
make -j4
arm-none-eabi-objcopy -O binary blink_demo.elf blink_demo.bin
```

### ROS Topic 定义

| 方向 | 名称 | 消息类型 | 含义 |
|------|------|----------|------|
| Pub | `/bearing/prediction` | `std_msgs/UInt8` | 0=Normal 1=IR 2=Ball 3=OR |
| Pub | `/bearing/confidence` | `std_msgs/Float32` | softmax 置信度 |
| Pub | `/bearing/health_alarm` | `std_msgs/Bool` | True=需告警（触发 RUL/硬件降级） |
| Sub | `/bearing/control` | `std_msgs/UInt8` | 0=空闲 1=触发推理 2=清零计数 |

### Ubuntu 端测试

```bash
# 启动 agent（假设 STM32U575 COM3 对应 /dev/ttyUSB0）
micro-ros-agent serial --dev /dev/ttyUSB0

# 另一个终端订阅 topic
source /opt/ros/humble/setup.bash
ros2 topic echo /bearing/prediction
ros2 topic echo /bearing/health_alarm

# 手动触发推理
ros2 topic pub /bearing/control std_msgs/msg/UInt8 "{data: 1}"
```

