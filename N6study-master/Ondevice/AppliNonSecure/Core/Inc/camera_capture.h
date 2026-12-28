#ifndef ONDEVICE_CAMERA_CAPTURE_H
#define ONDEVICE_CAMERA_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

#define CAMERA_WIDTH 800U
#define CAMERA_HEIGHT 480U

bool CameraCapture_Start(uint16_t *destination, uint32_t pitch_bytes);
bool CameraCapture_Poll(void);

bool CameraCapture_RequestSnapshot(uint16_t *destination);
bool CameraCapture_SnapshotReady(void);
void CameraCapture_ReleaseSnapshot(void);

#endif
