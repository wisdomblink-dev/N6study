#include "usb_capture.h"
#include "camera_capture.h"
#include "i2c.h"
#include "FreeRTOS.h"
#include "task.h"
#include "usbd_core.h"
#include "usbd_cdc.h"

#define TCPP_ADDRESS (0x34U << 1U)
#define TCPP_CONTROL 0U
#define TCPP_STATUS 2U
#define TCPP_CONSUMER_GATE_OPEN 0x08U
#define TCPP_VBUS_OK 0x20U
#define TCPP_VBUS_OVERVOLTAGE 0x04U
#define TX_CHUNK_SIZE 4096U

/* Counters and states for debugger diagnostics. */
volatile uint32_t usb_capture_status;
volatile uint32_t usb_capture_frames;
volatile uint32_t usb_capture_tcpp_flags;

static USBD_HandleTypeDef usb_device;
static volatile bool cdc_configured;
static volatile bool capture_requested;
#ifdef ONDEVICE_DETECTOR
#include "detector.h"
#include <stdio.h>
static volatile bool detector_status_requested;
static uint32_t detector_request_index;
#endif
static volatile bool tx_complete;
static uint32_t request_index;
static uint8_t receive_buffer[CDC_DATA_HS_OUT_PACKET_SIZE] __attribute__((aligned(4)));
static uint8_t line_coding[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};
static uint16_t snapshot[CAMERA_WIDTH * CAMERA_HEIGHT]
  __attribute__((section(".psram.usb_capture"), aligned(32)));

typedef struct {
  uint8_t magic[4];
  uint16_t width;
  uint16_t height;
  uint32_t payload_bytes;
  uint32_t sequence;
} CaptureHeader;

_Static_assert(sizeof(CaptureHeader) == 16U, "USB capture header size");

static uint8_t *DeviceDescriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  /* ST CDC evaluation VID/PID; use assigned identifiers for distribution. */
  static uint8_t descriptor[] = {
    18, USB_DESC_TYPE_DEVICE, 0x00, 0x02, 0x02, 0, 0, 64,
    0x83, 0x04, 0x40, 0x57, 0x00, 0x01, 1, 2, 0, 1
  };
  (void)speed;
  *length = sizeof(descriptor);
  return descriptor;
}

static uint8_t *LanguageDescriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  static uint8_t descriptor[] = {4, USB_DESC_TYPE_STRING, 0x09, 0x04};
  (void)speed;
  *length = sizeof(descriptor);
  return descriptor;
}

static uint8_t *ManufacturerDescriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  static uint8_t descriptor[] = {18, USB_DESC_TYPE_STRING,
                                'O',0,'n',0,'d',0,'e',0,'v',0,'i',0,'c',0,'e',0};
  (void)speed;
  *length = sizeof(descriptor);
  return descriptor;
}

static uint8_t *ProductDescriptor(USBD_SpeedTypeDef speed, uint16_t *length)
{
  static uint8_t descriptor[] = {28, USB_DESC_TYPE_STRING,
                                'F',0,'r',0,'a',0,'m',0,'e',0,' ',0,'C',0,'a',0,'p',0,'t',0,'u',0,'r',0,'e',0};
  (void)speed;
  *length = sizeof(descriptor);
  return descriptor;
}

static USBD_DescriptorsTypeDef descriptors = {
  .GetDeviceDescriptor = DeviceDescriptor,
  .GetLangIDStrDescriptor = LanguageDescriptor,
  .GetManufacturerStrDescriptor = ManufacturerDescriptor,
  .GetProductStrDescriptor = ProductDescriptor,
  .GetSerialStrDescriptor = ProductDescriptor,
  .GetConfigurationStrDescriptor = ProductDescriptor,
  .GetInterfaceStrDescriptor = ProductDescriptor
};

static int8_t CdcInit(void)
{
  request_index = 0;
  capture_requested = false;
  tx_complete = false;
  USBD_CDC_SetRxBuffer(&usb_device, receive_buffer);
  cdc_configured = true;
  return USBD_OK;
}

static int8_t CdcDeinit(void)
{
  cdc_configured = false;
  capture_requested = false;
  return USBD_OK;
}

static int8_t CdcControl(uint8_t command, uint8_t *buffer, uint16_t length)
{
  if (length == sizeof(line_coding))
  {
    if (command == CDC_SET_LINE_CODING)
    {
      memcpy(line_coding, buffer, sizeof(line_coding));
    }
    else if (command == CDC_GET_LINE_CODING)
    {
      memcpy(buffer, line_coding, sizeof(line_coding));
    }
  }
  return USBD_OK;
}

static int8_t CdcReceive(uint8_t *buffer, uint32_t *length)
{
  static const uint8_t request[] = "CAPTURE";
  const uint32_t request_size = sizeof(request) - 1U;
  for (uint32_t i = 0; i < *length; ++i)
  {
    const uint8_t byte = buffer[i];
#ifdef ONDEVICE_DETECTOR
    static const uint8_t status_request[] = "DETECT";
    const uint32_t status_size = sizeof(status_request) - 1U;
    if (byte == '\n')
    {
      if (detector_request_index == status_size) detector_status_requested = true;
      detector_request_index = 0U;
    }
    else if (byte != '\r')
    {
      detector_request_index = detector_request_index < status_size &&
                               byte == status_request[detector_request_index] ?
                               detector_request_index + 1U : UINT32_MAX;
    }
#endif
    if (byte == '\n')
    {
      if (request_index == request_size)
      {
        capture_requested = true;
      }
      request_index = 0;
    }
    else if (byte != '\r')
    {
      request_index = request_index < request_size && byte == request[request_index] ?
                      request_index + 1U : UINT32_MAX;
    }
  }
  return (int8_t)USBD_CDC_ReceivePacket(&usb_device);
}

static int8_t CdcTransmitComplete(uint8_t *buffer, uint32_t *length, uint8_t endpoint)
{
  (void)buffer;
  (void)length;
  (void)endpoint;
  tx_complete = true;
  return USBD_OK;
}

static USBD_CDC_ItfTypeDef cdc_callbacks = {
  CdcInit, CdcDeinit, CdcControl, CdcReceive, CdcTransmitComplete
};

static bool HostVbusPresent(void)
{
  uint8_t flags = 0;
  if (HAL_I2C_Mem_Read(&hi2c2, TCPP_ADDRESS, TCPP_STATUS, I2C_MEMADD_SIZE_8BIT,
                       &flags, 1, 20U) != HAL_OK)
  {
    return false;
  }
  usb_capture_tcpp_flags = flags;
  return (flags & (TCPP_VBUS_OK | TCPP_VBUS_OVERVOLTAGE)) == TCPP_VBUS_OK;
}

static bool Send(uint8_t *data, uint32_t length)
{
  taskENTER_CRITICAL();
  tx_complete = false;
  bool submitted = cdc_configured &&
                   USBD_CDC_SetTxBuffer(&usb_device, data, length) == USBD_OK &&
                   USBD_CDC_TransmitPacket(&usb_device) == USBD_OK;
  taskEXIT_CRITICAL();
  if (!submitted)
  {
    return false;
  }

  uint32_t start = HAL_GetTick();
  while (cdc_configured && !tx_complete && HAL_GetTick() - start < 1000U)
  {
    vTaskDelay(pdMS_TO_TICKS(1U));
  }
  return cdc_configured && tx_complete;
}

static bool SendCapture(void)
{
  static CaptureHeader header = {.magic = {'O','D','F','1'}};
  header.width = CAMERA_WIDTH;
  header.height = CAMERA_HEIGHT;
  header.payload_bytes = 0;
  header.sequence = usb_capture_frames;
  if (CameraCapture_RequestSnapshot(snapshot))
  {
    uint32_t start = HAL_GetTick();
    while (cdc_configured && !CameraCapture_SnapshotReady() &&
           HAL_GetTick() - start < 500U)
    {
      vTaskDelay(pdMS_TO_TICKS(1U));
    }
    if (CameraCapture_SnapshotReady())
    {
      header.payload_bytes = sizeof(snapshot);
      header.sequence++;
    }
    CameraCapture_ReleaseSnapshot();
  }
  if (!Send((uint8_t *)&header, sizeof(header)))
  {
    return false;
  }
  for (uint32_t offset = 0; offset < header.payload_bytes; offset += TX_CHUNK_SIZE)
  {
    uint32_t remaining = header.payload_bytes - offset;
    uint32_t chunk = remaining < TX_CHUNK_SIZE ? remaining : TX_CHUNK_SIZE;
    if (!Send((uint8_t *)snapshot + offset, chunk))
    {
      return false;
    }
  }
  usb_capture_frames = header.sequence;
  return true;
}

void UsbCaptureTask(void *argument)
{
  (void)argument;

  /* Independently-powered data device: TCPP dead-battery Rd remains active.
     Hibernate, open both VBUS paths, no VCONN or discharge. */
  GPIO_InitTypeDef gpio = {.Pin = GPIO_PIN_4, .Mode = GPIO_MODE_OUTPUT_PP};
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET);
  HAL_GPIO_Init(GPIOA, &gpio);
  MX_I2C2_Init();
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);
  vTaskDelay(pdMS_TO_TICKS(10U));

  uint8_t mode = TCPP_CONSUMER_GATE_OPEN;
  while (HAL_I2C_Mem_Write(&hi2c2, TCPP_ADDRESS, TCPP_CONTROL, I2C_MEMADD_SIZE_8BIT,
                          &mode, 1, 20U) != HAL_OK)
  {
    usb_capture_status = 1;
    vTaskDelay(pdMS_TO_TICKS(250U));
  }

  usb_capture_status = 2;
  while (!HostVbusPresent())
  {
    vTaskDelay(pdMS_TO_TICKS(100U));
  }
  if (USBD_Init(&usb_device, &descriptors, DEVICE_HS) != USBD_OK ||
      USBD_RegisterClass(&usb_device, &USBD_CDC) != USBD_OK ||
      USBD_CDC_RegisterInterface(&usb_device, &cdc_callbacks) != USBD_OK)
  {
    usb_capture_status = 3;
    vTaskDelete(NULL);
    return;
  }

  bool started = false;
  for (;;)
  {
    bool attached = HostVbusPresent();
    if (attached && !started)
    {
      started = USBD_Start(&usb_device) == USBD_OK;
    }
    if (!attached && started)
    {
      USBD_Stop(&usb_device);
      cdc_configured = false;
      started = false;
    }
    usb_capture_status = cdc_configured ? 5U : started ? 4U : 2U;

    taskENTER_CRITICAL();
    bool requested = capture_requested;
    capture_requested = false;
#ifdef ONDEVICE_DETECTOR
    bool status_requested = detector_status_requested;
    detector_status_requested = false;
#endif
    taskEXIT_CRITICAL();
#ifdef ONDEVICE_DETECTOR
    if (status_requested && cdc_configured)
    {
      static char reply[144];
      int length = snprintf(reply, sizeof(reply),
          "DET state=%lu frames=%lu boxes=%lu ms=%lu hand=%lu pcb=%lu lcd=%lu\n",
          (unsigned long)detector_status, (unsigned long)detector_frame_count,
          (unsigned long)detector_box_count, (unsigned long)detector_inference_ms,
          (unsigned long)detector_hand_score_milli, (unsigned long)detector_board_score_milli,
          (unsigned long)detector_overlay_status);
      if (length > 0 && (size_t)length < sizeof(reply))
      {
        (void)Send((uint8_t *)reply, (uint32_t)length);
      }
    }
#endif
    if (started && requested && cdc_configured && !SendCapture())
    {
      USBD_Stop(&usb_device);
      cdc_configured = false;
      started = false;
      vTaskDelay(pdMS_TO_TICKS(250U));
    }
    vTaskDelay(pdMS_TO_TICKS(10U));
  }
}
