#pragma once

/**
 * Minimal persistent crash breadcrumbs for failures that happen before the
 * USB-Serial-JTAG console is restored.
 */
namespace CrashLog {

void begin();
void stage(const char* name);
void append(const char* line);
void trace(const char* format, ...);

}  // namespace CrashLog
