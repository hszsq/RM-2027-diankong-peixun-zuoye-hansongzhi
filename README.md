# 电控组第四次培训作业

* **韩松志**
* ***20263003390***

> 用 TIM2_CH1（PA0）输出 50Hz PWM 驱动 SG90 舵机，按 0°→45°→90°→135°→180° 序列转动，
> 每点停 1 秒，OLED 与串口同步显示「目标角度 / CCR / 脉宽」。

## 一、参数推导（PSC 与 ARR 为什么这样取）

### 1.1 已知条件

| 项 | 值 |
|---|---|
| 系统时钟 SYSCLK | 72 MHz |
| TIM2 挂在 APB1 上 | APB1 = 36 MHz，但**分频系数 ≠ 1 时定时器时钟自动 ×2** → TIM2 实际拿到 **72 MHz** |
| 舵机要求 | PWM 频率固定 **50 Hz**（周期 20 ms） |

### 1.2 先定 PSC：让"1 个计数 = 1 微秒"

```
计数频率 = 定时器时钟 / (PSC + 1)
取 PSC = 71  →  72 MHz / 72 = 1 MHz
即：计数器每 1 µs 加 1
```

**为什么取 71**：舵机是用"脉宽（µs）"表示角度的（0.5~2.5 ms）。
让 1 个计数正好等于 1 µs，CCR 的值就**直接等于脉宽微秒数**，换算最简单、也不引入舍入误差。

### 1.3 再定 ARR：让周期等于 20 ms

```
周期 = (ARR + 1) × 计数周期
20 ms = (ARR + 1) × 1 µs
ARR + 1 = 20000
ARR = 19999
```

**为什么是 19999 而不是 20000**：计数器从 **0** 数到 **ARR**，共 `ARR+1` 个计数。
要 20000 个 1 µs 计数才是 20 ms，所以 ARR = 19999。

### 1.4 校验

```
PWM 频率 = 72 MHz / ((71 + 1) × (19999 + 1)) = 72 000 000 / 1 440 000 = 50 Hz ✅
```

### 1.5 角度 → CCR 的换算

| 角度 | 脉宽 | CCR（1 计数 = 1 µs） |
|---|---|---|
| 0° | 0.5 ms | 500 |
| 45° | 1.0 ms | 1000 |
| 90° | 1.5 ms | 1500 |
| 135° | 2.0 ms | 2000 |
| 180° | 2.5 ms | 2500 |

```c
CCR = 500 + angle × 2000 / 180
```

> **限位保护**：真实 SG90 行程比标称窄，打满会顶限位、堵转发热。
> 实际下发时把两端各收 5°，用 **550 ~ 2450** 更安全（代码里保留了 500~2500 的公式）。

## 二、功能实现

### 2.1 定时器与 PWM

```c
htim2.Init.Prescaler         = 71U;      /* 1 MHz，1 计数 = 1 us */
htim2.Init.Period            = 19999U;   /* 20000 us = 20 ms = 50 Hz */
htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;

HAL_TIM_PWM_ConfigChannel(&htim2, &sOC, TIM_CHANNEL_1);   /* PWM1，初始 1500 */
HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_1);
```

PA0 配成**复用推挽输出**（TIM2_CH1 默认映射，无需重映射）：

```c
GPIO_InitStruct.Pin   = GPIO_PIN_0;
GPIO_InitStruct.Mode  = GPIO_MODE_AF_PP;
GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
```

### 2.2 角度设置

```c
static void Servo_SetAngle(uint8_t angle)
{
  uint32_t pulse;
  if (angle > 180U) { angle = 180U; }
  pulse = 500U + (uint32_t)angle * 2000U / 180U;      /* 500~2500 us */
  __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, pulse);
}
```

> 改完 CCR 要等**下一个更新事件**才生效（影子寄存器），现象上最多 20 ms 延迟，属正常。

### 2.3 角度序列（必做）

```c
static const uint8_t k_seq[5] = {0U, 45U, 90U, 135U, 180U};

if ((HAL_GetTick() - s_last) >= 1000U)      /* 每点停 1 秒 */
{
  s_last = HAL_GetTick();
  s_seq_idx = (uint8_t)((s_seq_idx + 1U) % 5U);
  Servo_SetAngle(k_seq[s_seq_idx]);
  UI_Refresh();
  UART_PrintStatus();
}
```

用时间戳而不是 `HAL_Delay(1000)`：`HAL_Delay` 会卡住主循环，按键和串口就响应不了。

### 2.4 OLED 显示（四行）

```
ANGLE: 90
CCR: 1500
PULSE: 1500us
TIM2: 50Hz
```

软件 I²C：**SCL = PB8、SDA = PB9**（第三次作业是 PB6/PB7，这次 PA0 让给舵机后改到 PB8/PB9）。

### 2.5 串口输出（PA9/PA10，115200）

```
ANGLE=90,CCR=1500,PULSE=1500us
```

### 2.6 进阶 A：按键 +15° / -15°（选做）

- 用 **PA11 / PA12 外部中断**（下降沿 + 内部上拉）。
  比文档建议的"PA1/PA2 轮询"更可靠：轮询靠主循环不停查，中断由硬件触发、不会漏
- 消抖：回调里做 20 ms 时间窗过滤
- 角度变化后立刻调用 `Servo_SetAngle`，不等按键松开
- 限幅 0°~180°

## 三、接线

| 器件 | 接到 | 说明 |
|---|---|---|
| 舵机 橙线（信号） | **PA0** | TIM2_CH1，50 Hz PWM |
| 舵机 红线（VCC） | **独立 5V 电源 +** | **不能接板子 5V**（堵转电流可达 1 A） |
| 舵机 棕线（GND） | **独立 5V 电源 −** | |
| 独立电源 − | **板子 GND** | **必须共地**，否则 PWM 没有参考电平 |
| OLED VCC / GND | 3.3V / GND | |
| OLED SCL / SDA | **PB8 / PB9** | 软件 I²C |
| CH340 TX / RX | **PA10 / PA9** | 交叉接、共地 |
| 按键1（+15°） | **PA11** → GND | 进阶 A |
| 按键2（-15°） | **PA12** → GND | 进阶 A |
| ST-Link | SWD 4 针 | 烧录 + 给板子供电 |

## 四、串口输出示例

```
ANGLE=0,CCR=500,PULSE=500us
ANGLE=45,CCR=1000,PULSE=1000us
ANGLE=90,CCR=1500,PULSE=1500us
ANGLE=135,CCR=2000,PULSE=2000us
ANGLE=180,CCR=2500,PULSE=2500us
```

截图见 `docs/serial.png`（提交前把串口助手截图放进 docs 目录）。

## 五、目录结构

```
hw4/
├── Core/
│   ├── Src/main.c         TIM2 PWM + 角度序列 + OLED + 串口 + 按键
│   ├── Src/oled.c         OLED 软件 I²C 驱动
│   ├── Src/gpio.c         GPIO（PB8/PB9/PA11/PA12）
│   ├── Src/usart.c        USART1 115200
│   └── Inc/
├── Drivers/               ST 官方 HAL（含 hal_tim.c）
├── cmake/                 CMake 工具链
├── CMakeLists.txt
├── led-0.ioc              CubeMX 工程配置
├── docs/                  串口截图
└── .gitignore
```

## 六、几点说明（如实交代）

1. **TIM2 初始化是手写的**，不是 CubeMX 自动生成。
   原因：`.ioc` 里带空格的关键字（`Channel-PWM Generation1 CH1`）没被 CubeMX 正确解析，
   生成时没有产出 `tim.c`，所以改为在 `main.c` 的 USER CODE 区手写 `TIM2_PWM_Init()`，
   并手动把 PA0 配成 `GPIO_MODE_AF_PP`。
   **再次生成代码时要注意**：`stm32f1xx_hal_conf.h` 里 `HAL_TIM_MODULE_ENABLED` 必须是打开的，
   `cmake/stm32cubemx/CMakeLists.txt` 里要有 `hal_tim.c` / `hal_tim_ex.c`。

2. **舵机限位**：公式是 500~2500 µs（名义 0°~180°）。实测若听到"咔咔"顶限位声，
   把两端各收 5°（改 550~2450）。

3. **电源**：舵机必须独立供电，且与板子共地；第一次测试建议先用电池盒，确认能动再长时间跑。

## 七、思考题（文档第 9 课留的问题）

**Q：示例代码用 `HAL_Delay(1000)` 跑序列，如果同时还要响应按键、收串口，会有什么问题？**

`HAL_Delay` 是忙等，主循环被占住的 1 秒里，按键中断虽仍能触发，但**处理要排队等主循环空闲**；
串口收到的数据也只能先堆在缓冲里，久了就可能丢包、响应迟钝。

本工程用 `HAL_GetTick()` 时间戳做非阻塞计时：主循环每轮只花几微秒判断"到没到 1 秒"，
其余时间都能响应按键和串口 —— 这正是第三次作业讲过、这次继续沿用的做法。
