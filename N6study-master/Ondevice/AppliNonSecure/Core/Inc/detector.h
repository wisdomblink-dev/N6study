#ifndef ONDEVICE_DETECTOR_H
#define ONDEVICE_DETECTOR_H
#include <stdint.h>
void DetectorTask(void *argument);
extern volatile uint32_t detector_status, detector_frame_count, detector_box_count, detector_inference_ms;
extern volatile uint32_t detector_hand_score_milli, detector_board_score_milli, detector_overlay_status;
#endif
