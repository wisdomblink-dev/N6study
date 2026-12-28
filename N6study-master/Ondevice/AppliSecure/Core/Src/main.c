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

#define VECT_TAB_NS_OFFSET  0x00400
#define VTOR_TABLE_NS_START_ADDR (SRAM2_AXI_BASE_NS|VECT_TAB_NS_OFFSET)

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

volatile uint32_t secure_boot_stage = 0U;
volatile uint32_t secure_fault_cfsr = 0U;
volatile uint32_t secure_fault_hfsr = 0U;
volatile uint32_t secure_fault_sfsr = 0U;
volatile uint32_t secure_fault_sfar = 0U;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
static void NonSecure_Init(void);
static void SystemIsolation_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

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
  HAL_Init();

  secure_boot_stage = 1U;

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  SystemIsolation_Config();
  secure_boot_stage = 2U;
  /* USER CODE BEGIN 2 */

  /* Prepare DK LED2 (PG10) for the non-secure boot heartbeat. */
  GPIO_InitTypeDef heartbeat_gpio = {0};
  __HAL_RCC_GPIOG_CLK_ENABLE();
  HAL_GPIO_WritePin(GPIOG, GPIO_PIN_10, GPIO_PIN_RESET);
  heartbeat_gpio.Pin = GPIO_PIN_10;
  heartbeat_gpio.Mode = GPIO_MODE_OUTPUT_PP;
  heartbeat_gpio.Pull = GPIO_NOPULL;
  heartbeat_gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOG, &heartbeat_gpio);
  HAL_GPIO_ConfigPinAttributes(GPIOG, GPIO_PIN_10,
                              GPIO_PIN_NSEC | GPIO_PIN_NPRIV);

  /* USER CODE END 2 */

  /* Secure SysTick should rather be suspended before calling non-secure  */
  /* in order to avoid wake-up from sleep mode entered by non-secure      */
  /* The Secure SysTick shall be resumed on non-secure callable functions */
  HAL_SuspendTick();
  secure_boot_stage = 3U;

  /*************** Setup and jump to non-secure *******************************/

  NonSecure_Init();

  /* Non-secure software does not return, this code is not executed */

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
  * @brief  Non-secure call function
  *         This function is responsible for Non-secure initialization and switch
  *         to non-secure state
  * @retval None
  */
static void NonSecure_Init(void)
{
  funcptr_NS NonSecure_ResetHandler;

  SCB_NS->VTOR = VTOR_TABLE_NS_START_ADDR;
  secure_boot_stage = 4U;

  /* Set non-secure main stack (MSP_NS) */
  __TZ_set_MSP_NS((*(uint32_t *)VTOR_TABLE_NS_START_ADDR));
  secure_boot_stage = 5U;

  /* Get non-secure reset handler */
  NonSecure_ResetHandler = (funcptr_NS)(*((uint32_t *)((VTOR_TABLE_NS_START_ADDR) + 4U)));
  secure_boot_stage = 6U;

  /* Start non-secure state software application */
  NonSecure_ResetHandler();
}

/**
  * @brief RIF Initialization Function
  * @param None
  * @retval None
  */
  static void SystemIsolation_Config(void)
{

/* USER CODE BEGIN RIF_Init 0 */

/* USER CODE END RIF_Init 0 */

  /* set all required IPs as secure privileged */
  __HAL_RCC_RIFSC_CLK_ENABLE();

  /* RIF-Aware IPs Config */

  /* set up GPIO configuration */
  HAL_GPIO_ConfigPinAttributes(GPIOO,GPIO_PIN_1,GPIO_PIN_SEC|GPIO_PIN_NPRIV);

/* USER CODE BEGIN RIF_Init 1 */

  /* Match the STM32N6570-DK isolation LRUN memory split: SRAM2 is
     non-secure, while SRAM1 and FLEXRAM remain secure. */
  RISAF_BaseRegionConfig_t region = {0};
  __HAL_RCC_RISAF_CLK_ENABLE();
  region.StartAddress = 0x0000U;
  region.Filtering = RISAF_FILTER_ENABLE;
  region.ReadWhitelist = 0xFFU;
  region.WriteWhitelist = 0xFFU;
  region.PrivWhitelist = RIF_CID_NONE;

  region.EndAddress = 0xFFFFFU;
  region.Secure = RIF_ATTRIBUTE_NSEC;
  HAL_RIF_RISAF_ConfigBaseRegion(RISAF3, RISAF_REGION_1, &region);

  region.EndAddress = 0x9BFFFU;
  region.Secure = RIF_ATTRIBUTE_SEC;
  HAL_RIF_RISAF_ConfigBaseRegion(RISAF2, RISAF_REGION_1, &region);

  region.EndAddress = 0x63FFFU;
  HAL_RIF_RISAF_ConfigBaseRegion(RISAF7, RISAF_REGION_1, &region);

  region.EndAddress = 0x01FFFFFFU;
  region.Secure = RIF_ATTRIBUTE_NSEC;
  region.ReadWhitelist = RIF_CID_1;
  region.WriteWhitelist = RIF_CID_1;
  HAL_RIF_RISAF_ConfigBaseRegion(RISAF11, RISAF_REGION_1, &region);

  /* The camera uses CID 1, the same permission as the CPU in PSRAM. */
  __HAL_RCC_RIFSC_CLK_ENABLE();
  const RIMC_MasterConfig_t camera_master = {
    .MasterCID = RIF_CID_1,
    .SecPriv = RIF_ATTRIBUTE_NSEC | RIF_ATTRIBUTE_NPRIV
  };
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_DCMIPP, &camera_master);
#ifdef ONDEVICE_DETECTOR
  /* Match the non-secure address ranges in the generated detector memory pool. */
  SAU->RNR = 4U;
  SAU->RBAR = 0x24200000U & SAU_RBAR_BADDR_Msk;
  SAU->RLAR = (0x243BFFFFU & SAU_RLAR_LADDR_Msk) | SAU_RLAR_ENABLE_Msk;
  SAU->RNR = 5U;
  SAU->RBAR = 0x70380000U & SAU_RBAR_BADDR_Msk;
  SAU->RLAR = (0x7077FFFFU & SAU_RLAR_LADDR_Msk) | SAU_RLAR_ENABLE_Msk;
  __DSB();
  __ISB();
  __HAL_RCC_AXISRAM3_MEM_CLK_ENABLE();
  __HAL_RCC_AXISRAM4_MEM_CLK_ENABLE();
  __HAL_RCC_AXISRAM5_MEM_CLK_ENABLE();
  __HAL_RCC_AXISRAM6_MEM_CLK_ENABLE();
  region.EndAddress = 0x001BFFFFU;
  HAL_RIF_RISAF_ConfigBaseRegion(RISAF6, RISAF_REGION_1, &region);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_NPU, &camera_master);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_NPU, RIF_ATTRIBUTE_NSEC);
  __HAL_RCC_NPU_CLK_ENABLE();
  __HAL_RCC_NPU_FORCE_RESET();
  __HAL_RCC_NPU_RELEASE_RESET();
  NVIC_SetTargetState(NPU0_IRQn);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_LTDC2, &camera_master);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDCL2, RIF_ATTRIBUTE_NSEC);
#endif
  /* LTDC layer 1 reads its Non-secure framebuffer from the same PSRAM. */
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_LTDC1, &camera_master);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDC, RIF_ATTRIBUTE_NSEC);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDCL1, RIF_ATTRIBUTE_NSEC);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_DCMIPP, RIF_ATTRIBUTE_NSEC);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_CSI, RIF_ATTRIBUTE_NSEC);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_I2C1, RIF_ATTRIBUTE_NSEC);

  RCC_PeriphCLKInitTypeDef camera_clocks = {0};
  camera_clocks.PeriphClockSelection = RCC_PERIPHCLK_DCMIPP | RCC_PERIPHCLK_CSI |
                                       RCC_PERIPHCLK_I2C1 | RCC_PERIPHCLK_LTDC;
  camera_clocks.DcmippClockSelection = RCC_DCMIPPCLKSOURCE_IC17;
  /* FSBL's PLL1 runs at 1600 MHz. DCMIPP gets 320 MHz, CSI gets 20 MHz. */
  camera_clocks.ICSelection[RCC_IC17].ClockSelection = RCC_ICCLKSOURCE_PLL1;
  camera_clocks.ICSelection[RCC_IC17].ClockDivider = 5;
  camera_clocks.ICSelection[RCC_IC18].ClockSelection = RCC_ICCLKSOURCE_PLL1;
  camera_clocks.ICSelection[RCC_IC18].ClockDivider = 80;
  camera_clocks.I2c1ClockSelection = RCC_I2C1CLKSOURCE_HSI;
  camera_clocks.LtdcClockSelection = RCC_LTDCCLKSOURCE_IC16;
  camera_clocks.ICSelection[RCC_IC16].ClockSelection = RCC_ICCLKSOURCE_PLL1;
  camera_clocks.ICSelection[RCC_IC16].ClockDivider = 64; /* 25 MHz pixel clock. */
  if (HAL_RCCEx_PeriphCLKConfig(&camera_clocks) != HAL_OK)
  {
    Error_Handler();
  }

  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  HAL_GPIO_ConfigPinAttributes(GPIOC, GPIO_PIN_1 | GPIO_PIN_8, GPIO_PIN_NSEC | GPIO_PIN_NPRIV);
  HAL_GPIO_ConfigPinAttributes(GPIOD, GPIO_PIN_2, GPIO_PIN_NSEC | GPIO_PIN_NPRIV);
  HAL_GPIO_ConfigPinAttributes(GPIOH, GPIO_PIN_9, GPIO_PIN_NSEC | GPIO_PIN_NPRIV);

  const uint32_t lcd_pin_attributes = GPIO_PIN_NSEC | GPIO_PIN_NPRIV;
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  __HAL_RCC_GPIOQ_CLK_ENABLE();
  HAL_GPIO_ConfigPinAttributes(GPIOA, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_7 |
                                    GPIO_PIN_8 | GPIO_PIN_15, lcd_pin_attributes);
  HAL_GPIO_ConfigPinAttributes(GPIOB, GPIO_PIN_4 | GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13 |
                                    GPIO_PIN_14 | GPIO_PIN_15, lcd_pin_attributes);
  HAL_GPIO_ConfigPinAttributes(GPIOD, GPIO_PIN_8, lcd_pin_attributes);
  HAL_GPIO_ConfigPinAttributes(GPIOE, GPIO_PIN_11, lcd_pin_attributes);
  HAL_GPIO_ConfigPinAttributes(GPIOG, GPIO_PIN_1 | GPIO_PIN_6 | GPIO_PIN_8 | GPIO_PIN_11 |
                                    GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_15, lcd_pin_attributes);
  HAL_GPIO_ConfigPinAttributes(GPIOH, GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_6, lcd_pin_attributes);
  HAL_GPIO_ConfigPinAttributes(GPIOQ, GPIO_PIN_3 | GPIO_PIN_6, lcd_pin_attributes);
  __HAL_RCC_LTDC_CLK_ENABLE();
  __HAL_RCC_I2C1_CLK_ENABLE();
  __HAL_RCC_DCMIPP_CLK_ENABLE();
  __HAL_RCC_CSI_CLK_ENABLE();
  __HAL_RCC_DCMIPP_FORCE_RESET();
  __HAL_RCC_DCMIPP_RELEASE_RESET();
  __HAL_RCC_CSI_FORCE_RESET();
  __HAL_RCC_CSI_RELEASE_RESET();
  NVIC_SetTargetState(DCMIPP_IRQn);
  NVIC_SetTargetState(CSI_IRQn);

  /* CN18 power and reference clocks are initialized in Secure state. */
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_OTG1HS, RIF_ATTRIBUTE_NSEC);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_I2C2, RIF_ATTRIBUTE_NSEC);
  HAL_GPIO_ConfigPinAttributes(GPIOA, GPIO_PIN_4, GPIO_PIN_NSEC | GPIO_PIN_NPRIV);
  HAL_GPIO_ConfigPinAttributes(GPIOD, GPIO_PIN_4 | GPIO_PIN_10 | GPIO_PIN_14,
                               GPIO_PIN_NSEC | GPIO_PIN_NPRIV);
  RCC_PeriphCLKInitTypeDef usb_clocks = {
    .PeriphClockSelection = RCC_PERIPHCLK_USBOTGHS1 | RCC_PERIPHCLK_USBPHY1 |
                            RCC_PERIPHCLK_I2C2,
    .UsbPhy1ClockSelection = RCC_USBPHY1CLKSOURCE_HSE_DIV2,
    .UsbOtgHs1ClockSelection = RCC_USBOTGHS1CLKSOURCE_OTGPHY1,
    .I2c2ClockSelection = RCC_I2C2CLKSOURCE_HSI
  };
  __HAL_RCC_SYSCFG_CLK_ENABLE();
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_RCC_I2C2_CLK_ENABLE();
  HAL_PWREx_EnableVddUSB();
  if (HAL_RCCEx_PeriphCLKConfig(&usb_clocks) == HAL_OK)
  {
    __HAL_RCC_USB1_OTG_HS_FORCE_RESET();
    __HAL_RCC_USB1_OTG_HS_PHY_FORCE_RESET();
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_PHY_CLK_ENABLE();
    HAL_Delay(1U);
    MODIFY_REG(USB1_HS_PHYC->USBPHYC_CR, USB_USBPHYC_CR_FSEL,
               USB_USBPHYC_CR_OTGDISABLE0 | USB_USBPHYC_CR_FSEL_1 |
               USB_USBPHYC_CR_CMN | USB_USBPHYC_CR_RETENABLEN1);
    __HAL_RCC_USB1_OTG_HS_PHY_RELEASE_RESET();
    HAL_Delay(1U);
    __HAL_RCC_USB1_OTG_HS_RELEASE_RESET();
  }
  HAL_EXTI_ConfigLineAttributes(EXTI_LINE_10, EXTI_LINE_NSEC);
  NVIC_SetTargetState(EXTI10_IRQn);
  NVIC_SetTargetState(USB1_OTG_HS_IRQn);

/* USER CODE END RIF_Init 1 */
/* USER CODE BEGIN RIF_Init 2 */

/* USER CODE END RIF_Init 2 */

}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @param None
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
