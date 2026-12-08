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

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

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
I2C_HandleTypeDef hi2c1;

I2S_HandleTypeDef hi2s3;
DMA_HandleTypeDef hdma_spi3_tx;

/* USER CODE BEGIN PV */
#define CS43L22_I2C_ADDR      (0x4A << 1) // 0x94 для HAL (7-бітна адреса 0x4A)

#define CS43L22_REG_ID        0x01
#define CS43L22_REG_POWER_1   0x02
#define CS43L22_REG_POWER_2   0x04
#define CS43L22_REG_CLOCK     0x05
#define CS43L22_REG_IFACE_1   0x06
#define CS43L22_REG_MISC      0x0E
#define CS43L22_REG_BEEP_FREQ 0x1C
#define CS43L22_REG_BEEP_VOL  0x1D
#define CS43L22_REG_BEEP_TONE 0x1E

// Ноти з таблиці FREQ[3:0] даташита CS43L22 (регістр 0x1C, біти 7:4)
typedef enum {
  NOTE_C4 = 0x0,
  NOTE_C5 = 0x1,
  NOTE_D5 = 0x2,
  NOTE_E5 = 0x3,
  NOTE_F5 = 0x4,
  NOTE_G5 = 0x5,
  NOTE_A5 = 0x6,
  NOTE_B5 = 0x7,
  NOTE_C6 = 0x8,
  NOTE_D6 = 0x9,
  NOTE_E6 = 0xA,
  NOTE_F6 = 0xB,
  NOTE_G6 = 0xC,
  NOTE_A6 = 0xD,
  NOTE_B6 = 0xE,
  NOTE_C7 = 0xF
} CS43L22_Note_t;

typedef struct {
  CS43L22_Note_t note;
  uint16_t duration_ms;
} MelodyStep_t;

uint16_t dataI2S[100] = {0}; // Порожній буфер для постійної генерації MCLK через DMA
volatile uint8_t codecId = 0;

// Мелодія: "Ода до радості" (Бетховен)
const MelodyStep_t melody[] = {
  {NOTE_E5, 350}, {NOTE_E5, 350}, {NOTE_F5, 350}, {NOTE_G5, 350},
  {NOTE_G5, 350}, {NOTE_F5, 350}, {NOTE_E5, 350}, {NOTE_D5, 350},
  {NOTE_C5, 350}, {NOTE_C5, 350}, {NOTE_D5, 350}, {NOTE_E5, 350},
  {NOTE_E5, 500}, {NOTE_D5, 200}, {NOTE_D5, 650}
};
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_I2C1_Init(void);
static void MX_I2S3_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void CS43L22_WriteReg(uint8_t reg, uint8_t val)
{
  uint8_t buf[2] = {reg, val};
  HAL_I2C_Master_Transmit(&hi2c1, CS43L22_I2C_ADDR, buf, 2, 100);
}

static uint8_t CS43L22_ReadReg(uint8_t reg)
{
  uint8_t val = 0;
  HAL_I2C_Mem_Read(&hi2c1, CS43L22_I2C_ADDR, reg, I2C_MEMADD_SIZE_8BIT, &val, 1, 100);
  return val;
}

static void CS43L22_Init(void)
{
  // Апаратний скид кодека через PD4
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_4, GPIO_PIN_RESET);
  HAL_Delay(10);
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_4, GPIO_PIN_SET);
  HAL_Delay(10);

  // Перевірка зв'язку: має повернути 0xE3 (227)
  codecId = CS43L22_ReadReg(CS43L22_REG_ID);

  // Переведення в режим очікування на час конфігурації
  CS43L22_WriteReg(CS43L22_REG_POWER_1, 0x01);

  // Увімкнути навушники (HP_A та HP_B ON), динаміки вимкнути
  CS43L22_WriteReg(CS43L22_REG_POWER_2, 0xAF);

  // Автовизначення частоти дискретизації, MCLK / 2
  CS43L22_WriteReg(CS43L22_REG_CLOCK, 0x81);

  // Slave mode, формат I2S, 16-bit
  CS43L22_WriteReg(CS43L22_REG_IFACE_1, 0x04);

  // Службова послідовність ініціалізації з datasheet CS43L22 (п. 4.11)
  CS43L22_WriteReg(0x00, 0x99);
  CS43L22_WriteReg(0x47, 0x80);
  CS43L22_WriteReg(0x32, 0xBB);
  CS43L22_WriteReg(0x32, 0x3B);
  CS43L22_WriteReg(0x00, 0x00);

  // Вимкнути soft ramp / zero cross для миттєвого запуску біпера
  CS43L22_WriteReg(CS43L22_REG_MISC, 0x02);

  // Увімкнути живлення ЦАП
  CS43L22_WriteReg(CS43L22_REG_POWER_1, 0x9E);
}

static void CS43L22_BeepStart(CS43L22_Note_t note, uint8_t vol)
{
  CS43L22_WriteReg(CS43L22_REG_BEEP_FREQ, (uint8_t)(note << 4)); // FREQ[3:0], ONTIME=0
  CS43L22_WriteReg(CS43L22_REG_BEEP_VOL, (vol & 0x1F));         // OFFTIME=0, BPVOL[4:0]
  CS43L22_WriteReg(CS43L22_REG_BEEP_TONE, 0xC0);                // BEEP[1:0] = 11 (Continuous)
}

static void CS43L22_BeepStop(void)
{
  CS43L22_WriteReg(CS43L22_REG_BEEP_TONE, 0x00);
}

static void PlayAllNotes(void)
{
  // Програємо всі 16 доступних частот від C4 (0x0) до C7 (0xF)
  for (uint8_t n = 0; n <= 0x0F; n++)
  {
    CS43L22_BeepStart((CS43L22_Note_t)n, 0x04); // +6 dB для гарної чутності
    HAL_Delay(250);
    CS43L22_BeepStop();
    HAL_Delay(60);
  }
}

static void PlayMelody(void)
{
  uint8_t len = sizeof(melody) / sizeof(melody[0]);
  for (uint8_t i = 0; i < len; i++)
  {
    CS43L22_BeepStart(melody[i].note, 0x04);
    HAL_Delay(melody[i].duration_ms);
    CS43L22_BeepStop();
    HAL_Delay(50);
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
  MX_DMA_Init();
  MX_I2C1_Init();
  MX_I2S3_Init();
  /* USER CODE BEGIN 2 */
    // 1. Запускаємо передачу порожніх даних по I2S DMA, щоб пішов тактовий сигнал MCLK на PC7
    HAL_I2S_Transmit_DMA(&hi2s3, dataI2S, 100);
    HAL_Delay(20);

    // 2. Ініціалізуємо CS43L22
    CS43L22_Init();
    HAL_Delay(100);

    // 3. Відтворюємо всі 16 нот
    PlayAllNotes();
    HAL_Delay(1000);

    // 4. Граємо мелодію рівно 3 рази
    for (uint8_t cycle = 0; cycle < 3; cycle++)
    {
      PlayMelody();
      HAL_Delay(700);
    }

    // 5. Зупиняємо біпер і переводимо кодек у Power Down
    CS43L22_BeepStop();
    CS43L22_WriteReg(CS43L22_REG_POWER_1, 0x01);
    /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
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

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 8;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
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
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief I2S3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2S3_Init(void)
{

  /* USER CODE BEGIN I2S3_Init 0 */

  /* USER CODE END I2S3_Init 0 */

  /* USER CODE BEGIN I2S3_Init 1 */

  /* USER CODE END I2S3_Init 1 */
  hi2s3.Instance = SPI3;
  hi2s3.Init.Mode = I2S_MODE_MASTER_TX;
  hi2s3.Init.Standard = I2S_STANDARD_PHILIPS;
  hi2s3.Init.DataFormat = I2S_DATAFORMAT_16B;
  hi2s3.Init.MCLKOutput = I2S_MCLKOUTPUT_ENABLE;
  hi2s3.Init.AudioFreq = I2S_AUDIOFREQ_48K;
  hi2s3.Init.CPOL = I2S_CPOL_LOW;
  hi2s3.Init.ClockSource = I2S_CLOCK_PLL;
  hi2s3.Init.FullDuplexMode = I2S_FULLDUPLEXMODE_DISABLE;
  if (HAL_I2S_Init(&hi2s3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2S3_Init 2 */

  /* USER CODE END I2S3_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream5_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_4, GPIO_PIN_RESET);

  /*Configure GPIO pin : PD4 */
  GPIO_InitStruct.Pin = GPIO_PIN_4;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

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
