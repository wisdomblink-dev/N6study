#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include "main.h"

#define configCPU_CLOCK_HZ                   SystemCoreClock
#define configTICK_RATE_HZ                   1000U
#define configTICK_TYPE_WIDTH_IN_BITS        TICK_TYPE_WIDTH_32_BITS
#define configUSE_PREEMPTION                 1
#define configUSE_IDLE_HOOK                  0
#define configUSE_TICK_HOOK                  0
#define configMAX_PRIORITIES                 4U
#define configMINIMAL_STACK_SIZE             128U
#define configSUPPORT_STATIC_ALLOCATION      1
#define configSUPPORT_DYNAMIC_ALLOCATION     0
#define configKERNEL_PROVIDED_STATIC_MEMORY   1
#define configUSE_TIMERS                     0
#define configCHECK_FOR_STACK_OVERFLOW       2

#define configENABLE_MPU                     0
#define configENABLE_FPU                     1
#define configENABLE_MVE                     0
#define configENABLE_TRUSTZONE               0
#define configRUN_FREERTOS_SECURE_ONLY       0
#define configMAX_SYSCALL_INTERRUPT_PRIORITY (5U << (8U - __NVIC_PRIO_BITS))

#define INCLUDE_vTaskDelay                   1
#define INCLUDE_vTaskDelete                  1
#define INCLUDE_xTaskGetSchedulerState       1
#define configASSERT(condition)              do { if (!(condition)) Error_Handler(); } while (0)

/* Route the port's tick through the STM32 HAL time-base handler. */
#define SysTick_Handler                      FreeRTOS_SysTick_Handler

#endif
