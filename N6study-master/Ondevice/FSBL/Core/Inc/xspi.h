#ifndef ONDEVICE_FSBL_XSPI_H
#define ONDEVICE_FSBL_XSPI_H

#include "main.h"

extern XSPI_HandleTypeDef hxspi2;

void MX_XSPI2_Init(void);
HAL_StatusTypeDef PSRAM_Init(void);

#endif
