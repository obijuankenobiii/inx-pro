#pragma once

/**
 * @file Fonts.h
 * @brief Built-in bitmap font headers and numeric font IDs.
 */

#include "font/libron_10_bold.h"
#include "font/libron_10_bolditalic.h"
#include "font/libron_10_italic.h"
#include "font/libron_10_regular.h"
#include "font/libron_12_bold.h"
#include "font/libron_12_bolditalic.h"
#include "font/libron_12_italic.h"
#include "font/libron_12_regular.h"
#include "font/libron_14_bold.h"
#include "font/libron_14_bolditalic.h"
#include "font/libron_14_italic.h"
#include "font/libron_14_regular.h"
#include "font/libron_16_bold.h"
#include "font/libron_16_bolditalic.h"
#include "font/libron_16_italic.h"
#include "font/libron_16_regular.h"
#include "font/libron_18_bold.h"
#include "font/libron_18_bolditalic.h"
#include "font/libron_18_italic.h"
#include "font/libron_18_regular.h"
#include "font/libron_20_bold.h"
#include "font/libron_20_regular.h"
#include "font/libron_8_regular.h"
#include "font/libron_clock_70_bold.h"
#include "font/libron_clock_70_regular.h"

#include "state/SystemSetting.h"

#define LIBRON_8_FONT_ID (2501)
#define LIBRON_10_FONT_ID (2502)
#define LIBRON_12_FONT_ID (2503)
#define LIBRON_14_FONT_ID (2504)
#define LIBRON_16_FONT_ID (2505)
#define LIBRON_18_FONT_ID (2506)
#define LIBRON_20_FONT_ID (2507)

#define LIBRON_CLOCK_70_FONT_ID (4001)

/**
 * @brief Returns the configured font used by the device UI.
 *
 * Reader text uses its own ReaderSetting font size and does not use this helper.
 * The selected SD-card family is loaded lazily before its ID is returned.
 */
int systemFontId();

/**
 * @brief Returns the selected system family at a requested UI point size.
 *
 * This is used for UI elements that intentionally have a different size than
 * the global system-text-size preference (small metadata, large headings, and
 * similar cases). Reader body text continues to use ReaderSetting separately.
 */
int systemFontIdForPointSize(int pointSize);
