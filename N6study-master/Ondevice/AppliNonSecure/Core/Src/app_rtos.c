#include "app_rtos.h"
#include "camera_capture.h"
#include "lcd_test.h"
#include "usb_capture.h"
#include "detector.h"
#include "FreeRTOS.h"
#include "task.h"

extern volatile uint32_t nonsecure_boot_counter;
volatile uint32_t rtos_stack_overflow;

static StaticTask_t heartbeat_task;
static StackType_t heartbeat_stack[256];
static StaticTask_t camera_task;
static StackType_t camera_stack[3072];

static StaticTask_t usb_capture_task;
static StackType_t usb_capture_stack[1024];

#ifdef ONDEVICE_DETECTOR
static StaticTask_t detector_task;
static StackType_t detector_stack[4096];
#endif

void FreeRTOS_SysTick_Handler(void);

static void HeartbeatTask(void *argument)
{
  (void)argument;
  for (;;)
  {
    vTaskDelay(pdMS_TO_TICKS(1000U));
    HAL_GPIO_TogglePin(GPIOG, GPIO_PIN_10);
    nonsecure_boot_counter++;
  }
}

_Static_assert(CAMERA_WIDTH == LCD_WIDTH && CAMERA_HEIGHT == LCD_HEIGHT,
               "The camera preview must match the LCD framebuffer.");

static void CameraTask(void *argument)
{
  (void)argument;
  LcdTest_Start();
  if (CameraCapture_Start(LcdTest_Framebuffer(), LCD_WIDTH * sizeof(uint16_t)))
  {
    do
    {
      vTaskDelay(pdMS_TO_TICKS(10U));
    } while (CameraCapture_Poll());
  }
  vTaskDelete(NULL);
}

void AppRtos_Start(void)
{
  TaskHandle_t handle = xTaskCreateStatic(
    HeartbeatTask, "Heartbeat", sizeof(heartbeat_stack) / sizeof(heartbeat_stack[0]),
    NULL, 1U, heartbeat_stack, &heartbeat_task);
  if (handle == NULL)
  {
    Error_Handler();
    return;
  }

  handle = xTaskCreateStatic(
    CameraTask, "Camera", sizeof(camera_stack) / sizeof(camera_stack[0]),
    NULL, 1U, camera_stack, &camera_task);
  if (handle == NULL)
  {
    Error_Handler();
    return;
  }

  handle = xTaskCreateStatic(
    UsbCaptureTask, "USB Capture", sizeof(usb_capture_stack) / sizeof(usb_capture_stack[0]),
    NULL, 1U, usb_capture_stack, &usb_capture_task);
  if (handle == NULL)
  {
    Error_Handler();
    return;
  }

#ifdef ONDEVICE_DETECTOR
  handle = xTaskCreateStatic(
    DetectorTask, "Detector", sizeof(detector_stack) / sizeof(detector_stack[0]),
    NULL, 1U, detector_stack, &detector_task);
  if (handle == NULL)
  {
    Error_Handler();
    return;
  }
#endif

  vTaskStartScheduler();
  Error_Handler();
}

void AppRtos_Tick(void)
{
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
  {
    FreeRTOS_SysTick_Handler();
  }
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
  (void)task;
  (void)name;
  rtos_stack_overflow = 1U;
  Error_Handler();
}
