#pragma once
#include <stdint.h>
// Drawing in 1920x1080 units, whatever the real resolution. Colours are 0xAARRGGBB.
enum Align { LEFT, CENTER, RIGHT };
void cv_clear(uint32_t argb);
void cv_rect(float x, float y, float w, float h, uint32_t argb, float radius = 0);
void cv_grad(float x, float y, float w, float h, uint32_t top, uint32_t bottom, float radius = 0);
void cv_frame(float x, float y, float w, float h, uint32_t argb, float radius, float thick, bool dashed = false);
void cv_ellipse(float cx, float cy, float rx, float ry, uint32_t argb);
void cv_path(const char *svg, float x, float y, float scale, uint32_t top, uint32_t bottom, uint32_t stroke, float width);
void cv_text(const wchar_t *s, float x, float y, float w, float h, float size, uint32_t argb, Align al = LEFT,
             uint32_t ink = 0, float ink_w = 0, uint32_t halo = 0, float halo_w = 0);
float cv_text_width(const wchar_t *s, float size);

// canvas.cpp, for whoever shows the result
extern uint8_t *g_px; // premultiplied BGRA, g_w * g_h
extern int g_w, g_h;
bool canvas_init();
bool canvas_size(int w, int h);
void canvas_draw(void (*f)(), float unit_w, float unit_h);
