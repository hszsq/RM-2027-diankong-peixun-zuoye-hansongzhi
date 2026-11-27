# 电控组第四次培训作业

* **韩松志**
* ***20263003390***

用 TIM2_CH1（PA0）输出 50Hz PWM 驱动 SG90 舵机，按 0°→45°→90°→135°→180° 序列转动，
每点停 1 秒，OLED 与串口同步显示「目标角度 / CCR / 脉宽」。

## 串口输出

![串口输出](docs/serial.png)

```
ANGLE=0,CCR=500,PULSE=500us
ANGLE=45,CCR=1000,PULSE=1000us
ANGLE=90,CCR=1500,PULSE=1500us
ANGLE=135,CCR=2000,PULSE=2000us
ANGLE=180,CCR=2500,PULSE=2500us
```

## 参数

```
PSC = 71       72MHz / (71+1) = 1MHz   → 1 计数 = 1us
ARR = 19999    (19999+1) × 1us = 20ms  → 50Hz
CCR = 500 + angle × 2000 / 180         → 0°/90°/180° = 500/1500/2500
```

| 角度 | 0° | 45° | 90° | 135° | 180° |
|---|---|---|---|---|---|
| 脉宽 | 0.5ms | 1.0ms | 1.5ms | 2.0ms | 2.5ms |
| CCR | 500 | 1000 | 1500 | 2000 | 2500 |

## 关键代码

**定时器与 PWM**

```c
htim2.Instance               = TIM2;
htim2.Init.Prescaler         = 71U;      /* 72MHz/72 = 1MHz，1 计数 = 1us */
htim2.Init.CounterMode       = TIM_COUNTERMODE_UP;
htim2.Init.Period            = 19999U;   /* 20000us = 20ms = 50Hz */
htim2.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
HAL_TIM_PWM_Init(&htim2);

sOC.OCMode     = TIM_OCMODE_PWM1;
sOC.Pulse      = 1500U;                  /* 初始 90° */
sOC.OCPolarity = TIM_OCPOLARITY_HIGH;
sOC.OCFastMode = TIM_OCFAST_DISABLE;
HAL_TIM_PWM_ConfigChannel(&htim2, &sOC, TIM_CHANNEL_1);

HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_1);

/* PA0 复用推挽输出 */
GPIO_InitStruct.Pin   = GPIO_PIN_0;
GPIO_InitStruct.Mode  = GPIO_MODE_AF_PP;
GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
```

**角度 → CCR**

```c
static void Servo_SetAngle(uint8_t angle)
{
  uint32_t pulse;

  if (angle > 180U) { angle = 180U; }

  pulse = 500U + (uint32_t)angle * 2000U / 180U;   /* 0°->500, 90°->1500, 180°->2500 */

  __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, pulse);
}
```

**角度序列（每点停 1 秒）**

```c
static const uint8_t k_seq[5] = {0U, 45U, 90U, 135U, 180U};

if ((HAL_GetTick() - s_last) >= 1000U)
{
  s_last = HAL_GetTick();

  s_seq_idx = (uint8_t)((s_seq_idx + 1U) % 5U);
  Servo_SetAngle(k_seq[s_seq_idx]);

  UI_Refresh();        /* OLED 四行 */
  UART_PrintStatus();  /* 串口打印 */
}
```

**OLED 四行 + 串口打印**

```c
static void UI_Refresh(void)
{
  char line[24];
  uint32_t pulse = 500U + (uint32_t)s_angle * 2000U / 180U;

  snprintf(line, sizeof(line), "ANGLE: %u", (unsigned)s_angle);   OLED_ShowString(0U, 0U, line);
  snprintf(line, sizeof(line), "CCR: %u",   (unsigned)pulse);     OLED_ShowString(0U, 2U, line);
  snprintf(line, sizeof(line), "PULSE: %uus", (unsigned)pulse);   OLED_ShowString(0U, 4U, line);
  snprintf(line, sizeof(line), "TIM2: 50Hz");                     OLED_ShowString(0U, 6U, line);
}

static void UART_PrintStatus(void)
{
  uint32_t pulse = 500U + (uint32_t)s_angle * 2000U / 180U;
  int n = snprintf(s_tx, sizeof(s_tx), "ANGLE=%u,CCR=%u,PULSE=%uus\r\n",
                   (unsigned)s_angle, (unsigned)pulse, (unsigned)pulse);
  if (n > 0) { HAL_UART_Transmit(&huart1, (uint8_t *)s_tx, (uint16_t)n, 100U); }
}
```

**进阶 A：按键 ±15°**

```c
if (g_evt_plus != 0U)                                  /* PA11：+15° */
{
  g_evt_plus = 0U;
  Servo_SetAngle((s_angle <= 165U) ? (uint8_t)(s_angle + 15U) : 180U);
  UI_Refresh(); UART_PrintStatus();
}
if (g_evt_minus != 0U)                                 /* PA12：-15° */
{
  g_evt_minus = 0U;
  Servo_SetAngle((s_angle >= 15U) ? (uint8_t)(s_angle - 15U) : 0U);
  UI_Refresh(); UART_PrintStatus();
}
```

## 接线

| 器件 | 接到 |
|---|---|
| 舵机 橙线（信号） | **PA0**（TIM2_CH1） |
| 舵机 红线（VCC） | 独立 5V 电源 **+** |
| 舵机 棕线（GND） | 独立 5V 电源 **−**，并与**板子 GND 相连** |
| OLED VCC / GND | 3.3V / GND |
| OLED SCL / SDA | **PB8 / PB9**（软件 I²C） |
| CH340 TX / RX | **PA10 / PA9** |
| 按键1 / 按键2 | **PA11 / PA12** → GND（进阶 A） |

## 说明

- 舵机必须用**独立 5V 电源**（堵转电流可达 1A），且与板子**共地**，不能从板子 5V 取电。
- 进阶 A 用**外部中断 + 20ms 消抖**，比轮询可靠（由硬件触发，不会漏按）。
- TIM2 初始化写在 `main.c` 的 USER CODE 区（`.ioc` 里 PWM 关键字未被 CubeMX 解析，没生成 `tim.c`）。
