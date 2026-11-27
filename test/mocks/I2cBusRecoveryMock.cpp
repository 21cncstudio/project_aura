#include "I2cBusRecoveryMock.h"
namespace {
I2cBusRecovery::LineState sampled_lines{true, true};
}
namespace I2cBusRecoveryMock {
void setLines(bool sda_high, bool scl_high) {
    sampled_lines = {sda_high, scl_high};
}
}
namespace I2cBusRecovery {
LineState sample(gpio_num_t, gpio_num_t) { return sampled_lines; }
}
