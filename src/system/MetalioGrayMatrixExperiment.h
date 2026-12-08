#pragma once

class HalDisplay;

namespace metalio_gray_matrix {

// Non-blocking serial console for panel calibration. It is intentionally
// separate from the normal renderer and is compiled only for Metalio Plus.
bool poll(HalDisplay& display);

}  // namespace metalio_gray_matrix
