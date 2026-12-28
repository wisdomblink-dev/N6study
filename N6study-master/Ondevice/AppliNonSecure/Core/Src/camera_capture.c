#include "camera_capture.h"
#include "main.h"
#include "isp_api.h"
#include "isp_services.h"
#include "imx335_E27_isp_param_conf.h"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "../../../Drivers/BSP/Components/imx335/imx335.h"

enum {
  CAMERA_IDLE, CAMERA_I2C_ERROR, CAMERA_SENSOR_ERROR, CAMERA_PIPE_ERROR,
  CAMERA_WAITING, CAMERA_STREAMING, CAMERA_TIMEOUT
};

#define SENSOR_WIDTH 2592U
#define SENSOR_HEIGHT 1944U
#define CROP_WIDTH 2560U
#define CROP_HEIGHT 1536U

_Static_assert(CROP_WIDTH <= SENSOR_WIDTH && CROP_HEIGHT <= SENSOR_HEIGHT &&
               CROP_WIDTH * CAMERA_HEIGHT == CROP_HEIGHT * CAMERA_WIDTH,
               "The crop must fit the sensor and preserve the output aspect ratio.");
#define FRAME_TIMEOUT_MS 1000U

volatile uint32_t camera_status;
volatile uint32_t camera_sensor_id = UINT32_MAX;
volatile uint32_t camera_frame_count;
volatile uint32_t camera_hal_error;
volatile ISP_StatusTypeDef camera_isp_error;
volatile int32_t camera_gain_mdb;
volatile int32_t camera_exposure_us;

/* Debugger inputs. Zero Kelvin restores automatic white balance. */
volatile uint32_t camera_wb_kelvin = 6650U;
volatile uint32_t camera_wb_blue_percent = 125U;
volatile ISP_StatusTypeDef camera_wb_status;

static I2C_HandleTypeDef camera_i2c;
static DCMIPP_HandleTypeDef camera_dcmipp;
static IMX335_Object_t camera_sensor;
static ISP_HandleTypeDef camera_isp;
static volatile bool isp_running;
static volatile bool snapshot_complete;
static bool snapshot_reserved;
static bool snapshot_pipe_ready;
static volatile bool frame_error;
static uint32_t last_frame_count;
static uint32_t last_frame_tick;

static int32_t SensorBusReady(void)
{
  return IMX335_OK;
}

static int32_t SensorGetTick(void)
{
  return (int32_t)HAL_GetTick();
}

static int32_t SensorRead(uint16_t addr, uint16_t reg, uint8_t *data, uint16_t length)
{
  return HAL_I2C_Mem_Read(&camera_i2c, addr, reg, I2C_MEMADD_SIZE_16BIT,
                         data, length, 50U) == HAL_OK ? IMX335_OK : IMX335_ERROR;
}

static int32_t SensorWrite(uint16_t addr, uint16_t reg, uint8_t *data, uint16_t length)
{
  return HAL_I2C_Mem_Write(&camera_i2c, addr, reg, I2C_MEMADD_SIZE_16BIT,
                          data, length, 50U) == HAL_OK ? IMX335_OK : IMX335_ERROR;
}

static HAL_StatusTypeDef InitSensorBus(void)
{
  GPIO_InitTypeDef gpio = {
    .Mode = GPIO_MODE_AF_OD, .Pull = GPIO_PULLUP,
    .Speed = GPIO_SPEED_FREQ_LOW, .Alternate = GPIO_AF4_I2C1
  };
  gpio.Pin = GPIO_PIN_9;
  HAL_GPIO_Init(GPIOH, &gpio);
  gpio.Pin = GPIO_PIN_1;
  HAL_GPIO_Init(GPIOC, &gpio);

  camera_i2c.Instance = I2C1;
  /* HSI = 64 MHz. Conservative standard-mode SCL with margin for rise time. */
  camera_i2c.Init.Timing = 0x30B07D8CU;
  camera_i2c.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  return HAL_I2C_Init(&camera_i2c);
}

static void PowerUpSensor(void)
{
  GPIO_InitTypeDef gpio = {.Mode = GPIO_MODE_OUTPUT_PP};
  /* MB1939 camera connector: PC8 enables sensor power, PD2 releases reset. */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_8, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_2, GPIO_PIN_RESET);
  gpio.Pin = GPIO_PIN_8;
  HAL_GPIO_Init(GPIOC, &gpio);
  gpio.Pin = GPIO_PIN_2;
  HAL_GPIO_Init(GPIOD, &gpio);
  HAL_Delay(100);
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_8, GPIO_PIN_SET);
  HAL_Delay(100);
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_2, GPIO_PIN_SET);
  HAL_Delay(100);
}

static ISP_StatusTypeDef GetSensorInfo(uint32_t instance, ISP_SensorInfoTypeDef *info)
{
  (void)instance;
  IMX335_SensorInfo_t sensor = {0};

  if (IMX335_GetSensorInfo(&camera_sensor, &sensor) != IMX335_OK)
  {
    return ISP_ERR_SENSORINFO;
  }
  memcpy(info->name, sensor.name, sizeof(info->name));
  info->bayer_pattern = sensor.bayer_pattern;
  info->color_depth = sensor.color_depth;
  info->width = sensor.width;
  info->height = sensor.height;
  info->gain_min = sensor.gain_min;
  info->gain_max = sensor.gain_max;
  info->exposure_min = sensor.exposure_min;
  info->exposure_max = sensor.exposure_max;
  return ISP_OK;
}

static ISP_StatusTypeDef SetSensorGain(uint32_t instance, int32_t gain)
{
  (void)instance;
  if (IMX335_SetGain(&camera_sensor, gain) != IMX335_OK)
  {
    return ISP_ERR_SENSORGAIN;
  }
  camera_gain_mdb = gain;
  return ISP_OK;
}

static ISP_StatusTypeDef GetSensorGain(uint32_t instance, int32_t *gain)
{
  (void)instance;
  *gain = camera_gain_mdb;
  return ISP_OK;
}

static ISP_StatusTypeDef SetSensorExposure(uint32_t instance, int32_t exposure)
{
  (void)instance;
  if (IMX335_SetExposure(&camera_sensor, exposure) != IMX335_OK)
  {
    return ISP_ERR_SENSOREXPOSURE;
  }
  camera_exposure_us = exposure;
  return ISP_OK;
}

static ISP_StatusTypeDef GetSensorExposure(uint32_t instance, int32_t *exposure)
{
  (void)instance;
  *exposure = camera_exposure_us;
  return ISP_OK;
}

static HAL_StatusTypeDef InitCapturePipe(uint32_t pitch_bytes)
{
  const DCMIPP_CSI_ConfTypeDef csi = {
    .DataLaneMapping = DCMIPP_CSI_PHYSICAL_DATA_LANES,
    .NumberOfLanes = DCMIPP_CSI_TWO_DATA_LANES,
    .PHYBitrate = DCMIPP_CSI_PHY_BT_1600
  };
  const DCMIPP_CSI_PIPE_ConfTypeDef input = {
    .DataTypeMode = DCMIPP_DTMODE_DTIDA, .DataTypeIDA = DCMIPP_DT_RAW10,
    .DataTypeIDB = DCMIPP_DT_RAW10
  };
  const DCMIPP_PipeConfTypeDef pipe = {
    .FrameRate = DCMIPP_FRAME_RATE_ALL,
    .PixelPackerFormat = DCMIPP_PIXEL_PACKER_FORMAT_RGB565_1,
    .PixelPipePitch = pitch_bytes
  };
  const DCMIPP_RawBayer2RGBConfTypeDef demosaic = {
    .RawBayerType = DCMIPP_RAWBAYER_RGGB
  };
  const DCMIPP_CropConfTypeDef crop = {
    .HStart = (SENSOR_WIDTH - CROP_WIDTH) / 2U,
    .VStart = (SENSOR_HEIGHT - CROP_HEIGHT) / 2U,
    .HSize = CROP_WIDTH, .VSize = CROP_HEIGHT,
    .PipeArea = DCMIPP_POSITIVE_AREA
  };
  const DCMIPP_DownsizeTypeDef downsize = {
    .HSize = CAMERA_WIDTH, .VSize = CAMERA_HEIGHT,
    .HRatio = CROP_WIDTH * 8192U / CAMERA_WIDTH,
    .VRatio = CROP_HEIGHT * 8192U / CAMERA_HEIGHT,
    .HDivFactor = CAMERA_WIDTH * 1024U / CROP_WIDTH,
    .VDivFactor = CAMERA_HEIGHT * 1024U / CROP_HEIGHT
  };

  camera_dcmipp.Instance = DCMIPP;
  if (HAL_DCMIPP_Init(&camera_dcmipp) != HAL_OK ||
      HAL_DCMIPP_CSI_SetConfig(&camera_dcmipp, &csi) != HAL_OK ||
      HAL_DCMIPP_CSI_SetVCConfig(&camera_dcmipp, DCMIPP_VIRTUAL_CHANNEL0, DCMIPP_CSI_DT_BPP10) != HAL_OK ||
      HAL_DCMIPP_CSI_PIPE_SetConfig(&camera_dcmipp, DCMIPP_PIPE1, &input) != HAL_OK ||
      HAL_DCMIPP_PIPE_SetConfig(&camera_dcmipp, DCMIPP_PIPE1, &pipe) != HAL_OK ||
      HAL_DCMIPP_PIPE_SetISPRawBayer2RGBConfig(&camera_dcmipp, DCMIPP_PIPE1, &demosaic) != HAL_OK ||
      HAL_DCMIPP_PIPE_EnableISPRawBayer2RGB(&camera_dcmipp, DCMIPP_PIPE1) != HAL_OK ||
      HAL_DCMIPP_PIPE_SetCropConfig(&camera_dcmipp, DCMIPP_PIPE1, &crop) != HAL_OK ||
      HAL_DCMIPP_PIPE_EnableCrop(&camera_dcmipp, DCMIPP_PIPE1) != HAL_OK ||
      HAL_DCMIPP_PIPE_SetDownsizeConfig(&camera_dcmipp, DCMIPP_PIPE1, &downsize) != HAL_OK ||
      HAL_DCMIPP_PIPE_EnableDownsize(&camera_dcmipp, DCMIPP_PIPE1) != HAL_OK)
  {
    return HAL_ERROR;
  }

  /* Pipe 2 shares the ISP output and writes only on a snapshot request. */
  snapshot_pipe_ready =
    HAL_DCMIPP_PIPE_CSI_EnableShare(&camera_dcmipp, DCMIPP_PIPE2) == HAL_OK &&
    HAL_DCMIPP_PIPE_SetConfig(&camera_dcmipp, DCMIPP_PIPE2, &pipe) == HAL_OK &&
    HAL_DCMIPP_PIPE_SetCropConfig(&camera_dcmipp, DCMIPP_PIPE2, &crop) == HAL_OK &&
    HAL_DCMIPP_PIPE_EnableCrop(&camera_dcmipp, DCMIPP_PIPE2) == HAL_OK &&
    HAL_DCMIPP_PIPE_SetDownsizeConfig(&camera_dcmipp, DCMIPP_PIPE2, &downsize) == HAL_OK &&
    HAL_DCMIPP_PIPE_EnableDownsize(&camera_dcmipp, DCMIPP_PIPE2) == HAL_OK &&
    HAL_DCMIPP_PIPE_EnableGammaConversion(&camera_dcmipp, DCMIPP_PIPE2) == HAL_OK;

  HAL_NVIC_SetPriority(DCMIPP_IRQn, 7, 0);
  HAL_NVIC_SetPriority(CSI_IRQn, 7, 0);
  HAL_NVIC_EnableIRQ(DCMIPP_IRQn);
  HAL_NVIC_EnableIRQ(CSI_IRQn);
  return HAL_OK;
}

bool CameraCapture_Start(uint16_t *destination, uint32_t pitch_bytes)
{
  IMX335_IO_t bus = {
    .Init = SensorBusReady, .DeInit = SensorBusReady, .Address = 0x34U,
    .ReadReg = SensorRead, .WriteReg = SensorWrite, .GetTick = SensorGetTick
  };
  uint32_t id;

  PowerUpSensor();
  if (InitSensorBus() != HAL_OK || IMX335_RegisterBusIO(&camera_sensor, &bus) != IMX335_OK ||
      IMX335_ReadID(&camera_sensor, &id) != IMX335_OK)
  {
    camera_hal_error = HAL_I2C_GetError(&camera_i2c);
    camera_status = CAMERA_I2C_ERROR;
    return false;
  }
  camera_sensor_id = id;
  if (id != IMX335_CHIP_ID)
  {
    camera_status = CAMERA_SENSOR_ERROR;
    return false;
  }
  if (InitCapturePipe(pitch_bytes) != HAL_OK)
  {
    camera_hal_error = HAL_DCMIPP_GetError(&camera_dcmipp);
    camera_status = CAMERA_PIPE_ERROR;
    return false;
  }
  if (IMX335_Init(&camera_sensor, IMX335_R2592_1944, IMX335_RAW_RGGB10) != IMX335_OK)
  {
    camera_hal_error = HAL_I2C_GetError(&camera_i2c);
    camera_status = CAMERA_SENSOR_ERROR;
    return false;
  }
  ISP_AppliHelpersTypeDef helpers = {
    .GetSensorInfo = GetSensorInfo,
    .SetSensorGain = SetSensorGain, .GetSensorGain = GetSensorGain,
    .SetSensorExposure = SetSensorExposure, .GetSensorExposure = GetSensorExposure
  };
  camera_isp_error = ISP_Init(&camera_isp, &camera_dcmipp, 0, &helpers,
                              ISP_IQParamCacheInit[0]);

  last_frame_tick = HAL_GetTick();
  if (HAL_DCMIPP_CSI_PIPE_Start(&camera_dcmipp, DCMIPP_PIPE1, DCMIPP_VIRTUAL_CHANNEL0,
                               (uint32_t)destination, DCMIPP_MODE_CONTINUOUS) != HAL_OK)
  {
    camera_hal_error = HAL_DCMIPP_GetError(&camera_dcmipp);
    camera_status = CAMERA_PIPE_ERROR;
    return false;
  }
  if (camera_isp_error == ISP_OK)
  {
    camera_isp_error = ISP_Start(&camera_isp);
    isp_running = camera_isp_error == ISP_OK;
  }
  camera_status = CAMERA_WAITING;
  return true;
}

static void UpdateWhiteBalance(void)
{
  static uint32_t last_kelvin;
  static uint32_t last_blue_percent = 100U;
  const uint32_t kelvin = camera_wb_kelvin;
  const uint32_t blue_percent = kelvin == 0U ? 100U : camera_wb_blue_percent;

  if (kelvin == last_kelvin && blue_percent == last_blue_percent)
  {
    return;
  }
  last_kelvin = kelvin;
  last_blue_percent = blue_percent;

  if (blue_percent < 70U || blue_percent > 150U)
  {
    camera_wb_status = ISP_ERR_ISPGAIN_EINVAL;
    return;
  }
  camera_wb_status = ISP_SetWBRefMode(&camera_isp, kelvin == 0U, kelvin);
  if (camera_wb_status != ISP_OK || kelvin == 0U || blue_percent == 100U)
  {
    return;
  }

  ISP_ISPGainTypeDef gain;
  camera_wb_status = ISP_SVC_ISP_GetGain(&camera_isp, &gain);
  if (camera_wb_status == ISP_OK)
  {
    /* Reapply the preset before every adjustment to avoid compounding. */
    gain.ispGainB = (uint32_t)(((uint64_t)gain.ispGainB * blue_percent) / 100U);
    camera_wb_status = ISP_SVC_ISP_SetGain(&camera_isp, &gain);
  }
}

bool CameraCapture_Poll(void)
{
  uint32_t frame_count = camera_frame_count;
  uint32_t now = HAL_GetTick();

  if (frame_count != last_frame_count)
  {
    last_frame_count = frame_count;
    last_frame_tick = now;
    camera_status = CAMERA_STREAMING;
  }
  if (!frame_error && now - last_frame_tick < FRAME_TIMEOUT_MS)
  {
    if (isp_running)
    {
      UpdateWhiteBalance();
      ISP_StatusTypeDef status = ISP_BackgroundProcess(&camera_isp);
      if (status != ISP_OK)
      {
        camera_isp_error = status;
      }
    }
    return true;
  }

  camera_hal_error = HAL_DCMIPP_GetError(&camera_dcmipp);
  camera_status = frame_error ? CAMERA_PIPE_ERROR : CAMERA_TIMEOUT;
  isp_running = false;
  (void)HAL_DCMIPP_CSI_PIPE_Stop(&camera_dcmipp, DCMIPP_PIPE1, DCMIPP_VIRTUAL_CHANNEL0);
  return false;
}

bool CameraCapture_RequestSnapshot(uint16_t *destination)
{
  if (!snapshot_pipe_ready || camera_status != CAMERA_STREAMING)
  {
    return false;
  }
  taskENTER_CRITICAL();
  bool acquired = !snapshot_reserved;
  if (acquired) snapshot_reserved = true;
  taskEXIT_CRITICAL();
  if (!acquired) return false;

  snapshot_complete = false;
  if (HAL_DCMIPP_CSI_PIPE_Start(&camera_dcmipp, DCMIPP_PIPE2, DCMIPP_VIRTUAL_CHANNEL0,
                               (uint32_t)destination, DCMIPP_MODE_SNAPSHOT) != HAL_OK)
  {
    CameraCapture_ReleaseSnapshot();
    return false;
  }
  return true;
}

bool CameraCapture_SnapshotReady(void)
{
  return snapshot_complete;
}

void CameraCapture_ReleaseSnapshot(void)
{
  if (!snapshot_complete)
  {
    (void)HAL_DCMIPP_CSI_PIPE_Stop(&camera_dcmipp, DCMIPP_PIPE2, DCMIPP_VIRTUAL_CHANNEL0);
  }
  taskENTER_CRITICAL();
  snapshot_reserved = false;
  taskEXIT_CRITICAL();
}

void DCMIPP_IRQHandler(void)
{
  HAL_DCMIPP_IRQHandler(&camera_dcmipp);
}

void CSI_IRQHandler(void)
{
  HAL_DCMIPP_CSI_IRQHandler(&camera_dcmipp);
}

void HAL_DCMIPP_PIPE_FrameEventCallback(DCMIPP_HandleTypeDef *handle, uint32_t pipe)
{
  if (handle == &camera_dcmipp && pipe == DCMIPP_PIPE1)
  {
    camera_frame_count++;
  }
  else if (handle == &camera_dcmipp && pipe == DCMIPP_PIPE2)
  {
    __DMB();
    snapshot_complete = true;
  }
}

void HAL_DCMIPP_PIPE_VsyncEventCallback(DCMIPP_HandleTypeDef *handle, uint32_t pipe)
{
  if (handle == &camera_dcmipp && pipe == DCMIPP_PIPE1 && isp_running)
  {
    ISP_IncMainFrameId(&camera_isp);
    ISP_GatherStatistics(&camera_isp);
  }
}

void HAL_DCMIPP_PIPE_ErrorCallback(DCMIPP_HandleTypeDef *handle, uint32_t pipe)
{
  if (handle == &camera_dcmipp && pipe == DCMIPP_PIPE1)
  {
    frame_error = true;
  }
}

void HAL_DCMIPP_CSI_LineErrorCallback(DCMIPP_HandleTypeDef *handle, uint32_t lane)
{
  (void)lane;
  if (handle == &camera_dcmipp)
  {
    uint32_t errors = HAL_DCMIPP_GetError(handle);
    camera_hal_error = errors;
    /* The HAL leaves the receiver running on a D-PHY control error.
       Keep capturing while frames arrive; the timeout detects a stalled stream. */
    if ((errors & ~HAL_DCMIPP_CSI_ERROR_DPHY_CTRL) != 0U)
    {
      frame_error = true;
    }
  }
}

void HAL_DCMIPP_ErrorCallback(DCMIPP_HandleTypeDef *handle)
{
  if (handle == &camera_dcmipp)
  {
    frame_error = true;
  }
}
