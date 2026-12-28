#ifndef ONDEVICE_LCD_TEST_H
#define ONDEVICE_LCD_TEST_H

#include <stdint.h>

#define LCD_WIDTH 800U
#define LCD_HEIGHT 480U

extern volatile uint32_t lcd_test_started;
void LcdTest_Start(void);
uint16_t *LcdTest_Framebuffer(void);

#endif
