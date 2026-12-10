#include "lcd_test.h"
#include "ltdc.h"
#include <string.h>

static uint16_t framebuffer[LCD_HEIGHT * LCD_WIDTH]
  __attribute__((section(".psram.lcd"), aligned(32)));

volatile uint32_t lcd_test_started;

uint16_t *LcdTest_Framebuffer(void)
{
  return framebuffer;
}

void LcdTest_Start(void)
{
  const uint16_t controls = GPIO_PIN_3 | GPIO_PIN_6; /* LCD_ONOFF and LCD_BL_CTRL. */
  GPIO_InitTypeDef gpio = {.Pin = controls, .Mode = GPIO_MODE_OUTPUT_PP};
  HAL_GPIO_WritePin(GPIOQ, controls, GPIO_PIN_RESET);
  HAL_GPIO_Init(GPIOQ, &gpio);

  memset(framebuffer, 0, sizeof(framebuffer));
  __DSB();
  MX_LTDC_Init();
  HAL_GPIO_WritePin(GPIOQ, controls, GPIO_PIN_SET);
  lcd_test_started = 1U;
}
