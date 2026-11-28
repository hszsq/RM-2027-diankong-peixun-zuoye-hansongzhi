/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "oled.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
/* ================= 舵机相关 ================= */
TIM_HandleTypeDef htim2;

static uint8_t  s_angle   = 0U;      /* 当前目标角度 0~180 */
static uint8_t  s_seq_idx = 0U;      /* 序列序号：0,45,90,135,180 */
static uint32_t s_last    = 0U;      /* 上次切换时间 */

/* 角度序列（必做要求：0° 45° 90° 135° 180°，每点停 1 秒） */
static const uint8_t k_seq[5] = {0U, 45U, 90U, 135U, 180U};

/* 按键事件 */
static volatile uint8_t g_evt_plus = 0U, g_evt_minus = 0U;
static uint32_t s_t_plus = 0U, s_t_minus = 0U;

/* 串口发送缓冲 */
static char s_tx[96];

/* ================= 函数声明 ================= */
static void TIM2_PWM_Init(void);
static void Servo_SetAngle(uint8_t angle);
static void UI_Refresh(void);
static void UART_PrintStatus(void);

/* ================= 串口上报 & 文本指令 ================= */
static uint8_t  s_rx_byte = 0U;
static char     s_cmd[24];
static uint8_t  s_cmd_len = 0U;
static uint32_t s_csv_last = 0U;
static volatile uint8_t s_run = 1U;          /* 1=序列运行 0=暂停 */

static char     s_cmd_pending[24];           /* 中断里存下的一行命令 */
static volatile uint8_t g_cmd_ready = 0U;    /* 1=有命令待主循环处理 */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* ---------- TIM2_CH1 (PA0) 输出 50Hz PWM ---------- */
static void TIM2_PWM_Init(void)
{
  TIM_ClockConfigTypeDef  sClock  = {0};
  TIM_MasterConfigTypeDef sMaster = {0};
  TIM_OC_InitTypeDef      sOC     = {0};
  GPIO_InitTypeDef        g       = {0};

  __HAL_RCC_TIM2_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /* PA0 复用推挽输出（TIM2_CH1 默认映射，无需重映射） */
  g.Pin   = GPIO_PIN_0;
  g.Mode  = GPIO_MODE_AF_PP;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &g);

  htim2.Instance               = TIM2;
  htim2.Init.Prescaler         = 71U;        /* 72MHz/72 = 1MHz -> 1us 一个计数 */
  htim2.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim2.Init.Period            = 19999U;     /* 20000us = 20ms = 50Hz */
  htim2.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
  if (HAL_TIM_PWM_Init(&htim2) != HAL_OK) { Error_Handler(); }

  sClock.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClock) != HAL_OK) { Error_Handler(); }

  sMaster.MasterOutputTrigger = TIM_TRGO_RESET;
  sMaster.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMaster) != HAL_OK) { Error_Handler(); }

  sOC.OCMode     = TIM_OCMODE_PWM1;
  sOC.Pulse      = 1500U;                    /* 初始 1.5ms = 90° */
  sOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sOC, TIM_CHANNEL_1) != HAL_OK) { Error_Handler(); }

}

/* ---------- 角度 → 脉宽(us) → CCR ---------- */
static void Servo_SetAngle(uint8_t angle)
{
  uint32_t pulse;

  if (angle > 180U) { angle = 180U; }
  s_angle = angle;

  /* 0° -> 500us, 90° -> 1500us, 180° -> 2500us */
  pulse = 500U + (uint32_t)angle * 2000U / 180U;

  __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, pulse);
}

/* ---------- OLED 四行：目标角度 / CCR / 脉宽 ---------- */
static void UI_Refresh(void)
{
  char line[24];
  uint32_t pulse = 500U + (uint32_t)s_angle * 2000U / 180U;

  (void)snprintf(line, sizeof(line), "ANGLE: %u", (unsigned)s_angle);
  OLED_ShowString(0U, 0U, line);

  (void)snprintf(line, sizeof(line), "CCR: %u", (unsigned)pulse);
  OLED_ShowString(0U, 2U, line);

  (void)snprintf(line, sizeof(line), "PULSE: %uus", (unsigned)pulse);
  OLED_ShowString(0U, 4U, line);

  (void)snprintf(line, sizeof(line), "TIM2: 50Hz");
  OLED_ShowString(0U, 6U, line);
}

/* ---------- 串口打印同样的内容 ---------- */
static void UART_PrintStatus(void)
{
  uint32_t pulse = 500U + (uint32_t)s_angle * 2000U / 180U;
  int n = snprintf(s_tx, sizeof(s_tx), "ANGLE=%u,CCR=%u,PULSE=%uus\r\n",
                   (unsigned)s_angle, (unsigned)pulse, (unsigned)pulse);
  if (n > 0) { (void)HAL_UART_Transmit(&huart1, (uint8_t *)s_tx, (uint16_t)n, 100U); }
}

/* ---------- 给上位机（LinkScope）画图用：纯数字 CSV ---------- */
static void UART_SendCSV(void)
{
  char buf[32];
  uint32_t pulse = 500U + (uint32_t)s_angle * 2000U / 180U;
  int n = snprintf(buf, sizeof(buf), "%u,%u\r\n", (unsigned)s_angle, (unsigned)pulse);
  if (n > 0) { (void)HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)n, 50U); }
}

/* ---------- 文本指令处理 ----------
 *   A90     转到 90 度
 *   +15     加 15 度
 *   -15     减 15 度
 *   S       开始序列
 *   P       暂停序列
 *   C       立即回报一次状态
 */
static void Cmd_Handle(const char *cmd)
{
  if (cmd == NULL || cmd[0] == '\0') { return; }

  if ((cmd[0] == 'A') || (cmd[0] == 'a'))
  {
    int ang = atoi(&cmd[1]);
    if (ang < 0)   { ang = 0; }
    if (ang > 180) { ang = 180; }
    Servo_SetAngle((uint8_t)ang);
    UI_Refresh(); UART_PrintStatus();
  }
  else if (cmd[0] == '+')
  {
    int d = atoi(&cmd[1]);
    if (d <= 0) { d = 15; }
    int ang = (int)s_angle + d;
    if (ang > 180) { ang = 180; }
    Servo_SetAngle((uint8_t)ang);
    UI_Refresh(); UART_PrintStatus();
  }
  else if (cmd[0] == '-')
  {
    int d = atoi(&cmd[1]);
    if (d <= 0) { d = 15; }
    int ang = (int)s_angle - d;
    if (ang < 0) { ang = 0; }
    Servo_SetAngle((uint8_t)ang);
    UI_Refresh(); UART_PrintStatus();
  }
  else if ((cmd[0] == 'S') || (cmd[0] == 's'))
  {
    s_run = 1U;
    s_last = HAL_GetTick();
    (void)HAL_UART_Transmit(&huart1, (uint8_t *)"OK,S\r\n", 6U, 50U);
  }
  else if ((cmd[0] == 'P') || (cmd[0] == 'p'))
  {
    s_run = 0U;
    (void)HAL_UART_Transmit(&huart1, (uint8_t *)"OK,P\r\n", 6U, 50U);
  }
  else if ((cmd[0] == 'C') || (cmd[0] == 'c'))
  {
    UART_PrintStatus();
  }
  else
  {
    (void)HAL_UART_Transmit(&huart1, (uint8_t *)"ERR\r\n", 5U, 50U);
  }
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
  TIM2_PWM_Init();
  HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_1);

  OLED_Init();
  OLED_Clear();

  Servo_SetAngle(k_seq[0]);
  s_last = HAL_GetTick();

  UI_Refresh();
  UART_PrintStatus();

  (void)HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);   /* 启动串口接收 */
/* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* ---------- 0. 处理串口命令（不在中断里执行，避免卡住其它中断） ---------- */
    if (g_cmd_ready != 0U)
    {
      Cmd_Handle(s_cmd_pending);
      g_cmd_ready = 0U;
    }

    /* ---------- 1. 角度序列：每 1 秒前进一个点，到 180° 后回到 0° 重来 ---------- */
    if ((s_run != 0U) && ((HAL_GetTick() - s_last) >= 1000U))
    {
      s_last = HAL_GetTick();

      s_seq_idx = (uint8_t)((s_seq_idx + 1U) % 5U);
      Servo_SetAngle(k_seq[s_seq_idx]);

      UI_Refresh();
      UART_PrintStatus();
    }

    /* ---------- 2. 按键 +15° / -15°（进阶 A） ---------- */
    if (g_evt_plus != 0U)
    {
      g_evt_plus = 0U;
      if (s_angle <= 165U) { Servo_SetAngle((uint8_t)(s_angle + 15U)); }
      else                 { Servo_SetAngle(180U); }
      UI_Refresh(); UART_PrintStatus();
    }

    if (g_evt_minus != 0U)
    {
      g_evt_minus = 0U;
      if (s_angle >= 15U) { Servo_SetAngle((uint8_t)(s_angle - 15U)); }
      else                { Servo_SetAngle(0U); }
      UI_Refresh(); UART_PrintStatus();
    }
  }

    /* ---------- 3. 每 100ms 给上位机发一行 CSV（角度,脉宽） ---------- */
    if ((HAL_GetTick() - s_csv_last) >= 100U)
    {
      s_csv_last = HAL_GetTick();
      UART_SendCSV();
    }
/* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
/**
  * @brief  外部中断回调：+15° / -15° 按键
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  uint32_t now = HAL_GetTick();

  if (GPIO_Pin == KEY_DIR_Pin)                 /* PA11：+15° */
  {
    if ((now - s_t_plus) >= 20U) { s_t_plus = now; g_evt_plus = 1U; }
  }
  else if (GPIO_Pin == KEY_PAUSE_Pin)          /* PA12：-15° */
  {
    if ((now - s_t_minus) >= 20U) { s_t_minus = now; g_evt_minus = 1U; }
  }
}

/**
  * @brief  串口接收完成回调：逐字节攒成一行，收到换行就解析
  */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    char c = (char)s_rx_byte;

    if ((c == '\r') || (c == '\n'))
    {
      if ((s_cmd_len > 0U) && (g_cmd_ready == 0U))
      {
        s_cmd[s_cmd_len] = '\0';
        for (uint8_t i = 0U; i <= s_cmd_len; i++) { s_cmd_pending[i] = s_cmd[i]; }
        g_cmd_ready = 1U;                      /* 交给主循环处理 */
        s_cmd_len = 0U;
      }
    }
    else if (s_cmd_len < (sizeof(s_cmd) - 1U))
    {
      s_cmd[s_cmd_len] = c;
      s_cmd_len++;
    }
    else
    {
      s_cmd_len = 0U;          /* 太长就丢弃，防止溢出 */
    }

    (void)HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);   /* 必须再开一次 */
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
