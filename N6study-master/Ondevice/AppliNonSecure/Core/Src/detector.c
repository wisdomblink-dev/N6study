#ifdef ONDEVICE_DETECTOR
#include "detector.h"
#include "camera_capture.h"
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "ltdc.h"
#include "lcd_test.h"
#include <string.h>
#include "stai_network.h"

#define SIZE 320U
#define ROWS 192U
#define PAD 64U
#define ANCHORS 2100U
#define LIMIT 10U
#define THRESHOLD 0.65f
#define IOU_THRESHOLD 0.5f
#define INPUT_SCALE 0.00787017121911049f

typedef struct {
  float left, top, right, bottom, score;
  unsigned category;
} Detection;

STAI_NETWORK_CONTEXT_DECLARE(network, STAI_NETWORK_CONTEXT_SIZE)

_Static_assert(STAI_NETWORK_IN_1_SIZE_BYTES == 3U * SIZE * SIZE,
               "Unexpected detector input size");
_Static_assert(STAI_NETWORK_OUT_1_SIZE == 6U * ANCHORS,
               "Unexpected detector output size");

volatile uint32_t detector_status, detector_frame_count, detector_box_count, detector_inference_ms;
volatile uint32_t detector_api_result, detector_assert_line;
const char *volatile detector_assert_file;
const char *volatile detector_assert_condition;

_Noreturn void __real___assert_func(const char *, int, const char *, const char *);

_Noreturn void __wrap___assert_func(const char *file, int line,
                                   const char *function, const char *condition)
{
  detector_assert_file = file;
  detector_assert_condition = condition;
  detector_assert_line = (uint32_t)line;
  detector_status = 9U;
  __DSB();
  __real___assert_func(file, line, function, condition);
}

static uint16_t frame[CAMERA_WIDTH * CAMERA_HEIGHT]
  __attribute__((section(".detector_frame"), aligned(32)));
static uint16_t overlay[2][CAMERA_WIDTH * CAMERA_HEIGHT]
  __attribute__((section(".detector_frame"), aligned(32)));
static unsigned overlay_index;
static bool overlay_ready;
static Detection candidates[ANCHORS];
volatile uint32_t detector_hand_score_milli, detector_board_score_milli, detector_overlay_status;
volatile Detection detector_boxes[LIMIT];

static unsigned Channel(uint16_t pixel, unsigned channel)
{
  if (channel == 1U) {
    unsigned green = (pixel >> 5) & 63U;
    return (green << 2) | (green >> 4);
  }
  unsigned value = channel == 0U ? pixel >> 11 : pixel & 31U;
  return (value << 3) | (value >> 2);
}

static int8_t Quantize(float pixel)
{
  return (int8_t)(pixel / (255.0f * INPUT_SCALE) + 0.5f);
}

static void PrepareInput(int8_t *input)
{
  for (unsigned c = 0; c < 3U; c++) {
    for (unsigned y = 0; y < SIZE; y++) {
      for (unsigned x = 0; x < SIZE; x++) {
        float pixel = 114.0f;
        if (y >= PAD && y < PAD + ROWS) {
          unsigned sx = x * 5U / 2U;
          unsigned sy = (y - PAD) * 5U / 2U;
          float fx = (x & 1U) ? 0.25f : 0.75f;
          float fy = (y & 1U) ? 0.25f : 0.75f;
          const uint16_t *p = frame + sy * CAMERA_WIDTH + sx;
          float top = (1.0f - fx) * Channel(p[0], c) + fx * Channel(p[1], c);
          float bottom = (1.0f - fx) * Channel(p[CAMERA_WIDTH], c)
                       + fx * Channel(p[CAMERA_WIDTH + 1U], c);
          pixel = (1.0f - fy) * top + fy * bottom;
        }
        *input++ = Quantize(pixel);
      }
    }
  }
}

static float Clip(float value, float limit)
{
  return value < 0.0f ? 0.0f : (value > limit ? limit : value);
}

static float Overlap(const Detection *a, const Detection *b)
{
  float x = (a->right < b->right ? a->right : b->right)
          - (a->left > b->left ? a->left : b->left);
  float y = (a->bottom < b->bottom ? a->bottom : b->bottom)
          - (a->top > b->top ? a->top : b->top);
  if (x <= 0.0f || y <= 0.0f) return 0.0f;
  float common = x * y;
  return common / ((a->right - a->left) * (a->bottom - a->top)
                 + (b->right - b->left) * (b->bottom - b->top) - common);
}

static void ShowDetections(void)
{
  if (!lcd_test_started) return;
  uint16_t *pixels = overlay[overlay_index];
  memset(pixels, 0, sizeof(overlay[0]));
  for (unsigned i = 0; i < detector_box_count; i++) {
    Detection box = detector_boxes[i];
    unsigned left = (unsigned)box.left;
    unsigned right = (unsigned)box.right;
    if (right == CAMERA_WIDTH) right--;
    unsigned top = (unsigned)box.top;
    unsigned bottom = (unsigned)box.bottom;
    if (bottom == CAMERA_HEIGHT) bottom--;
    if (right <= left || bottom <= top) continue;
    uint16_t color = box.category == 0U ? 0x83E0U : 0xFFE0U;
    for (unsigned x = left; x <= right; x++) {
      pixels[top * CAMERA_WIDTH + x] = color;
      pixels[bottom * CAMERA_WIDTH + x] = color;
    }
    for (unsigned y = top; y <= bottom; y++) {
      pixels[y * CAMERA_WIDTH + left] = color;
      pixels[y * CAMERA_WIDTH + right] = color;
    }
  }
  __DSB();
  HAL_StatusTypeDef status;
  if (!overlay_ready) {
    LTDC_LayerCfgTypeDef layer = {
      .WindowX1 = CAMERA_WIDTH, .WindowY1 = CAMERA_HEIGHT,
      .PixelFormat = LTDC_PIXEL_FORMAT_ARGB1555, .Alpha = 255U,
      .BlendingFactor1 = LTDC_BLENDING_FACTOR1_PAxCA,
      .BlendingFactor2 = LTDC_BLENDING_FACTOR2_PAxCA,
      .FBStartAdress = (uint32_t)pixels,
      .ImageWidth = CAMERA_WIDTH, .ImageHeight = CAMERA_HEIGHT,
    };
    status = HAL_LTDC_ConfigLayer(&hltdc, &layer, 1U);
    overlay_ready = status == HAL_OK;
  } else {
    status = HAL_LTDC_SetAddress(&hltdc, (uint32_t)pixels, 1U);
  }
  detector_overlay_status = (uint32_t)status + 1U;
  if (status == HAL_OK) overlay_index ^= 1U;
}

static void Decode(const float *output)
{
  unsigned count = 0U;
  unsigned found = 0U;
  float peak_hand = 0.0f, peak_board = 0.0f;
  for (unsigned i = 0; i < ANCHORS; i++) {
    float hand = output[4U * ANCHORS + i];
    float board = output[5U * ANCHORS + i];
    if (hand > peak_hand && hand <= 1.0f) peak_hand = hand;
    if (board > peak_board && board <= 1.0f) peak_board = board;
    unsigned category = board > hand;
    float score = category ? board : hand;
    if (!(score >= THRESHOLD)) continue;
    float x = output[i], y = output[ANCHORS + i];
    float w = output[2U * ANCHORS + i], h = output[3U * ANCHORS + i];
    Detection box = {
      Clip(2.5f * (x - 0.5f * w), CAMERA_WIDTH),
      Clip(2.5f * (y - 0.5f * h - PAD), CAMERA_HEIGHT),
      Clip(2.5f * (x + 0.5f * w), CAMERA_WIDTH),
      Clip(2.5f * (y + 0.5f * h - PAD), CAMERA_HEIGHT),
      score, category
    };
    if (box.right > box.left && box.bottom > box.top) candidates[count++] = box;
  }
  detector_hand_score_milli = (uint32_t)(peak_hand * 1000.0f);
  detector_board_score_milli = (uint32_t)(peak_board * 1000.0f);
  detector_box_count = 0U;
  while (found < LIMIT) {
    int best = -1;
    float score = 0.0f;
    for (unsigned i = 0; i < count; i++) {
      if (candidates[i].score > score) {
        score = candidates[i].score;
        best = (int)i;
      }
    }
    if (best < 0) break;
    Detection box = candidates[best];
    detector_boxes[found++] = box;
    candidates[best].score = 0.0f;
    for (unsigned i = 0; i < count; i++) {
      if (candidates[i].category == box.category && Overlap(&box, &candidates[i]) > IOU_THRESHOLD) {
        candidates[i].score = 0.0f;
      }
    }
  }
  __DMB();
  detector_box_count = found;
}

static bool RunInference(void)
{
  stai_return_code result = STAI_SUCCESS;
  if (detector_frame_count != 0U) result = stai_ext_network_new_inference(network);
  if (result == STAI_SUCCESS) {
    uint32_t start = HAL_GetTick();
    result = stai_network_run(network, STAI_MODE_ASYNC);
    while (result == STAI_RUNNING_NO_WFE || result == STAI_RUNNING_WFE) {
      detector_api_result = (uint32_t)result;
      if (HAL_GetTick() - start >= 3000U) {
        detector_status = 8U;
        return false;
      }
      if (result == STAI_RUNNING_WFE) vTaskDelay(pdMS_TO_TICKS(1U));
      result = stai_ext_network_run_continue(network);
    }
    if (result == STAI_DONE) {
      detector_api_result = (uint32_t)result;
      return true;
    }
  }
  detector_api_result = (uint32_t)result;
  detector_status = 7U;
  return false;
}

void DetectorTask(void *argument)
{
  (void)argument;
  detector_status = 1U;
  stai_ptr inputs[STAI_NETWORK_IN_NUM], outputs[STAI_NETWORK_OUT_NUM];
  stai_size input_count = 0, output_count = 0;
  stai_return_code result = stai_runtime_init();
  if (result == STAI_SUCCESS) result = stai_network_init(network);
  if (result == STAI_SUCCESS) result = stai_network_get_inputs(network, inputs, &input_count);
  if (result == STAI_SUCCESS) result = stai_network_get_outputs(network, outputs, &output_count);
  detector_api_result = (uint32_t)result;
  if (result != STAI_SUCCESS || input_count != 1 || output_count != 1 ||
      inputs[0] == NULL || outputs[0] == NULL) {
    detector_status = 7U;
    vTaskDelete(NULL);
    return;
  }
  int8_t *input = (int8_t *)inputs[0];
  const float *output = (const float *)outputs[0];
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(200U));
    detector_status = 5U;
    if (!CameraCapture_RequestSnapshot(frame)) continue;
    detector_status = 6U;
    uint32_t start = HAL_GetTick();
    while (!CameraCapture_SnapshotReady() && HAL_GetTick() - start < 500U) {
      vTaskDelay(pdMS_TO_TICKS(1U));
    }
    bool ready = CameraCapture_SnapshotReady();
    CameraCapture_ReleaseSnapshot();
    if (!ready) continue;
    detector_status = 2U;
    PrepareInput(input);
    start = HAL_GetTick();
    detector_status = 3U;
    if (!RunInference()) {
      vTaskDelete(NULL);
      return;
    }
    detector_inference_ms = HAL_GetTick() - start;
    Decode(output);
    ShowDetections();
    detector_frame_count++;
    detector_status = 4U;
  }
}
#endif
