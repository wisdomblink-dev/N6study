#include "xspi.h"

/* APS256XXN settings from STM32CubeN6 XSPI_PSRAM_MemoryMapped. */
static XSPI_HandleTypeDef psram;

static HAL_StatusTypeDef ConfigureModeRegister(XSPI_RegularCmdTypeDef command,
                                               uint32_t address, uint8_t value,
                                               uint8_t high_byte)
{
  uint8_t data[2] = {value, high_byte};
  command.Address = address;
  command.DataLength = sizeof(data);
  command.Instruction = 0xC0U;
  if (HAL_XSPI_Command(&psram, &command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK ||
      HAL_XSPI_Transmit(&psram, data, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
  {
    return HAL_ERROR;
  }

  command.Instruction = 0x40U;
  command.DummyCycles = 6;
  command.DQSMode = HAL_XSPI_DQS_ENABLE;
  if (HAL_XSPI_Command(&psram, &command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK ||
      HAL_XSPI_Receive(&psram, data, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
  {
    return HAL_ERROR;
  }
  return data[0] == value ? HAL_OK : HAL_ERROR;
}

HAL_StatusTypeDef PSRAM_Init(void)
{
  XSPIM_CfgTypeDef manager = {
    .nCSOverride = HAL_XSPI_CSSEL_OVR_NCS1,
    .IOPort = HAL_XSPIM_IOPORT_1,
    .Req2AckTime = 1
  };
  XSPI_RegularCmdTypeDef command = {
    .OperationType = HAL_XSPI_OPTYPE_COMMON_CFG,
    .InstructionMode = HAL_XSPI_INSTRUCTION_8_LINES,
    .InstructionWidth = HAL_XSPI_INSTRUCTION_8_BITS,
    .AddressMode = HAL_XSPI_ADDRESS_8_LINES,
    .AddressWidth = HAL_XSPI_ADDRESS_32_BITS,
    .AddressDTRMode = HAL_XSPI_ADDRESS_DTR_ENABLE,
    .DataMode = HAL_XSPI_DATA_8_LINES,
    .DataDTRMode = HAL_XSPI_DATA_DTR_ENABLE
  };
  XSPI_MemoryMappedTypeDef mapping = {
    .TimeOutActivation = HAL_XSPI_TIMEOUT_COUNTER_ENABLE,
    .TimeoutPeriodClock = 0x34U
  };

  psram.Instance = XSPI1;
  psram.Init.FifoThresholdByte = 4;
  psram.Init.MemoryMode = HAL_XSPI_SINGLE_MEM;
  psram.Init.MemoryType = HAL_XSPI_MEMTYPE_APMEM_16BITS;
  psram.Init.MemorySize = HAL_XSPI_SIZE_256MB;
  psram.Init.ChipSelectHighTimeCycle = 5;
  psram.Init.ClockPrescaler = 1; /* 200 MHz HCLK / 2 = 100 MHz. */
  psram.Init.ChipSelectBoundary = HAL_XSPI_BONDARYOF_4KB;
  psram.Init.MemorySelect = HAL_XSPI_CSSEL_NCS1;

  if (HAL_XSPI_Init(&psram) != HAL_OK ||
      HAL_XSPIM_Config(&psram, &manager, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK ||
      ConfigureModeRegister(command, 0U, 0x30U, 0x8DU) != HAL_OK ||
      ConfigureModeRegister(command, 4U, 0x20U, 0xF0U) != HAL_OK ||
      ConfigureModeRegister(command, 8U, 0x4BU, 0x08U) != HAL_OK)
  {
    return HAL_ERROR;
  }

  command.OperationType = HAL_XSPI_OPTYPE_WRITE_CFG;
  command.Instruction = 0x80U;
  command.DataMode = HAL_XSPI_DATA_16_LINES;
  command.DataLength = 4;
  command.DummyCycles = 6;
  command.DQSMode = HAL_XSPI_DQS_ENABLE;
  if (HAL_XSPI_Command(&psram, &command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
  {
    return HAL_ERROR;
  }

  command.OperationType = HAL_XSPI_OPTYPE_READ_CFG;
  command.Instruction = 0x00U;
  if (HAL_XSPI_Command(&psram, &command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
  {
    return HAL_ERROR;
  }
  return HAL_XSPI_MemoryMapped(&psram, &mapping);
}
