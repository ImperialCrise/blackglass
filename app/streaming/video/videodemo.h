#pragma once

// Displays a synthetic video with the Metal engine, without a PC, and measures what reaches the screen.
// Started by BLACKGLASS_VIDEO_DEMO=1. Returns 0 if frames arrive regularly, even
// out of order or while the main thread is busy.
int runVideoDemo();
